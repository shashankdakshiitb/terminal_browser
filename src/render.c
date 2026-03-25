/*
 * wb - Terminal Web Browser
 * Author: Shashank
 *
 * Terminal rendering engine
 */

#include "browser.h"
#include <math.h>

/* ─── Terminal primitives ─────────────────────────────── */

void term_get_size(int *rows, int *cols) {
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 &&
        ws.ws_row > 0 && ws.ws_col > 0) {
        *rows = ws.ws_row;
        *cols = ws.ws_col;
    } else {
        *rows = 24;
        *cols = 80;
    }
}

void term_move(int row, int col) {
    printf("\x1b[%d;%dH", row, col);
}

void term_clear_line(void) {
    printf(ANSI_CLEAR_LINE);
}

void term_enter_raw(Browser *b) {
    if (b->raw_mode) return;
    tcgetattr(STDIN_FILENO, &b->orig_termios);

    struct termios raw = b->orig_termios;
    raw.c_iflag &= (tcflag_t)~(IXON | ICRNL | BRKINT | INPCK | ISTRIP);
    raw.c_oflag &= (tcflag_t)~(OPOST);
    raw.c_cflag |= CS8;
    raw.c_lflag &= (tcflag_t)~(ECHO | ICANON | ISIG | IEXTEN);
    raw.c_cc[VMIN]  = 0;
    raw.c_cc[VTIME] = 1;   /* 100ms timeout */

    tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw);
    b->raw_mode = 1;
}

void term_exit_raw(Browser *b) {
    if (!b->raw_mode) return;
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &b->orig_termios);
    b->raw_mode = 0;
}

int term_read_key(void) {
    unsigned char c;
    ssize_t n = read(STDIN_FILENO, &c, 1);
    if (n <= 0) return -1;

    if (c == KEY_ESC) {
        unsigned char seq[8];
        n = read(STDIN_FILENO, seq, 1);
        if (n <= 0) return KEY_ESC;

        if (seq[0] == '[') {
            n = read(STDIN_FILENO, seq + 1, 1);
            if (n <= 0) return KEY_ESC;
            switch (seq[1]) {
                case 'A': return 1000; /* Up    */
                case 'B': return 1001; /* Down  */
                case 'C': return 1002; /* Right */
                case 'D': return 1003; /* Left  */
                case '5': read(STDIN_FILENO, seq+2, 1); return 1004; /* PgUp */
                case '6': read(STDIN_FILENO, seq+2, 1); return 1005; /* PgDn */
                case 'H': return 1006; /* Home  */
                case 'F': return 1007; /* End   */
                case 'Z': return 1008; /* Shift-Tab */
                default:  return KEY_ESC;
            }
        } else if (seq[0] == 'O') {
            n = read(STDIN_FILENO, seq + 1, 1);
            if (n <= 0) return KEY_ESC;
            switch (seq[1]) {
                case 'A': return 1000;
                case 'B': return 1001;
                case 'C': return 1002;
                case 'D': return 1003;
                default:  return KEY_ESC;
            }
        }
        return KEY_ESC;
    }

    return (int)c;
}

/* ─── Drawing helpers ─────────────────────────────────── */

#define KEY_UP    1000
#define KEY_DOWN  1001
#define KEY_RIGHT 1002
#define KEY_LEFT  1003
#define KEY_PGUP  1004
#define KEY_PGDN  1005
#define KEY_HOME  1006
#define KEY_END   1007
#define KEY_STAB  1008

/* Truncate and print a string fitting within 'width' columns */
static void print_truncated(const char *s, int width) {
    if (!s || width <= 0) return;
    int printed = 0;
    while (*s && printed < width) {
        unsigned char c = (unsigned char)*s;
        if (c < 32) { s++; continue; }
        putchar(c);
        printed++;
        s++;
    }
    /* Pad with spaces */
    while (printed < width) { putchar(' '); printed++; }
}

/* ─── Status bar ──────────────────────────────────────── */

void render_status_bar(Browser *b) {
    int row = b->term_rows;
    term_move(row, 1);

    if (b->mode == MODE_URL) {
        printf(ANSI_REVERSE ANSI_BOLD " URL: " ANSI_RESET ANSI_REVERSE " ");
        printf("%s", b->input_buf);
        printf(ANSI_RESET);
        /* Position cursor */
        int cur_col = 8 + b->input_pos;
        if (cur_col > b->term_cols) cur_col = b->term_cols;
        term_move(row, cur_col);
        printf(ANSI_SHOW_CUR);
        return;
    }

    if (b->mode == MODE_SEARCH) {
        printf(ANSI_REVERSE ANSI_BOLD " /" ANSI_RESET ANSI_REVERSE " ");
        printf("%s", b->input_buf);
        printf(ANSI_RESET);
        return;
    }

    if (b->mode == MODE_CMD) {
        printf(ANSI_REVERSE ANSI_BOLD " : " ANSI_RESET ANSI_REVERSE " ");
        printf("%s", b->input_buf);
        printf(ANSI_RESET);
        return;
    }

    /* Normal mode status bar */
    printf(ANSI_BG_BLACK ANSI_FG_WHITE);

    /* Left: error/status message */
    if (b->status_is_error) {
        printf(ANSI_FG_RED ANSI_BOLD " [ERR] " ANSI_RESET
               ANSI_BG_BLACK ANSI_FG_WHITE);
    } else {
        printf(ANSI_FG_GREEN " [OK] " ANSI_RESET
               ANSI_BG_BLACK ANSI_FG_WHITE);
    }

    int left_width = b->term_cols - 30;
    if (left_width < 10) left_width = 10;
    print_truncated(b->status_msg, left_width);

    /* Right: position info */
    int page_lines = b->page_line_count;
    int visible    = b->term_rows - 3;
    int pct = (page_lines > visible && page_lines > 0)
              ? (b->scroll_top * 100 / (page_lines - visible))
              : 100;
    if (pct > 100) pct = 100;

    char right[64];
    snprintf(right, sizeof right, " %d/%d %d%%  ? for help ",
             b->scroll_top + 1, page_lines, pct);

    /* Pad + right-align */
    int pad = b->term_cols - left_width - 7 - (int)strlen(right);
    for (int i = 0; i < pad; i++) putchar(' ');
    printf("%s", right);

    printf(ANSI_RESET);
    printf(ANSI_HIDE_CUR);
}

/* ─── Tab / URL bar ───────────────────────────────────── */

void render_tab_bar(Browser *b) {
    term_move(1, 1);
    printf(ANSI_BG_BLUE ANSI_FG_WHITE ANSI_BOLD);

    /* Title */
    printf(" wb ");
    printf(ANSI_RESET ANSI_BG_BLUE ANSI_FG_WHITE);

    /* URL */
    printf(" ");
    int url_width = b->term_cols - 20;
    if (url_width < 10) url_width = 10;
    const char *url = b->current_url[0] ? b->current_url : "about:home";
    print_truncated(url, url_width);

    /* History indicators */
    printf(ANSI_BOLD);
    if (b->hist_pos > 0)
        printf(" [<]");
    if (b->hist_pos < b->hist_count - 1)
        printf(" [>]");

    printf(ANSI_RESET);

    /* Fill rest */
    int used = 5 + url_width + 1;
    if (b->hist_pos > 0)         used += 4;
    if (b->hist_pos < b->hist_count-1) used += 4;
    for (int i = used; i < b->term_cols; i++) putchar(' ');

    printf(ANSI_RESET "\n");

    /* Title line */
    term_move(2, 1);
    printf(ANSI_DIM);
    printf(" ");
    print_truncated(b->current_title[0] ? b->current_title : "wb — Terminal Browser",
                    b->term_cols - 2);
    printf(ANSI_RESET "\n");
}

/* ─── Page content ────────────────────────────────────── */

void render_page(Browser *b) {
    int content_top    = 3;  /* rows 1+2 = tab bar */
    int content_bottom = b->term_rows - 1;
    int visible_lines  = content_bottom - content_top;

    /* Collect lines into array for indexed access */
    int        total   = b->page_line_count;
    PageLine **lines   = NULL;
    if (total > 0) {
        lines = malloc(sizeof(PageLine*) * (size_t)total);
        if (lines) {
            PageLine *p = b->page_head;
            for (int i = 0; i < total && p; i++, p = p->next)
                lines[i] = p;
        }
    }

    /* Draw visible lines */
    for (int row = 0; row < visible_lines; row++) {
        int line_idx = b->scroll_top + row;
        term_move(content_top + row, 1);
        term_clear_line();

        if (!lines || line_idx >= total) continue;

        PageLine *pl = lines[line_idx];

        /* Indentation */
        int indent = pl->indent * 2;
        for (int i = 0; i < indent; i++) putchar(' ');

        int col_width = b->term_cols - indent - 1;
        if (col_width < 10) col_width = 10;

        /* Check if this line is the selected link */
        int is_selected = (pl->link_idx >= 0 && pl->link_idx == b->selected_link);

        switch (pl->type) {
            case ELEM_HEADING:
                printf(ANSI_FG_CYAN ANSI_BOLD);
                print_truncated(pl->text, col_width);
                printf(ANSI_RESET);
                break;

            case ELEM_LINK:
                if (is_selected) {
                    printf(ANSI_REVERSE ANSI_FG_YELLOW ANSI_BOLD);
                    printf("[%d] ", pl->link_idx + 1);
                    print_truncated(pl->text, col_width - 6);
                    printf(ANSI_RESET);
                } else {
                    printf(ANSI_FG_BLUE ANSI_UNDERLINE);
                    printf("[%d] ", pl->link_idx + 1);
                    print_truncated(pl->text, col_width - 6);
                    printf(ANSI_RESET);
                }
                break;

            case ELEM_IMAGE:
                printf(ANSI_FG_MAGENTA ANSI_DIM);
                print_truncated(pl->text, col_width);
                printf(ANSI_RESET);
                break;

            case ELEM_RULE:
                printf(ANSI_FG_BLUE ANSI_DIM);
                for (int i = 0; i < col_width; i++) putchar('-');
                printf(ANSI_RESET);
                break;

            case ELEM_PARAGRAPH_BREAK:
                break;

            case ELEM_INPUT:
                if (pl->input_idx == b->selected_input) {
                    printf(ANSI_REVERSE ANSI_FG_GREEN ANSI_BOLD);
                } else {
                    printf(ANSI_FG_GREEN);
                }
                print_truncated(pl->text, col_width);
                printf(ANSI_RESET);
                break;

            case ELEM_BUTTON:
                printf(ANSI_BG_BLUE ANSI_FG_WHITE ANSI_BOLD);
                print_truncated(pl->text, col_width);
                printf(ANSI_RESET);
                break;

            case ELEM_CODE:
            case ELEM_TEXT:
            default: {
                if (pl->code_style) {
                    printf(ANSI_FG_GREEN);
                } else if (pl->bold && pl->italic) {
                    printf(ANSI_BOLD ANSI_ITALIC);
                } else if (pl->bold) {
                    printf(ANSI_BOLD);
                } else if (pl->italic) {
                    printf(ANSI_ITALIC);
                } else if (pl->dim) {
                    printf(ANSI_DIM);
                }
                print_truncated(pl->text, col_width);
                if (pl->code_style || pl->bold || pl->italic || pl->dim)
                    printf(ANSI_RESET);
                break;
            }
        }
    }

    free(lines);
}

/* ─── Help overlay ────────────────────────────────────── */

void render_help(Browser *b) {
    int w = b->term_cols < 60 ? b->term_cols : 60;
    int h = 28;
    int col = (b->term_cols - w) / 2 + 1;
    int row = (b->term_rows - h) / 2 + 1;

    const char *lines[] = {
        " wb — Terminal Web Browser by Shashank",
        " ─────────────────────────────────────",
        "",
        " NAVIGATION",
        "  g / o       Open URL bar",
        "  Enter       Follow selected link",
        "  Tab         Next link",
        "  Shift+Tab   Previous link",
        "  b           Back",
        "  f           Forward",
        "  r / Ctrl+R  Reload",
        "",
        " SCROLLING",
        "  j / Down    Down one line",
        "  k / Up      Up one line",
        "  d           Half-page down",
        "  u           Half-page up",
        "  G           Bottom",
        "  gg          Top",
        "",
        " OTHER",
        "  /           Search in page",
        "  n / N       Next/prev match",
        "  B           Bookmarks",
        "  m           Add bookmark",
        "  H           History",
        "  i           Page source",
        "  q           Quit   ? Close help",
        NULL
    };

    /* Draw box */
    printf(ANSI_SAVE_CUR);
    for (int r = 0; lines[r]; r++) {
        term_move(row + r, col);
        printf(ANSI_BG_BLACK ANSI_FG_WHITE);
        int lw = (int)strlen(lines[r]);
        printf("%s", lines[r]);
        for (int i = lw; i < w; i++) putchar(' ');
        printf(ANSI_RESET);
    }
    printf(ANSI_REST_CUR);
}

/* ─── Bookmarks overlay ───────────────────────────────── */

void render_bookmarks(Browser *b) {
    int w   = b->term_cols < 70 ? b->term_cols : 70;
    int col = (b->term_cols - w) / 2 + 1;
    int row = 3;
    int max = b->term_rows - 5;

    term_move(row, col);
    printf(ANSI_BG_BLACK ANSI_FG_CYAN ANSI_BOLD);
    printf(" BOOKMARKS (%d)", b->bm_count);
    {
        int used = 12 + (b->bm_count >= 10 ? 2 : 1);
        for (int i = used; i < w; i++) putchar(' ');
    }
    printf(ANSI_RESET);
    row++;

    if (b->bm_count == 0) {
        term_move(row, col);
        printf(ANSI_BG_BLACK ANSI_FG_WHITE);
        printf(" No bookmarks yet. Press 'm' to add one.");
        for (int i = 41; i < w; i++) putchar(' ');
        printf(ANSI_RESET);
        return;
    }

    for (int i = 0; i < b->bm_count && row < max + 3; i++, row++) {
        term_move(row, col);
        printf(ANSI_BG_BLACK ANSI_FG_WHITE);
        char entry[512];
        snprintf(entry, sizeof entry, " [%d] %s - %s",
                 i + 1, b->bookmarks[i].title, b->bookmarks[i].url);
        print_truncated(entry, w);
        printf(ANSI_RESET);
    }
}

/* ─── History overlay ─────────────────────────────────── */

void render_history_view(Browser *b) {
    int w   = b->term_cols < 70 ? b->term_cols : 70;
    int col = (b->term_cols - w) / 2 + 1;
    int row = 3;
    int max = b->term_rows - 5;

    term_move(row, col);
    printf(ANSI_BG_BLACK ANSI_FG_CYAN ANSI_BOLD);
    printf(" HISTORY (%d)", b->hist_count);
    {
        int used = 11 + (b->hist_count >= 10 ? 2 : 1);
        for (int i = used; i < w; i++) putchar(' ');
    }
    printf(ANSI_RESET);
    row++;

    int start = b->hist_count > max ? b->hist_count - max : 0;
    for (int i = b->hist_count - 1; i >= start && row < max + 3; i--, row++) {
        term_move(row, col);
        int is_cur = (i == b->hist_pos);
        if (is_cur) printf(ANSI_REVERSE ANSI_FG_YELLOW ANSI_BOLD);
        else        printf(ANSI_BG_BLACK ANSI_FG_WHITE);

        char entry[512];
        struct tm *tm_info = localtime(&b->history[i].visited);
        char time_str[20];
        strftime(time_str, sizeof time_str, "%m-%d %H:%M", tm_info);

        snprintf(entry, sizeof entry, " [%s] %s  %s",
                 time_str, b->history[i].title, b->history[i].url);
        print_truncated(entry, w);
        printf(ANSI_RESET);
    }
}

/* ─── Full redraw ─────────────────────────────────────── */

void render_draw(Browser *b) {
    printf(ANSI_CLEAR ANSI_HOME);
    render_tab_bar(b);
    render_page(b);
    render_status_bar(b);

    if (b->show_help)      render_help(b);
    if (b->show_bookmarks) render_bookmarks(b);
    if (b->show_history)   render_history_view(b);

    fflush(stdout);
}

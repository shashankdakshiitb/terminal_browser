/*
 * wb - Terminal Web Browser
 * Author: Shashank
 *
 * Keyboard input handling & form submission
 */

#include "browser.h"

#define KEY_UP    1000
#define KEY_DOWN  1001
#define KEY_RIGHT 1002
#define KEY_LEFT  1003
#define KEY_PGUP  1004
#define KEY_PGDN  1005
#define KEY_HOME  1006
#define KEY_END   1007
#define KEY_STAB  1008

/* ─── Scroll helpers ─────────────────────────────────── */

static int visible_lines(Browser *b) { return b->term_rows - 3; }

static void scroll_down(Browser *b, int n) {
    int max_scroll = b->page_line_count - visible_lines(b);
    if (max_scroll < 0) max_scroll = 0;
    b->scroll_top += n;
    if (b->scroll_top > max_scroll) b->scroll_top = max_scroll;
    b->need_redraw = 1;
}

static void scroll_up(Browser *b, int n) {
    b->scroll_top -= n;
    if (b->scroll_top < 0) b->scroll_top = 0;
    b->need_redraw = 1;
}

/* ─── Link navigation ────────────────────────────────── */

static int count_links(Browser *b) { return b->link_count; }

/* Return the page-line index of the nth link's first occurrence */
static int find_link_line(Browser *b, int link_idx) {
    int i = 0;
    PageLine *p = b->page_head;
    while (p) {
        if (p->link_idx == link_idx) return i;
        i++;
        p = p->next;
    }
    return -1;
}

static void scroll_to_line(Browser *b, int line_idx) {
    int vis  = visible_lines(b);
    int half = vis / 2;
    int top  = line_idx - half;
    if (top < 0) top = 0;
    int max  = b->page_line_count - vis;
    if (max < 0) max = 0;
    if (top > max) top = max;
    b->scroll_top = top;
    b->need_redraw = 1;
}

static void next_link(Browser *b) {
    int total = count_links(b);
    if (total == 0) return;

    int cur = b->selected_link;
    cur = (cur < 0) ? 0 : cur + 1;
    if (cur >= total) cur = 0;
    b->selected_link = cur;

    int line = find_link_line(b, cur);
    if (line >= 0) scroll_to_line(b, line);
    b->need_redraw = 1;
}

static void prev_link(Browser *b) {
    int total = count_links(b);
    if (total == 0) return;

    int cur = b->selected_link;
    cur = (cur <= 0) ? total - 1 : cur - 1;
    b->selected_link = cur;

    int line = find_link_line(b, cur);
    if (line >= 0) scroll_to_line(b, line);
    b->need_redraw = 1;
}

static void follow_selected_link(Browser *b) {
    if (b->selected_link < 0 || b->selected_link >= b->link_count) {
        browser_set_status(b, 1, "No link selected. Use Tab to select one.");
        return;
    }
    const char *url = b->links[b->selected_link].url;
    if (strncmp(url, "mailto:", 7) == 0) {
        browser_set_status(b, 0, "mailto: %s (cannot open email in terminal)",
                           url + 7);
        return;
    }
    browser_navigate(b, url);
}

/* ─── Form submission ────────────────────────────────── */

void input_submit_form(Browser *b) {
    if (b->selected_input < 0 || b->selected_input >= b->input_count) {
        browser_set_status(b, 1, "No input field selected");
        return;
    }

    InputField *inp   = &b->inputs[b->selected_input];
    int         fidx  = inp->form_idx;

    if (fidx < 0 || fidx >= b->form_count) {
        browser_set_status(b, 1, "Field is not part of a form");
        return;
    }

    Form *f = &b->forms[fidx];

    /* Build query string */
    char post_data[MAX_PATH_LEN * 4];
    post_data[0] = '\0';
    size_t pos   = 0;

    for (int i = f->input_start;
         i < f->input_start + f->input_count && i < b->input_count; i++) {
        InputField *field = &b->inputs[i];
        if (strcmp(field->type, "submit") == 0) continue;
        if (!field->name[0]) continue;

        char *ename = url_encode(field->name);
        char *eval  = url_encode(field->value);
        if (!ename || !eval) { free(ename); free(eval); continue; }

        size_t chunk = strlen(ename) + 1 + strlen(eval) + 1;
        if (pos + chunk < sizeof(post_data)) {
            if (pos > 0) post_data[pos++] = '&';
            memcpy(post_data + pos, ename, strlen(ename));
            pos += strlen(ename);
            post_data[pos++] = '=';
            memcpy(post_data + pos, eval, strlen(eval));
            pos += strlen(eval);
            post_data[pos] = '\0';
        }
        free(ename); free(eval);
    }

    if (strcmp(f->method, "get") == 0) {
        /* Append to URL */
        char url[MAX_URL_LEN];
        char *q = strchr(f->action, '?');
        if (q) {
            snprintf(url, MAX_URL_LEN, "%s&%s", f->action, post_data);
        } else {
            snprintf(url, MAX_URL_LEN, "%s?%s", f->action, post_data);
        }
        b->mode = MODE_NORMAL;
        b->selected_input = -1;
        browser_navigate(b, url);
    } else {
        /* POST */
        b->mode = MODE_NORMAL;
        b->selected_input = -1;
        browser_set_status(b, 0, "Submitting form...");
        render_draw(b);
        fflush(stdout);

        HttpResponse *resp = http_fetch(b, f->action, "POST", post_data, 0);
        if (!resp) {
            browser_set_status(b, 1, "Form submission failed");
            return;
        }
        strncpy(b->current_url, f->action, MAX_URL_LEN-1);
        page_clear(b);
        b->scroll_top    = 0;
        b->selected_link = -1;
        if (resp->body && resp->body_len > 0)
            html_render(b, resp->body, f->action);
        browser_add_to_history(b, b->current_url, b->current_title);
        browser_set_status(b, 0, "Form submitted [POST]");
        http_response_free(resp);
        b->need_redraw = 1;
    }
}

/* ─── URL bar ────────────────────────────────────────── */

void input_url_bar(Browser *b, int key) {
    switch (key) {
        case KEY_ENTER:
        case '\r':
            b->mode = MODE_NORMAL;
            printf(ANSI_HIDE_CUR);
            if (b->input_buf[0]) {
                char url[MAX_URL_LEN];
                if (strncmp(b->input_buf, "http://", 7)  != 0 &&
                    strncmp(b->input_buf, "https://", 8) != 0) {
                    /* Could be a search or bare domain */
                    if (strchr(b->input_buf, '.') &&
                        !strchr(b->input_buf, ' ')) {
                        snprintf(url, MAX_URL_LEN, "http://%.2040s", b->input_buf);
                    } else {
                        /* DuckDuckGo search */
                        char *enc = url_encode(b->input_buf);
                        snprintf(url, MAX_URL_LEN,
                                 "https://lite.duckduckgo.com/lite/?q=%s", enc);
                        free(enc);
                    }
                } else {
                    strncpy(url, b->input_buf, MAX_URL_LEN-1);
                    url[MAX_URL_LEN-1] = '\0';
                }
                browser_navigate(b, url);
            }
            b->input_buf[0] = '\0';
            b->input_pos    = 0;
            break;

        case KEY_ESC:
            b->mode = MODE_NORMAL;
            printf(ANSI_HIDE_CUR);
            b->input_buf[0] = '\0';
            b->input_pos    = 0;
            b->need_redraw  = 1;
            break;

        case KEY_BACKSP:
        case 127:
            if (b->input_pos > 0) {
                memmove(b->input_buf + b->input_pos - 1,
                        b->input_buf + b->input_pos,
                        strlen(b->input_buf) - (size_t)b->input_pos + 1);
                b->input_pos--;
                b->need_redraw = 1;
            }
            break;

        case KEY_CTRL_U:
            b->input_buf[0] = '\0';
            b->input_pos    = 0;
            b->need_redraw  = 1;
            break;

        case KEY_LEFT:
        case KEY_RIGHT:
            if (key == KEY_LEFT  && b->input_pos > 0) b->input_pos--;
            if (key == KEY_RIGHT && b->input_buf[b->input_pos]) b->input_pos++;
            b->need_redraw = 1;
            break;

        case KEY_HOME:
        case 1: /* Ctrl-A */
            b->input_pos = 0;
            b->need_redraw = 1;
            break;

        case KEY_END:
        case 5: /* Ctrl-E */
            b->input_pos = (int)strlen(b->input_buf);
            b->need_redraw = 1;
            break;

        default:
            if (key >= 32 && key < 256) {
                size_t len = strlen(b->input_buf);
                if (len < MAX_URL_LEN - 1) {
                    memmove(b->input_buf + b->input_pos + 1,
                            b->input_buf + b->input_pos,
                            len - (size_t)b->input_pos + 1);
                    b->input_buf[b->input_pos] = (char)key;
                    b->input_pos++;
                    b->need_redraw = 1;
                }
            }
            break;
    }
}

/* ─── Search mode ────────────────────────────────────── */

void input_search(Browser *b, int key) {
    switch (key) {
        case KEY_ENTER:
        case '\r':
            b->mode = MODE_NORMAL;
            if (b->input_buf[0]) {
                search_in_page(b, b->input_buf, 0);
            }
            break;

        case KEY_ESC:
            b->mode = MODE_NORMAL;
            b->input_buf[0] = '\0';
            b->input_pos    = 0;
            b->need_redraw  = 1;
            break;

        case KEY_BACKSP:
        case 127:
            if (b->input_pos > 0) {
                b->input_buf[--b->input_pos] = '\0';
                b->need_redraw = 1;
            }
            break;

        default:
            if (key >= 32 && key < 256) {
                size_t len = strlen(b->input_buf);
                if (len < MAX_URL_LEN - 1) {
                    b->input_buf[b->input_pos++] = (char)key;
                    b->input_buf[b->input_pos]   = '\0';
                    b->need_redraw = 1;
                }
            }
            break;
    }
}

/* ─── Form input mode ────────────────────────────────── */

void input_form_field(Browser *b, int key) {
    if (b->selected_input < 0 || b->selected_input >= b->input_count) {
        b->mode = MODE_NORMAL;
        return;
    }

    InputField *inp = &b->inputs[b->selected_input];

    switch (key) {
        case KEY_ENTER:
        case '\r':
            input_submit_form(b);
            break;

        case KEY_ESC:
            b->mode = MODE_NORMAL;
            b->selected_input = -1;
            b->need_redraw = 1;
            break;

        case KEY_BACKSP:
        case 127: {
            size_t len = strlen(inp->value);
            if (len > 0) {
                inp->value[len-1] = '\0';
                b->need_redraw = 1;
            }
            break;
        }

        case KEY_CTRL_U:
            inp->value[0] = '\0';
            b->need_redraw = 1;
            break;

        default:
            if (key >= 32 && key < 256) {
                size_t len = strlen(inp->value);
                if (len < 511) {
                    inp->value[len]   = (char)key;
                    inp->value[len+1] = '\0';
                    b->need_redraw = 1;
                }
            }
            break;
    }
}

/* ─── Static 'gg' detection ──────────────────────────── */

static int s_last_key = 0;

/* ─── Main key dispatcher ────────────────────────────── */

void input_handle_key(Browser *b, int key) {
    /* Overlay dismissal first */
    if (b->show_help || b->show_bookmarks || b->show_history) {
        if (key == '?' || key == 'B' || key == 'H' ||
            key == KEY_ESC || key == 'q') {
            b->show_help      = 0;
            b->show_bookmarks = 0;
            b->show_history   = 0;
            b->need_redraw    = 1;
            s_last_key = 0;
            return;
        }

        /* Navigate history with Enter */
        if (b->show_history && key == KEY_ENTER) {
            b->show_history = 0;
            browser_navigate(b, b->history[b->hist_pos].url);
            return;
        }
    }

    /* Delegate based on mode */
    switch (b->mode) {
        case MODE_URL:
            input_url_bar(b, key);
            return;
        case MODE_SEARCH:
            input_search(b, key);
            return;
        case MODE_INPUT:
            input_form_field(b, key);
            return;
        default:
            break;
    }

    /* Normal mode key bindings */
    switch (key) {
        /* Quit */
        case 'q':
        case KEY_CTRL_Q:
        case KEY_CTRL_D:
            b->running = 0;
            break;

        /* URL bar */
        case 'g':
            if (s_last_key == 'g') {
                /* gg = top of page */
                b->scroll_top  = 0;
                b->need_redraw = 1;
                s_last_key = 0;
                return;
            }
            s_last_key = 'g';
            /* Open URL bar */
            b->mode = MODE_URL;
            if (b->current_url[0] && strcmp(b->current_url, "about:home") != 0) {
                strncpy(b->input_buf, b->current_url, MAX_URL_LEN-1);
                b->input_buf[MAX_URL_LEN-1] = '\0';
                b->input_pos = (int)strlen(b->input_buf);
            } else {
                b->input_buf[0] = '\0';
                b->input_pos = 0;
            }
            b->need_redraw = 1;
            return;

        case 'o':
        case KEY_CTRL_L:
            b->mode         = MODE_URL;
            b->input_buf[0] = '\0';
            b->input_pos    = 0;
            b->need_redraw  = 1;
            break;

        /* Scrolling */
        case 'j':
        case KEY_DOWN:
            scroll_down(b, 1);
            break;

        case 'k':
        case KEY_UP:
            scroll_up(b, 1);
            break;

        case 'd':
        case KEY_CTRL_F:
        case KEY_PGDN:
            scroll_down(b, visible_lines(b) / 2);
            break;

        case 'u':
        case KEY_CTRL_B:
        case KEY_PGUP:
            scroll_up(b, visible_lines(b) / 2);
            break;

        case 'G':
        case KEY_END: {
            int max = b->page_line_count - visible_lines(b);
            if (max < 0) max = 0;
            b->scroll_top  = max;
            b->need_redraw = 1;
            break;
        }

        case KEY_HOME:
            b->scroll_top  = 0;
            b->need_redraw = 1;
            break;

        /* Link navigation */
        case KEY_TAB:
            next_link(b);
            break;

        case KEY_STAB:
            prev_link(b);
            break;

        case KEY_ENTER:
        case '\r':
            follow_selected_link(b);
            break;

        /* History */
        case 'b':
        case KEY_LEFT:
            browser_go_back(b);
            break;

        case 'f':
        case KEY_RIGHT:
            browser_go_forward(b);
            break;

        /* Reload */
        case 'r':
        case KEY_CTRL_R:
            browser_reload(b);
            break;

        /* Search */
        case '/':
            b->mode         = MODE_SEARCH;
            b->input_buf[0] = '\0';
            b->input_pos    = 0;
            b->need_redraw  = 1;
            break;

        case 'n':
            if (b->input_buf[0])
                search_in_page(b, b->input_buf, 1);
            break;

        case 'N':
            if (b->input_buf[0])
                search_in_page(b, b->input_buf, -1);
            break;

        /* Bookmarks */
        case 'B':
            b->show_bookmarks = !b->show_bookmarks;
            b->show_history   = 0;
            b->show_help      = 0;
            b->need_redraw    = 1;
            break;

        case 'm':
            bookmarks_add(b, b->current_url, b->current_title);
            browser_set_status(b, 0, "Bookmarked: %s", b->current_title);
            b->need_redraw = 1;
            break;

        /* History */
        case 'H':
            b->show_history   = !b->show_history;
            b->show_bookmarks = 0;
            b->show_help      = 0;
            b->need_redraw    = 1;
            break;

        /* Page source */
        case 'i':
            if (b->current_url[0] && strcmp(b->current_url, "about:home") != 0) {
                browser_set_status(b, 0, "Loading source for %s...", b->current_url);
                render_draw(b);
                fflush(stdout);
                HttpResponse *resp = http_fetch(b, b->current_url, "GET", NULL, 0);
                if (resp && resp->body) {
                    page_clear(b);
                    b->scroll_top    = 0;
                    b->selected_link = -1;
                    char *line = strtok(resp->body, "\n");
                    while (line) {
                        page_add_line(b, line, ELEM_CODE, NULL, -1, 0, 0, 0, 1, 0);
                        line = strtok(NULL, "\n");
                    }
                    browser_set_status(b, 0, "Source view: %s", b->current_url);
                    http_response_free(resp);
                }
            }
            b->need_redraw = 1;
            break;

        /* Help */
        case '?':
            b->show_help      = !b->show_help;
            b->show_bookmarks = 0;
            b->show_history   = 0;
            b->need_redraw    = 1;
            break;

        /* Home */
        case KEY_ESC:
        case '~':
            browser_show_home(b);
            break;

        /* Number + Enter: jump to link by number */
        case '1': case '2': case '3': case '4': case '5':
        case '6': case '7': case '8': case '9': {
            int n = key - '0' - 1;
            if (n >= 0 && n < b->link_count) {
                b->selected_link = n;
                int line = find_link_line(b, n);
                if (line >= 0) scroll_to_line(b, line);
                b->need_redraw = 1;
            }
            break;
        }

        default:
            break;
    }

    s_last_key = (key == 'g') ? key : 0;
}

/*
 * wb - Terminal Web Browser
 * Author: Shashank
 *
 * Core browser logic: init, navigation, event loop
 */

#include "browser.h"

static volatile int g_sigwinch = 0;

static void sigwinch_handler(int sig) {
    (void)sig;
    g_sigwinch = 1;
}

static void sigint_handler(int sig) {
    (void)sig;
    /* handled via key read returning KEY_CTRL_C */
}

/* ─── Init / free ─────────────────────────────────────── */

Browser *browser_init(void) {
    Browser *b = calloc(1, sizeof(Browser));
    if (!b) return NULL;

    b->selected_link  = -1;
    b->selected_input = -1;
    b->hist_pos       = -1;
    b->running        = 1;
    b->need_redraw    = 1;

    /* User-Agent */
    snprintf(b->user_agent, sizeof(b->user_agent),
             "wb/1.0 (terminal browser; by Shashank; "
             "+https://github.com/shashank/wb)");

    /* Config dir */
    const char *home = getenv("HOME");
    if (!home) home = "/tmp";
    snprintf(b->config_dir, sizeof(b->config_dir), "%s/.wb", home);
    config_ensure_dir(b->config_dir);

    /* Load persistent data */
    cookies_load(b);
    bookmarks_load(b);

    /* Terminal */
    term_get_size(&b->term_rows, &b->term_cols);
    term_enter_raw(b);

    /* Signals */
    signal(SIGWINCH, sigwinch_handler);
    signal(SIGINT,   sigint_handler);
    signal(SIGPIPE,  SIG_IGN);

    return b;
}

void browser_free(Browser *b) {
    if (!b) return;

    term_exit_raw(b);
    printf(ANSI_SHOW_CUR ANSI_ALT_OFF);
    fflush(stdout);

    cookies_save(b);
    bookmarks_save(b);

    page_clear(b);
    free(b);
}

/* ─── Status message ─────────────────────────────────── */

void browser_set_status(Browser *b, int is_error, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b->status_msg, MAX_STATUS_LEN, fmt, ap);
    va_end(ap);
    b->status_is_error = is_error;
    b->need_redraw     = 1;
}

/* ─── Navigation ─────────────────────────────────────── */

void browser_add_to_history(Browser *b, const char *url, const char *title) {
    /* Truncate forward history when navigating to a new page */
    if (b->hist_pos < b->hist_count - 1) {
        b->hist_count = b->hist_pos + 1;
    }

    if (b->hist_count >= MAX_HISTORY) {
        /* Shift history left */
        memmove(b->history, b->history + 1,
                (MAX_HISTORY - 1) * sizeof(HistoryEntry));
        b->hist_count = MAX_HISTORY - 1;
    }

    HistoryEntry *e = &b->history[b->hist_count];
    strncpy(e->url,   url,   MAX_URL_LEN   - 1);
    strncpy(e->title, title, MAX_TITLE_LEN - 1);
    e->url[MAX_URL_LEN - 1]   = '\0';
    e->title[MAX_TITLE_LEN-1] = '\0';
    e->visited = time(NULL);

    b->hist_pos   = b->hist_count;
    b->hist_count = b->hist_count + 1;
}

void browser_navigate(Browser *b, const char *url) {
    if (!url || !*url) return;

    /* Resolve relative URL against current */
    char resolved[MAX_URL_LEN];
    if (b->current_url[0] &&
        strncmp(url, "http://", 7)  != 0 &&
        strncmp(url, "https://", 8) != 0) {
        char *r = url_resolve(b->current_url, url);
        if (r) {
            strncpy(resolved, r, MAX_URL_LEN - 1);
            resolved[MAX_URL_LEN-1] = '\0';
            free(r);
        } else {
            strncpy(resolved, url, MAX_URL_LEN - 1);
            resolved[MAX_URL_LEN-1] = '\0';
        }
    } else {
        strncpy(resolved, url, MAX_URL_LEN - 1);
        resolved[MAX_URL_LEN-1] = '\0';
    }

    browser_set_status(b, 0, "Loading %s...", resolved);
    render_draw(b);
    fflush(stdout);

    HttpResponse *resp = http_fetch(b, resolved, "GET", NULL, 0);
    if (!resp) {
        browser_set_status(b, 1, "Error: failed to connect to %s", resolved);
        b->need_redraw = 1;
        return;
    }

    if (resp->status_code >= 400) {
        browser_set_status(b, 1, "HTTP %d: %s", resp->status_code, resolved);
    } else {
        browser_set_status(b, 0, "Loaded %s [HTTP %d]",
                           resolved, resp->status_code);
    }

    strncpy(b->current_url, resolved, MAX_URL_LEN - 1);
    b->current_url[MAX_URL_LEN-1] = '\0';

    /* Render page */
    page_clear(b);
    b->scroll_top    = 0;
    b->selected_link = -1;
    b->source_view   = 0;

    if (resp->body && resp->body_len > 0) {
        /* Detect content type */
        int is_html = 1;
        if (resp->content_type[0]) {
            if (strstr(resp->content_type, "text/plain") ||
                strstr(resp->content_type, "application/json")) {
                is_html = 0;
            }
        }

        if (is_html) {
            html_render(b, resp->body, resolved);
        } else {
            /* Plain text */
            char *body_copy = str_dup_n(resp->body, resp->body_len);
            char *line = strtok(body_copy, "\n");
            while (line) {
                page_add_line(b, line, ELEM_TEXT, NULL, -1, 0, 0, 0, 1, 0);
                line = strtok(NULL, "\n");
            }
            free(body_copy);
        }
    }

    if (b->current_title[0] == '\0') {
        /* Use URL as title */
        strncpy(b->current_title, resolved, MAX_TITLE_LEN - 1);
        b->current_title[MAX_TITLE_LEN-1] = '\0';
    }

    browser_add_to_history(b, resolved, b->current_title);
    http_response_free(resp);
    b->need_redraw = 1;
}

void browser_go_back(Browser *b) {
    if (b->hist_pos <= 0) {
        browser_set_status(b, 0, "No previous page in history");
        return;
    }
    b->hist_pos--;
    const char *url = b->history[b->hist_pos].url;
    browser_set_status(b, 0, "Loading %s...", url);
    render_draw(b);
    fflush(stdout);

    HttpResponse *resp = http_fetch(b, url, "GET", NULL, 0);
    if (!resp) {
        browser_set_status(b, 1, "Error fetching %s", url);
        return;
    }

    strncpy(b->current_url,   url,                           MAX_URL_LEN   - 1);
    strncpy(b->current_title, b->history[b->hist_pos].title, MAX_TITLE_LEN - 1);
    b->current_url[MAX_URL_LEN-1]     = '\0';
    b->current_title[MAX_TITLE_LEN-1] = '\0';

    page_clear(b);
    b->scroll_top    = 0;
    b->selected_link = -1;

    if (resp->body && resp->body_len > 0)
        html_render(b, resp->body, url);

    browser_set_status(b, 0, "Loaded %s [back]", url);
    http_response_free(resp);
    b->need_redraw = 1;
}

void browser_go_forward(Browser *b) {
    if (b->hist_pos >= b->hist_count - 1) {
        browser_set_status(b, 0, "No next page in history");
        return;
    }
    b->hist_pos++;
    const char *url = b->history[b->hist_pos].url;
    browser_set_status(b, 0, "Loading %s...", url);
    render_draw(b);
    fflush(stdout);

    HttpResponse *resp = http_fetch(b, url, "GET", NULL, 0);
    if (!resp) {
        browser_set_status(b, 1, "Error fetching %s", url);
        return;
    }

    strncpy(b->current_url,   url,                           MAX_URL_LEN   - 1);
    strncpy(b->current_title, b->history[b->hist_pos].title, MAX_TITLE_LEN - 1);
    b->current_url[MAX_URL_LEN-1]     = '\0';
    b->current_title[MAX_TITLE_LEN-1] = '\0';

    page_clear(b);
    b->scroll_top    = 0;
    b->selected_link = -1;

    if (resp->body && resp->body_len > 0)
        html_render(b, resp->body, url);

    browser_set_status(b, 0, "Loaded %s [forward]", url);
    http_response_free(resp);
    b->need_redraw = 1;
}

void browser_reload(Browser *b) {
    if (b->current_url[0])
        browser_navigate(b, b->current_url);
}

void browser_show_home(Browser *b) {
    page_clear(b);
    b->scroll_top    = 0;
    b->selected_link = -1;
    b->source_view   = 0;
    strncpy(b->current_title, "wb - Terminal Web Browser", MAX_TITLE_LEN - 1);
    strncpy(b->current_url,   "about:home",                MAX_URL_LEN   - 1);

    page_add_line(b, "", ELEM_PARAGRAPH_BREAK, NULL, -1, 0, 0, 0, 0, 0);
    page_add_line(b, "wb - Terminal Web Browser", ELEM_HEADING, NULL, -1, 0, 1, 0, 0, 0);
    page_add_line(b, "Written in C by Shashank", ELEM_TEXT, NULL, -1, 0, 0, 1, 0, 0);
    page_add_line(b, "", ELEM_RULE, NULL, -1, 0, 0, 0, 0, 0);
    page_add_line(b, "", ELEM_PARAGRAPH_BREAK, NULL, -1, 0, 0, 0, 0, 0);
    page_add_line(b, "KEYBOARD SHORTCUTS", ELEM_HEADING, NULL, -1, 0, 1, 0, 0, 0);
    page_add_line(b, "", ELEM_PARAGRAPH_BREAK, NULL, -1, 0, 0, 0, 0, 0);

    const char *shortcuts[][2] = {
        {"g / o",         "Open URL bar"},
        {"Enter",         "Follow selected link"},
        {"Tab / Shift+Tab","Cycle through links"},
        {"j / Down",      "Scroll down one line"},
        {"k / Up",        "Scroll up one line"},
        {"d / Ctrl+F",    "Scroll half-page down"},
        {"u / Ctrl+B",    "Scroll half-page up"},
        {"G",             "Go to bottom of page"},
        {"gg",            "Go to top of page"},
        {"b",             "Go back in history"},
        {"f",             "Go forward in history"},
        {"r / Ctrl+R",    "Reload current page"},
        {"/",             "Search in page"},
        {"n",             "Next search result"},
        {"N",             "Previous search result"},
        {"B",             "Show/hide bookmarks"},
        {"m",             "Add current page to bookmarks"},
        {"H",             "Show/hide history"},
        {"i",             "View page source"},
        {"?",             "Show/hide help"},
        {"q / Ctrl+Q",    "Quit"},
        {NULL, NULL}
    };

    for (int i = 0; shortcuts[i][0]; i++) {
        char line[256];
        snprintf(line, sizeof(line), "  %-22s  %s",
                 shortcuts[i][0], shortcuts[i][1]);
        page_add_line(b, line, ELEM_TEXT, NULL, -1, 0, 0, 0, 0, 0);
    }

    page_add_line(b, "", ELEM_PARAGRAPH_BREAK, NULL, -1, 0, 0, 0, 0, 0);
    page_add_line(b, "QUICK LINKS", ELEM_HEADING, NULL, -1, 0, 1, 0, 0, 0);
    page_add_line(b, "", ELEM_PARAGRAPH_BREAK, NULL, -1, 0, 0, 0, 0, 0);

    struct { const char *url; const char *label; } links[] = {
        {"https://example.com",        "Example.com"},
        {"https://en.wikipedia.org",   "Wikipedia"},
        {"https://news.ycombinator.com","Hacker News"},
        {"https://lite.cnn.com",       "CNN Lite"},
        {NULL, NULL}
    };

    for (int i = 0; links[i].url; i++) {
        int idx = b->link_count;
        if (idx < MAX_LINKS) {
            strncpy(b->links[idx].url,  links[i].url,   MAX_URL_LEN - 1);
            strncpy(b->links[idx].text, links[i].label, 255);
            b->links[idx].url[MAX_URL_LEN-1] = '\0';
            b->links[idx].text[255]          = '\0';
            b->link_count++;
            page_add_line(b, links[i].label, ELEM_LINK,
                          links[i].url, idx, 2, 0, 0, 0, 0);
        }
    }

    b->need_redraw = 1;
    browser_set_status(b, 0, "Press 'g' or 'o' to open a URL  |  '?' for help");
}

/* ─── Main event loop ────────────────────────────────── */

void browser_run(Browser *b) {
    printf(ANSI_ALT_ON ANSI_HIDE_CUR);
    fflush(stdout);

    while (b->running) {
        /* Handle terminal resize */
        if (g_sigwinch) {
            g_sigwinch = 0;
            term_get_size(&b->term_rows, &b->term_cols);
            b->need_redraw = 1;
        }

        if (b->need_redraw) {
            render_draw(b);
            b->need_redraw = 0;
        }

        fflush(stdout);

        int key = term_read_key();
        if (key == -1) continue;

        input_handle_key(b, key);
    }
}

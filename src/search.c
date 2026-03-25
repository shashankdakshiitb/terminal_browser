/*
 * wb - Terminal Web Browser
 * Author: Shashank
 *
 * In-page search
 */

#include "browser.h"

/* Forward: index of the search match relative to scroll_top */
static int s_search_line = -1;

/* Internal visible line count helper */
static int vis_lines(Browser *b) {
    return b->term_rows - 3;
}

void search_in_page(Browser *b, const char *query, int direction) {
    if (!query || !*query) return;

    /* Convert to array for random access */
    int        total = b->page_line_count;
    PageLine **lines = malloc(sizeof(PageLine*) * (size_t)(total ? total : 1));
    if (!lines) return;

    PageLine *p = b->page_head;
    for (int i = 0; i < total && p; i++, p = p->next)
        lines[i] = p;

    /* Case-insensitive search */
    char q_lower[MAX_URL_LEN];
    strncpy(q_lower, query, MAX_URL_LEN - 1);
    q_lower[MAX_URL_LEN-1] = '\0';
    str_lower(q_lower);

    int start;
    if (direction == 0) {
        /* Fresh search — from top */
        start = 0;
    } else if (direction > 0) {
        /* Next */
        start = (s_search_line >= 0) ? s_search_line + 1 : 0;
    } else {
        /* Previous */
        start = (s_search_line > 0) ? s_search_line - 1 : total - 1;
    }

    int found = -1;
    if (direction >= 0) {
        /* Search forward */
        for (int i = 0; i < total; i++) {
            int idx = (start + i) % total;
            if (!lines[idx]->text) continue;
            char text_lower[MAX_LINE_LEN];
            strncpy(text_lower, lines[idx]->text, MAX_LINE_LEN - 1);
            text_lower[MAX_LINE_LEN-1] = '\0';
            str_lower(text_lower);
            if (strstr(text_lower, q_lower)) {
                found = idx;
                break;
            }
        }
    } else {
        /* Search backward */
        int from = (start < 0) ? total - 1 : start;
        for (int i = 0; i < total; i++) {
            int idx = ((from - i) + total) % total;
            if (!lines[idx]->text) continue;
            char text_lower[MAX_LINE_LEN];
            strncpy(text_lower, lines[idx]->text, MAX_LINE_LEN - 1);
            text_lower[MAX_LINE_LEN-1] = '\0';
            str_lower(text_lower);
            if (strstr(text_lower, q_lower)) {
                found = idx;
                break;
            }
        }
    }

    free(lines);

    if (found >= 0) {
        int vl = vis_lines(b);
        s_search_line  = found;
        b->scroll_top  = found - vl / 2;
        if (b->scroll_top < 0) b->scroll_top = 0;
        int max = total - vl;
        if (max < 0) max = 0;
        if (b->scroll_top > max) b->scroll_top = max;
        b->need_redraw = 1;
        browser_set_status(b, 0, "Match at line %d  --  n/N for next/prev",
                           found + 1);
    } else {
        s_search_line = -1;
        browser_set_status(b, 1, "Pattern not found: %s", query);
        b->need_redraw = 1;
    }
}

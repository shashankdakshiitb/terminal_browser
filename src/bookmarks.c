/*
 * wb - Terminal Web Browser
 * Author: Shashank
 *
 * Bookmark management
 */

#include "browser.h"

static char bm_path_buf[768];

static const char *bm_file(Browser *b) {
    snprintf(bm_path_buf, sizeof bm_path_buf,
             "%s/bookmarks.txt", b->config_dir);
    return bm_path_buf;
}

void bookmarks_load(Browser *b) {
    const char *path = bm_file(b);
    char *data = read_file(path);
    if (!data) return;

    char *line = strtok(data, "\n");
    while (line && b->bm_count < MAX_BOOKMARKS) {
        if (line[0] == '#' || !*line) { line = strtok(NULL, "\n"); continue; }

        /* Format: url\ttitle\tadded_timestamp */
        char *fields[3];
        int   f = 0;
        char *tok = strtok(line, "\t");
        while (tok && f < 3) { fields[f++] = tok; tok = strtok(NULL, "\t"); }

        if (f >= 2) {
            Bookmark *bk = &b->bookmarks[b->bm_count];
            strncpy(bk->url,   fields[0], MAX_URL_LEN   - 1);
            strncpy(bk->title, fields[1], MAX_TITLE_LEN - 1);
            bk->url[MAX_URL_LEN-1]   = '\0';
            bk->title[MAX_TITLE_LEN-1] = '\0';
            bk->added = f >= 3 ? (time_t)atol(fields[2]) : time(NULL);
            b->bm_count++;
        }

        line = strtok(NULL, "\n");
    }

    free(data);
}

void bookmarks_save(Browser *b) {
    const char *path = bm_file(b);
    FILE *f = fopen(path, "w");
    if (!f) return;

    fprintf(f, "# wb bookmarks — by Shashank\n");
    for (int i = 0; i < b->bm_count; i++) {
        Bookmark *bk = &b->bookmarks[i];
        fprintf(f, "%s\t%s\t%ld\n", bk->url, bk->title, (long)bk->added);
    }

    fclose(f);
}

void bookmarks_add(Browser *b, const char *url, const char *title) {
    if (!url || !*url) return;

    /* Check for duplicate */
    for (int i = 0; i < b->bm_count; i++) {
        if (strcmp(b->bookmarks[i].url, url) == 0) return;
    }

    if (b->bm_count >= MAX_BOOKMARKS) return;

    Bookmark *bk = &b->bookmarks[b->bm_count];
    strncpy(bk->url,   url,   MAX_URL_LEN   - 1);
    strncpy(bk->title, title[0] ? title : url, MAX_TITLE_LEN - 1);
    bk->url[MAX_URL_LEN-1]     = '\0';
    bk->title[MAX_TITLE_LEN-1] = '\0';
    bk->added = time(NULL);
    b->bm_count++;
}

void bookmarks_remove(Browser *b, int idx) {
    if (idx < 0 || idx >= b->bm_count) return;
    memmove(&b->bookmarks[idx], &b->bookmarks[idx+1],
            (size_t)(b->bm_count - idx - 1) * sizeof(Bookmark));
    b->bm_count--;
}

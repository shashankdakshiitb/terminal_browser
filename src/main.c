/*
 * wb - Terminal Web Browser
 * Written entirely in C
 * Author: Shashank
 * All rights reserved.
 *
 * A fully functional, production-ready terminal-based web browser
 * with HTTP/HTTPS support, HTML rendering, navigation, bookmarks,
 * history, cookies, and form submission.
 */

#include "browser.h"

int main(int argc, char *argv[]) {
    Browser *browser = browser_init();
    if (!browser) {
        fprintf(stderr, "wb: fatal: could not initialize browser\n");
        return EXIT_FAILURE;
    }

    if (argc > 1) {
        char url[MAX_URL_LEN];
        if (strncmp(argv[1], "http://", 7) != 0 &&
            strncmp(argv[1], "https://", 8) != 0) {
            snprintf(url, MAX_URL_LEN, "http://%s", argv[1]);
        } else {
            strncpy(url, argv[1], MAX_URL_LEN - 1);
            url[MAX_URL_LEN - 1] = '\0';
        }
        browser_navigate(browser, url);
    } else {
        browser_show_home(browser);
    }

    browser_run(browser);
    browser_free(browser);
    return EXIT_SUCCESS;
}

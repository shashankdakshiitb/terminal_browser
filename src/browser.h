/*
 * wb - Terminal Web Browser
 * Author: Shashank
 *
 * Core browser header - defines all structures and function prototypes
 */

#ifndef BROWSER_H
#define BROWSER_H

#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <signal.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <netdb.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <termios.h>
#include <stdarg.h>

/* ─── Limits ─────────────────────────────────────────── */
#define MAX_URL_LEN        2048
#define MAX_HOST_LEN       512
#define MAX_PATH_LEN       1024
#define MAX_HEADER_LEN     8192
#define MAX_BODY_LEN       (2 * 1024 * 1024)  /* 2 MB */
#define MAX_LINE_LEN       4096
#define MAX_HISTORY        256
#define MAX_BOOKMARKS      128
#define MAX_COOKIES        512
#define MAX_LINKS          1024
#define MAX_INPUTS         64
#define MAX_STATUS_LEN     256
#define MAX_COOKIE_NAME    256
#define MAX_COOKIE_VAL     1024
#define MAX_TITLE_LEN      256
#define MAX_REDIRECT       10
#define CONNECT_TIMEOUT    15
#define READ_TIMEOUT       30
#define DEFAULT_PORT_HTTP  80
#define DEFAULT_PORT_HTTPS 443

/* ─── ANSI escape codes ──────────────────────────────── */
#define ANSI_RESET       "\x1b[0m"
#define ANSI_BOLD        "\x1b[1m"
#define ANSI_DIM         "\x1b[2m"
#define ANSI_ITALIC      "\x1b[3m"
#define ANSI_UNDERLINE   "\x1b[4m"
#define ANSI_REVERSE     "\x1b[7m"
#define ANSI_FG_BLACK    "\x1b[30m"
#define ANSI_FG_RED      "\x1b[31m"
#define ANSI_FG_GREEN    "\x1b[32m"
#define ANSI_FG_YELLOW   "\x1b[33m"
#define ANSI_FG_BLUE     "\x1b[34m"
#define ANSI_FG_MAGENTA  "\x1b[35m"
#define ANSI_FG_CYAN     "\x1b[36m"
#define ANSI_FG_WHITE    "\x1b[37m"
#define ANSI_BG_BLACK    "\x1b[40m"
#define ANSI_BG_BLUE     "\x1b[44m"
#define ANSI_BG_WHITE    "\x1b[47m"
#define ANSI_CLEAR       "\x1b[2J"
#define ANSI_HOME        "\x1b[H"
#define ANSI_CLEAR_LINE  "\x1b[2K"
#define ANSI_SAVE_CUR    "\x1b[s"
#define ANSI_REST_CUR    "\x1b[u"
#define ANSI_HIDE_CUR    "\x1b[?25l"
#define ANSI_SHOW_CUR    "\x1b[?25h"
#define ANSI_MOVE(r,c)   "\x1b[" #r ";" #c "H"
#define ANSI_ALT_ON      "\x1b[?1049h"
#define ANSI_ALT_OFF     "\x1b[?1049l"
#define ANSI_MOUSE_ON    "\x1b[?1000h\x1b[?1006h"
#define ANSI_MOUSE_OFF   "\x1b[?1000l\x1b[?1006l"

/* ─── Key codes ──────────────────────────────────────── */
#define KEY_ESC     27
#define KEY_ENTER   10
#define KEY_CTRL_C  3
#define KEY_CTRL_D  4
#define KEY_CTRL_F  6
#define KEY_CTRL_B  2
#define KEY_CTRL_G  7
#define KEY_CTRL_L  12
#define KEY_CTRL_N  14
#define KEY_CTRL_P  16
#define KEY_CTRL_Q  17
#define KEY_CTRL_R  18
#define KEY_CTRL_U  21
#define KEY_CTRL_W  23
#define KEY_BACKSP  8
#define KEY_TAB     9

/* ─── Page element types ─────────────────────────────── */
typedef enum {
    ELEM_TEXT = 0,
    ELEM_HEADING,
    ELEM_LINK,
    ELEM_IMAGE,
    ELEM_RULE,
    ELEM_LIST_ITEM,
    ELEM_CODE,
    ELEM_BLOCKQUOTE,
    ELEM_PARAGRAPH_BREAK,
    ELEM_INPUT,
    ELEM_BUTTON,
    ELEM_FORM_START,
    ELEM_FORM_END
} ElemType;

/* ─── Page line ──────────────────────────────────────── */
typedef struct PageLine {
    char        *text;
    ElemType     type;
    char        *href;
    int          link_idx;
    int          input_idx;
    int          indent;
    int          bold;
    int          italic;
    int          code_style;
    int          dim;
    struct PageLine *next;
} PageLine;

/* ─── Link table ─────────────────────────────────────── */
typedef struct {
    char url[MAX_URL_LEN];
    char text[256];
} Link;

/* ─── Input field ────────────────────────────────────── */
typedef struct {
    char name[128];
    char value[512];
    char type[32];          /* text, password, hidden, submit, checkbox */
    char placeholder[128];
    int  form_idx;
    int  line_no;
} InputField;

/* ─── Form ───────────────────────────────────────────── */
typedef struct {
    char action[MAX_URL_LEN];
    char method[16];
    int  input_start;
    int  input_count;
} Form;

/* ─── Cookie ─────────────────────────────────────────── */
typedef struct {
    char domain[MAX_HOST_LEN];
    char path[MAX_PATH_LEN];
    char name[MAX_COOKIE_NAME];
    char value[MAX_COOKIE_VAL];
    time_t expires;
    int  secure;
    int  httponly;
} Cookie;

/* ─── Bookmark ───────────────────────────────────────── */
typedef struct {
    char url[MAX_URL_LEN];
    char title[MAX_TITLE_LEN];
    time_t added;
} Bookmark;

/* ─── History entry ──────────────────────────────────── */
typedef struct {
    char url[MAX_URL_LEN];
    char title[MAX_TITLE_LEN];
    time_t visited;
} HistoryEntry;

/* ─── HTTP Response ──────────────────────────────────── */
typedef struct {
    int    status_code;
    char   content_type[128];
    char   location[MAX_URL_LEN];
    char  *body;
    size_t body_len;
    char  *raw_headers;
    int    chunked;
    int    compressed;
    char   charset[32];
} HttpResponse;

/* ─── Download progress ──────────────────────────────── */
typedef struct {
    long   total;
    long   received;
    time_t start_time;
} DownloadProgress;

/* ─── Browser state ──────────────────────────────────── */
typedef struct {
    /* Navigation */
    char         current_url[MAX_URL_LEN];
    char         current_title[MAX_TITLE_LEN];

    /* Page content */
    PageLine    *page_head;
    PageLine    *page_tail;
    int          page_line_count;

    /* Links / forms */
    Link         links[MAX_LINKS];
    int          link_count;
    InputField   inputs[MAX_INPUTS];
    int          input_count;
    Form         forms[MAX_INPUTS];
    int          form_count;

    /* Viewport */
    int          term_rows;
    int          term_cols;
    int          scroll_top;        /* first visible line (0-indexed) */
    int          selected_link;     /* currently highlighted link (-1 = none) */
    int          selected_input;    /* focused input field (-1 = none) */

    /* History */
    HistoryEntry history[MAX_HISTORY];
    int          hist_count;
    int          hist_pos;          /* current position in history */

    /* Bookmarks */
    Bookmark     bookmarks[MAX_BOOKMARKS];
    int          bm_count;

    /* Cookies */
    Cookie       cookies[MAX_COOKIES];
    int          cookie_count;

    /* UI state */
    char         status_msg[MAX_STATUS_LEN];
    int          status_is_error;
    int          mode;              /* 0=normal, 1=url_input, 2=search, 3=cmd */
    char         input_buf[MAX_URL_LEN];
    int          input_pos;
    int          running;
    int          need_redraw;
    int          show_help;
    int          show_bookmarks;
    int          show_history;
    int          source_view;

    /* Download progress */
    DownloadProgress dl;

    /* Terminal saved state */
    struct termios orig_termios;
    int            raw_mode;

    /* Config */
    char          config_dir[512];
    char          user_agent[256];

} Browser;

/* ─── Mode constants ─────────────────────────────────── */
#define MODE_NORMAL    0
#define MODE_URL       1
#define MODE_SEARCH    2
#define MODE_CMD       3
#define MODE_INPUT     4

/* ─── Function prototypes ────────────────────────────── */

/* browser.c */
Browser    *browser_init(void);
void        browser_free(Browser *b);
void        browser_run(Browser *b);
void        browser_navigate(Browser *b, const char *url);
void        browser_go_back(Browser *b);
void        browser_go_forward(Browser *b);
void        browser_reload(Browser *b);
void        browser_show_home(Browser *b);
void        browser_add_to_history(Browser *b, const char *url, const char *title);
void        browser_set_status(Browser *b, int is_error, const char *fmt, ...);

/* http.c */
HttpResponse *http_fetch(Browser *b, const char *url, const char *method,
                         const char *post_data, int redirect_depth);
void          http_response_free(HttpResponse *r);
int           http_parse_url(const char *url, char *scheme, char *host,
                              int *port, char *path);
char         *url_encode(const char *str);
char         *url_resolve(const char *base, const char *href);

/* html.c */
void   html_render(Browser *b, const char *html, const char *base_url);
void   page_clear(Browser *b);
void   page_add_line(Browser *b, const char *text, ElemType type,
                     const char *href, int link_idx, int indent,
                     int bold, int italic, int code_style, int dim);

/* render.c */
void   render_draw(Browser *b);
void   render_status_bar(Browser *b);
void   render_tab_bar(Browser *b);
void   render_page(Browser *b);
void   render_help(Browser *b);
void   render_bookmarks(Browser *b);
void   render_history_view(Browser *b);
void   term_get_size(int *rows, int *cols);
void   term_move(int row, int col);
void   term_clear_line(void);
void   term_enter_raw(Browser *b);
void   term_exit_raw(Browser *b);
int    term_read_key(void);

/* cookies.c */
void   cookies_load(Browser *b);
void   cookies_save(Browser *b);
void   cookies_add(Browser *b, const char *domain, const char *set_cookie_hdr);
char  *cookies_build_header(Browser *b, const char *domain, const char *path, int secure);

/* bookmarks.c */
void   bookmarks_load(Browser *b);
void   bookmarks_save(Browser *b);
void   bookmarks_add(Browser *b, const char *url, const char *title);
void   bookmarks_remove(Browser *b, int idx);

/* input.c */
void   input_handle_key(Browser *b, int key);
void   input_url_bar(Browser *b, int key);
void   input_search(Browser *b, int key);
void   input_form_field(Browser *b, int key);
void   input_submit_form(Browser *b);

/* search.c */
void   search_in_page(Browser *b, const char *query, int next);

/* util.c */
char  *str_trim(char *s);
char  *str_dup_n(const char *s, size_t n);
void   str_lower(char *s);
char  *html_decode_entities(const char *s);
int    str_starts_with(const char *s, const char *prefix);
int    str_ends_with(const char *s, const char *suffix);
void   config_ensure_dir(const char *path);
char  *read_file(const char *path);
int    write_file(const char *path, const char *data, size_t len);

#endif /* BROWSER_H */

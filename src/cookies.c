/*
 * wb - Terminal Web Browser
 * Author: Shashank
 *
 * Cookie management — persistent storage and request/response handling
 */

#include "browser.h"

static char cookie_path_buf[768];

static const char *cookie_file(Browser *b) {
    snprintf(cookie_path_buf, sizeof cookie_path_buf,
             "%s/cookies.txt", b->config_dir);
    return cookie_path_buf;
}

/* ─── Persistence ────────────────────────────────────── */

void cookies_load(Browser *b) {
    const char *path = cookie_file(b);
    char *data = read_file(path);
    if (!data) return;

    char *line = strtok(data, "\n");
    while (line && b->cookie_count < MAX_COOKIES) {
        if (line[0] == '#' || !*line) { line = strtok(NULL, "\n"); continue; }

        /* Format: domain\tpath\tname\tvalue\texpires\tsecure\thttponly */
        char *fields[7];
        int   f = 0;
        char *tok = strtok(line, "\t");
        while (tok && f < 7) { fields[f++] = tok; tok = strtok(NULL, "\t"); }

        if (f >= 4) {
            Cookie *c = &b->cookies[b->cookie_count];
            strncpy(c->domain,  fields[0], MAX_HOST_LEN  - 1);
            strncpy(c->path,    fields[1], MAX_PATH_LEN  - 1);
            strncpy(c->name,    fields[2], MAX_COOKIE_NAME - 1);
            strncpy(c->value,   fields[3], MAX_COOKIE_VAL  - 1);
            c->domain[MAX_HOST_LEN-1]    = '\0';
            c->path[MAX_PATH_LEN-1]      = '\0';
            c->name[MAX_COOKIE_NAME-1]   = '\0';
            c->value[MAX_COOKIE_VAL-1]   = '\0';
            c->expires  = f >= 5 ? (time_t)atol(fields[4]) : 0;
            c->secure   = f >= 6 ? atoi(fields[5]) : 0;
            c->httponly = f >= 7 ? atoi(fields[6]) : 0;
            b->cookie_count++;
        }

        line = strtok(NULL, "\n");
    }

    free(data);
}

void cookies_save(Browser *b) {
    const char *path = cookie_file(b);
    FILE *f = fopen(path, "w");
    if (!f) return;

    fprintf(f, "# wb cookie file — by Shashank\n");
    time_t now = time(NULL);

    for (int i = 0; i < b->cookie_count; i++) {
        Cookie *c = &b->cookies[i];
        /* Skip expired cookies */
        if (c->expires > 0 && c->expires < now) continue;
        fprintf(f, "%s\t%s\t%s\t%s\t%ld\t%d\t%d\n",
                c->domain, c->path, c->name, c->value,
                (long)c->expires, c->secure, c->httponly);
    }

    fclose(f);
}

/* ─── Cookie matching ────────────────────────────────── */

static int domain_match(const char *cookie_domain, const char *request_host) {
    if (!cookie_domain || !request_host) return 0;
    if (strcmp(cookie_domain, request_host) == 0) return 1;

    /* Allow leading dot (e.g. .example.com matches sub.example.com) */
    if (cookie_domain[0] == '.') {
        size_t dlen = strlen(cookie_domain + 1);
        size_t hlen = strlen(request_host);
        if (hlen >= dlen &&
            strcmp(request_host + hlen - dlen, cookie_domain + 1) == 0)
            return 1;
    }
    return 0;
}

static int path_match(const char *cookie_path, const char *request_path) {
    if (!cookie_path || !request_path) return 0;
    if (strcmp(cookie_path, "/") == 0) return 1;
    size_t clen = strlen(cookie_path);
    if (strncmp(request_path, cookie_path, clen) == 0) return 1;
    return 0;
}

/* ─── Parse Set-Cookie header ────────────────────────── */

void cookies_add(Browser *b, const char *domain, const char *set_cookie_hdr) {
    if (!set_cookie_hdr || !*set_cookie_hdr) return;

    /* First token is name=value */
    char hdr_copy[MAX_COOKIE_VAL + MAX_COOKIE_NAME + 512];
    strncpy(hdr_copy, set_cookie_hdr, sizeof hdr_copy - 1);
    hdr_copy[sizeof hdr_copy - 1] = '\0';

    char *saveptr;
    char *tok = strtok_r(hdr_copy, ";", &saveptr);
    if (!tok) return;

    char *eq = strchr(tok, '=');
    if (!eq) return;

    *eq = '\0';
    char *cname  = str_trim(tok);
    char *cvalue = str_trim(eq + 1);

    /* Defaults */
    char c_path[MAX_PATH_LEN] = "/";
    char c_domain[MAX_HOST_LEN];
    strncpy(c_domain, domain, MAX_HOST_LEN - 1);
    c_domain[MAX_HOST_LEN-1] = '\0';

    time_t c_expires = 0;
    int    c_secure  = 0;
    int    c_http    = 0;

    /* Parse attributes */
    while ((tok = strtok_r(NULL, ";", &saveptr))) {
        char *attr = str_trim(tok);
        str_lower(attr);

        if (strncmp(attr, "path=", 5) == 0) {
            strncpy(c_path, attr + 5, MAX_PATH_LEN - 1);
        } else if (strncmp(attr, "domain=", 7) == 0) {
            strncpy(c_domain, attr + 7, MAX_HOST_LEN - 1);
        } else if (strncmp(attr, "max-age=", 8) == 0) {
            long maxage = atol(attr + 8);
            c_expires = time(NULL) + maxage;
        } else if (strncmp(attr, "expires=", 8) == 0) {
            /* Minimal date parsing — skip for simplicity; rely on max-age */
            /* strptime / timegm are not universally available in strict C11 */
            (void)attr; /* suppress unused warning in this branch */
        } else if (strcmp(attr, "secure") == 0) {
            c_secure = 1;
        } else if (strcmp(attr, "httponly") == 0) {
            c_http = 1;
        }
    }

    /* Check for expired */
    if (c_expires > 0 && c_expires < time(NULL)) return;

    /* Update existing or add new */
    for (int i = 0; i < b->cookie_count; i++) {
        Cookie *c = &b->cookies[i];
        if (domain_match(c->domain, domain) &&
            strcmp(c->path,   c_path) == 0 &&
            strcmp(c->name,   cname)  == 0) {
            strncpy(c->value, cvalue, MAX_COOKIE_VAL - 1);
            c->value[MAX_COOKIE_VAL-1] = '\0';
            c->expires  = c_expires;
            c->secure   = c_secure;
            c->httponly = c_http;
            return;
        }
    }

    if (b->cookie_count >= MAX_COOKIES) return;

    Cookie *nc = &b->cookies[b->cookie_count];
    memset(nc, 0, sizeof *nc);
    snprintf(nc->domain, MAX_HOST_LEN,    "%s", c_domain);
    snprintf(nc->path,   MAX_PATH_LEN,    "%s", c_path);
    snprintf(nc->name,   MAX_COOKIE_NAME, "%s", cname);
    snprintf(nc->value,  MAX_COOKIE_VAL,  "%s", cvalue);
    nc->expires  = c_expires;
    nc->secure   = c_secure;
    nc->httponly = c_http;
    b->cookie_count++;
}

/* ─── Build Cookie request header ────────────────────── */

char *cookies_build_header(Browser *b, const char *domain,
                            const char *path, int secure) {
    static char buf[4096];
    buf[0]    = '\0';
    size_t pos = 0;
    time_t now = time(NULL);

    for (int i = 0; i < b->cookie_count; i++) {
        Cookie *c = &b->cookies[i];

        if (c->expires > 0 && c->expires < now) continue;
        if (c->secure && !secure) continue;
        if (!domain_match(c->domain, domain)) continue;
        if (!path_match(c->path, path)) continue;

        size_t nlen = strlen(c->name);
        size_t vlen = strlen(c->value);
        if (pos + nlen + vlen + 4 < sizeof buf) {
            if (pos > 0) { buf[pos++] = ';'; buf[pos++] = ' '; }
            memcpy(buf + pos, c->name, nlen);  pos += nlen;
            buf[pos++] = '=';
            memcpy(buf + pos, c->value, vlen); pos += vlen;
            buf[pos]   = '\0';
        }
    }

    return buf;
}

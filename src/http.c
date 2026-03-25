/*
 * wb - Terminal Web Browser
 * Author: Shashank
 *
 * HTTP/HTTPS networking — raw sockets + optional TLS via openssl
 */

#include "browser.h"
#include <sys/time.h>
#include <poll.h>

#ifdef HAVE_OPENSSL
#include <openssl/ssl.h>
#include <openssl/err.h>
#include <openssl/x509.h>
static SSL_CTX *g_ssl_ctx = NULL;
static int      g_ssl_init = 0;
#endif

/* ─── URL helpers ────────────────────────────────────── */

int http_parse_url(const char *url, char *scheme, char *host,
                   int *port, char *path) {
    if (!url || !*url) return -1;

    /* scheme */
    const char *p = url;
    if (strncmp(p, "http://", 7) == 0) {
        strcpy(scheme, "http");
        p += 7;
        *port = DEFAULT_PORT_HTTP;
    } else if (strncmp(p, "https://", 8) == 0) {
        strcpy(scheme, "https");
        p += 8;
        *port = DEFAULT_PORT_HTTPS;
    } else {
        strcpy(scheme, "http");
        *port = DEFAULT_PORT_HTTP;
    }

    /* host (and optional port) */
    const char *slash = strchr(p, '/');
    const char *colon = strchr(p, ':');

    size_t host_len;
    if (colon && (!slash || colon < slash)) {
        host_len = (size_t)(colon - p);
        *port    = atoi(colon + 1);
    } else if (slash) {
        host_len = (size_t)(slash - p);
    } else {
        host_len = strlen(p);
    }

    if (host_len >= MAX_HOST_LEN) host_len = MAX_HOST_LEN - 1;
    memcpy(host, p, host_len);
    host[host_len] = '\0';

    /* path */
    if (slash) {
        strncpy(path, slash, MAX_PATH_LEN - 1);
        path[MAX_PATH_LEN - 1] = '\0';
    } else {
        strcpy(path, "/");
    }

    return 0;
}

char *url_encode(const char *str) {
    if (!str) return NULL;
    size_t len = strlen(str);
    char *out = malloc(len * 3 + 1);
    if (!out) return NULL;

    size_t j = 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)str[i];
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out[j++] = (char)c;
        } else if (c == ' ') {
            out[j++] = '+';
        } else {
            sprintf(out + j, "%%%02X", c);
            j += 3;
        }
    }
    out[j] = '\0';
    return out;
}

char *url_resolve(const char *base, const char *href) {
    if (!href || !*href) return strdup(base ? base : "");
    if (strncmp(href, "http://", 7)  == 0 ||
        strncmp(href, "https://", 8) == 0) {
        return strdup(href);
    }

    char scheme[16], host[MAX_HOST_LEN], path[MAX_PATH_LEN];
    int  port;

    if (!base || http_parse_url(base, scheme, host, &port, path) < 0) {
        return strdup(href);
    }

    char *result = malloc(MAX_URL_LEN);
    if (!result) return NULL;

    if (href[0] == '/') {
        /* Absolute path */
        if ((strcmp(scheme,"http")==0  && port==80) ||
            (strcmp(scheme,"https")==0 && port==443)) {
            snprintf(result, MAX_URL_LEN, "%s://%s%s", scheme, host, href);
        } else {
            snprintf(result, MAX_URL_LEN, "%s://%s:%d%s", scheme, host, port, href);
        }
    } else if (href[0] == '#') {
        /* Fragment — stay on same page */
        snprintf(result, MAX_URL_LEN, "%s", base);
    } else {
        /* Relative path */
        char *last_slash = strrchr(path, '/');
        if (last_slash) *(last_slash + 1) = '\0';
        else            strcpy(path, "/");

        if ((strcmp(scheme,"http")==0  && port==80) ||
            (strcmp(scheme,"https")==0 && port==443)) {
            snprintf(result, MAX_URL_LEN, "%s://%s%s%s", scheme, host, path, href);
        } else {
            snprintf(result, MAX_URL_LEN, "%s://%s:%d%s%s",
                     scheme, host, port, path, href);
        }
    }

    return result;
}

/* ─── TCP helpers ────────────────────────────────────── */

static int tcp_connect(const char *host, int port) {
    struct addrinfo hints, *res, *rp;
    memset(&hints, 0, sizeof hints);
    hints.ai_family   = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    char port_str[16];
    snprintf(port_str, sizeof port_str, "%d", port);

    if (getaddrinfo(host, port_str, &hints, &res) != 0)
        return -1;

    int fd = -1;
    for (rp = res; rp; rp = rp->ai_next) {
        fd = socket(rp->ai_family, rp->ai_socktype, rp->ai_protocol);
        if (fd < 0) continue;

        /* Non-blocking connect with timeout */
        fcntl(fd, F_SETFL, O_NONBLOCK);

        int rc = connect(fd, rp->ai_addr, rp->ai_addrlen);
        if (rc == 0) {
            /* Immediate connect */
            fcntl(fd, F_SETFL, 0);
            break;
        }
        if (errno != EINPROGRESS) {
            close(fd); fd = -1; continue;
        }

        struct pollfd pfd = { .fd = fd, .events = POLLOUT };
        rc = poll(&pfd, 1, CONNECT_TIMEOUT * 1000);
        if (rc <= 0) { close(fd); fd = -1; continue; }

        int err = 0;
        socklen_t elen = sizeof(err);
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen);
        if (err) { close(fd); fd = -1; continue; }

        /* Restore blocking */
        fcntl(fd, F_SETFL, 0);
        break;
    }

    freeaddrinfo(res);
    return fd;
}

static void set_read_timeout(int fd, int seconds) {
    struct timeval tv = { .tv_sec = seconds, .tv_usec = 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
}

/* ─── HTTP response parsing ──────────────────────────── */

static int parse_status_line(const char *line) {
    /* "HTTP/1.x NNN ..." */
    const char *sp = strchr(line, ' ');
    if (!sp) return -1;
    return atoi(sp + 1);
}

static void parse_headers(HttpResponse *resp, char *raw) {
    char *line = strtok(raw, "\r\n");
    /* Skip status line */
    line = strtok(NULL, "\r\n");

    while (line && *line) {
        char *colon = strchr(line, ':');
        if (!colon) { line = strtok(NULL, "\r\n"); continue; }

        *colon = '\0';
        char *name  = str_trim(line);
        char *value = str_trim(colon + 1);
        str_lower(name);

        if (strcmp(name, "content-type") == 0) {
            strncpy(resp->content_type, value, 127);
            resp->content_type[127] = '\0';

            /* Extract charset */
            char *cs = strstr(value, "charset=");
            if (cs) {
                cs += 8;
                size_t clen = strcspn(cs, "; \t\r\n");
                if (clen < 32) {
                    memcpy(resp->charset, cs, clen);
                    resp->charset[clen] = '\0';
                    str_lower(resp->charset);
                }
            }
        } else if (strcmp(name, "location") == 0) {
            strncpy(resp->location, value, MAX_URL_LEN - 1);
            resp->location[MAX_URL_LEN-1] = '\0';
        } else if (strcmp(name, "transfer-encoding") == 0) {
            if (strstr(value, "chunked")) resp->chunked = 1;
        } else if (strcmp(name, "content-encoding") == 0) {
            if (strstr(value, "gzip") || strstr(value, "deflate"))
                resp->compressed = 1;
        } else if (strcmp(name, "set-cookie") == 0) {
            /* stored in raw_headers for later */
        }

        line = strtok(NULL, "\r\n");
    }
}

/* ─── Chunked transfer decoding ──────────────────────── */

static char *decode_chunked(const char *data, size_t len, size_t *out_len) {
    char *out = malloc(len + 1);
    if (!out) return NULL;

    size_t i = 0, j = 0;

    while (i < len) {
        /* Read chunk size (hex) */
        size_t chunk_size = 0;
        int found_nl = 0;
        while (i < len) {
            char c = data[i++];
            if (c == '\r') {
                if (i < len && data[i] == '\n') i++;
                found_nl = 1;
                break;
            }
            if (c == '\n') { found_nl = 1; break; }
            if (isxdigit((unsigned char)c)) {
                chunk_size = chunk_size * 16 +
                    (isdigit((unsigned char)c)
                        ? c - '0'
                        : tolower((unsigned char)c) - 'a' + 10);
            }
        }
        if (!found_nl) break;
        if (chunk_size == 0) break;

        if (j + chunk_size > len) chunk_size = len - i;
        memcpy(out + j, data + i, chunk_size);
        j += chunk_size;
        i += chunk_size;

        /* Skip trailing CRLF */
        if (i < len && data[i] == '\r') i++;
        if (i < len && data[i] == '\n') i++;
    }

    out[j]    = '\0';
    *out_len  = j;
    return out;
}

/* ─── Main HTTP fetch ────────────────────────────────── */

HttpResponse *http_fetch(Browser *b, const char *url, const char *method,
                          const char *post_data, int redirect_depth) {
    if (redirect_depth > MAX_REDIRECT) return NULL;

    char scheme[16], host[MAX_HOST_LEN], path[MAX_PATH_LEN];
    int  port;

    if (http_parse_url(url, scheme, host, &port, path) < 0) return NULL;

    int  is_https = (strcmp(scheme, "https") == 0);
    int  fd       = tcp_connect(host, port);
    if (fd < 0) return NULL;

    set_read_timeout(fd, READ_TIMEOUT);

#ifdef HAVE_OPENSSL
    SSL *ssl = NULL;
    if (is_https) {
        if (!g_ssl_init) {
            SSL_library_init();
            SSL_load_error_strings();
            g_ssl_ctx = SSL_CTX_new(TLS_client_method());
            SSL_CTX_set_default_verify_paths(g_ssl_ctx);
            g_ssl_init = 1;
        }
        ssl = SSL_new(g_ssl_ctx);
        SSL_set_fd(ssl, fd);
        SSL_set_tlsext_host_name(ssl, host);

        if (SSL_connect(ssl) != 1) {
            SSL_free(ssl);
            close(fd);
            return NULL;
        }
    }
#else
    if (is_https) {
        /* Without OpenSSL, we cannot do HTTPS */
        close(fd);
        HttpResponse *r = calloc(1, sizeof(HttpResponse));
        if (!r) return NULL;
        r->status_code = 0;
        r->body        = strdup("[HTTPS requires OpenSSL. "
                                "Recompile with -DHAVE_OPENSSL -lssl -lcrypto]");
        r->body_len    = strlen(r->body);
        return r;
    }
#endif

    /* ── Build request ─────────────────────────────── */
    char req[MAX_HEADER_LEN];
    int  rlen = 0;

    /* Cookie header */
    char *cookie_hdr = cookies_build_header(b, host, path, is_https);

    rlen += snprintf(req + rlen, MAX_HEADER_LEN - rlen,
                     "%s %s HTTP/1.1\r\n"
                     "Host: %s\r\n"
                     "User-Agent: %s\r\n"
                     "Accept: text/html,application/xhtml+xml,*/*;q=0.9\r\n"
                     "Accept-Language: en-US,en;q=0.9\r\n"
                     "Connection: close\r\n",
                     method, path, host, b->user_agent);

    if (cookie_hdr && *cookie_hdr) {
        rlen += snprintf(req + rlen, MAX_HEADER_LEN - rlen,
                         "Cookie: %s\r\n", cookie_hdr);
    }
    free(cookie_hdr);

    if (post_data && *post_data) {
        rlen += snprintf(req + rlen, MAX_HEADER_LEN - rlen,
                         "Content-Type: application/x-www-form-urlencoded\r\n"
                         "Content-Length: %zu\r\n",
                         strlen(post_data));
    }

    rlen += snprintf(req + rlen, MAX_HEADER_LEN - rlen, "\r\n");

    /* Send request */
    ssize_t sent;
#ifdef HAVE_OPENSSL
    if (ssl) {
        sent = SSL_write(ssl, req, rlen);
        if (post_data && sent > 0)
            SSL_write(ssl, post_data, (int)strlen(post_data));
    } else
#endif
    {
        sent = write(fd, req, rlen);
        if (post_data && sent > 0)
            write(fd, post_data, strlen(post_data));
    }

    /* ── Read response ─────────────────────────────── */
    char  *buf = malloc(MAX_BODY_LEN + 8192);
    if (!buf) {
#ifdef HAVE_OPENSSL
        if (ssl) SSL_free(ssl);
#endif
        close(fd);
        return NULL;
    }

    size_t total = 0;
    ssize_t n;

#ifdef HAVE_OPENSSL
    if (ssl) {
        while (total < MAX_BODY_LEN) {
            n = SSL_read(ssl, buf + total, MAX_BODY_LEN - total);
            if (n <= 0) break;
            total += (size_t)n;
        }
        SSL_free(ssl);
    } else
#endif
    {
        while (total < MAX_BODY_LEN) {
            n = read(fd, buf + total, MAX_BODY_LEN - total);
            if (n <= 0) break;
            total += (size_t)n;
        }
    }

    close(fd);
    buf[total] = '\0';

    /* ── Parse response ───────────────────────────── */
    HttpResponse *resp = calloc(1, sizeof(HttpResponse));
    if (!resp) { free(buf); return NULL; }

    /* Find header / body split */
    char *body_start = strstr(buf, "\r\n\r\n");
    size_t body_offset;
    if (body_start) {
        body_offset = (size_t)(body_start - buf) + 4;
    } else {
        body_start  = strstr(buf, "\n\n");
        body_offset = body_start ? (size_t)(body_start - buf) + 2 : total;
    }

    /* Copy raw headers */
    resp->raw_headers = str_dup_n(buf, body_offset);

    /* Parse status */
    resp->status_code = parse_status_line(buf);

    /* Parse headers (non-destructive copy) */
    char *hcopy = str_dup_n(buf, body_offset);
    parse_headers(resp, hcopy);
    free(hcopy);

    /* Extract Set-Cookie headers and store */
    if (resp->raw_headers) {
        char *p2 = resp->raw_headers;
        char *found;
        while (p2 && *p2) {
            /* Case-insensitive search for set-cookie: */
            found = strstr(p2, "set-cookie:");
            if (!found) found = strstr(p2, "Set-Cookie:");
            if (!found) break;
            p2 = found;
            char *eol = strpbrk(p2, "\r\n");
            if (!eol) break;
            size_t vlen = (size_t)(eol - p2);
            if (vlen > 11) {
                char *sc = str_dup_n(p2 + 11, vlen - 11);
                if (sc) {
                    cookies_add(b, host, str_trim(sc));
                    free(sc);
                }
            }
            p2 = eol + 1;
        }
    }

    /* Body */
    size_t body_len = total - body_offset;

    if (resp->chunked && body_len > 0) {
        size_t decoded_len = 0;
        char  *decoded     = decode_chunked(buf + body_offset, body_len, &decoded_len);
        free(buf);
        resp->body     = decoded;
        resp->body_len = decoded_len;
    } else {
        resp->body     = str_dup_n(buf + body_offset, body_len);
        resp->body_len = body_len;
        free(buf);
    }

    /* ── Redirects ─────────────────────────────────── */
    if ((resp->status_code == 301 || resp->status_code == 302 ||
         resp->status_code == 303 || resp->status_code == 307 ||
         resp->status_code == 308) && resp->location[0]) {

        char *resolved = url_resolve(url, resp->location);
        http_response_free(resp);
        HttpResponse *r2 = http_fetch(b, resolved, "GET", NULL, redirect_depth + 1);
        free(resolved);
        return r2;
    }

    return resp;
}

void http_response_free(HttpResponse *r) {
    if (!r) return;
    free(r->body);
    free(r->raw_headers);
    free(r);
}

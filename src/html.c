/*
 * wb - Terminal Web Browser
 * Author: Shashank
 *
 * HTML parser & renderer — converts HTML to page lines
 */

#include "browser.h"

/* ─── Page line management ───────────────────────────── */

void page_clear(Browser *b) {
    PageLine *p = b->page_head;
    while (p) {
        PageLine *next = p->next;
        free(p->text);
        free(p->href);
        free(p);
        p = next;
    }
    b->page_head       = NULL;
    b->page_tail       = NULL;
    b->page_line_count = 0;
    b->link_count      = 0;
    b->input_count     = 0;
    b->form_count      = 0;
    b->current_title[0] = '\0';
}

void page_add_line(Browser *b, const char *text, ElemType type,
                   const char *href, int link_idx, int indent,
                   int bold, int italic, int code_style, int dim) {
    PageLine *line = calloc(1, sizeof(PageLine));
    if (!line) return;

    line->text       = text ? strdup(text) : strdup("");
    line->type       = type;
    line->href       = href ? strdup(href) : NULL;
    line->link_idx   = link_idx;
    line->indent     = indent;
    line->bold       = bold;
    line->italic     = italic;
    line->code_style = code_style;
    line->dim        = dim;
    line->next       = NULL;

    if (!b->page_head) {
        b->page_head = line;
        b->page_tail = line;
    } else {
        b->page_tail->next = line;
        b->page_tail       = line;
    }
    b->page_line_count++;
}

/* ─── HTML entity decoding ───────────────────────────── */

char *html_decode_entities(const char *s) {
    if (!s) return strdup("");
    size_t len = strlen(s);
    char *out = malloc(len + 1);
    if (!out) return strdup(s);

    size_t i = 0, j = 0;
    while (i < len) {
        if (s[i] == '&') {
            const char *semi = strchr(s + i, ';');
            if (semi && (size_t)(semi - s - i) < 32) {
                char entity[33];
                size_t elen = (size_t)(semi - s - i - 1);
                memcpy(entity, s + i + 1, elen);
                entity[elen] = '\0';

                unsigned char ch = 0;
                if      (strcmp(entity, "amp")   == 0) ch = '&';
                else if (strcmp(entity, "lt")    == 0) ch = '<';
                else if (strcmp(entity, "gt")    == 0) ch = '>';
                else if (strcmp(entity, "quot")  == 0) ch = '"';
                else if (strcmp(entity, "apos")  == 0) ch = '\'';
                else if (strcmp(entity, "nbsp")  == 0) ch = ' ';
                else if (strcmp(entity, "copy")  == 0) ch = 'c'; /* (c) */
                else if (strcmp(entity, "reg")   == 0) ch = 'r'; /* (r) */
                else if (strcmp(entity, "mdash") == 0) { out[j++]='_'; out[j++]='_'; i=(size_t)(semi-s+1); continue; }
                else if (strcmp(entity, "ndash") == 0) { out[j++]='-'; i=(size_t)(semi-s+1); continue; }
                else if (strcmp(entity, "laquo") == 0) { out[j++]='<'; out[j++]='<'; i=(size_t)(semi-s+1); continue; }
                else if (strcmp(entity, "raquo") == 0) { out[j++]='>'; out[j++]='>'; i=(size_t)(semi-s+1); continue; }
                else if (entity[0] == '#') {
                    long code = 0;
                    if (entity[1] == 'x' || entity[1] == 'X')
                        code = strtol(entity + 2, NULL, 16);
                    else
                        code = strtol(entity + 1, NULL, 10);
                    /* Basic ASCII printable range */
                    if (code >= 32 && code < 127) ch = (unsigned char)code;
                    else ch = '?';
                }

                if (ch) {
                    out[j++] = (char)ch;
                    i = (size_t)(semi - s + 1);
                    continue;
                }
            }
        }
        out[j++] = s[i++];
    }
    out[j] = '\0';
    return out;
}

/* ─── Tag extraction helpers ─────────────────────────── */

typedef struct {
    char  name[64];
    char  attrs[MAX_LINE_LEN];
} Tag;

static Tag parse_tag(const char *raw) {
    Tag t;
    memset(&t, 0, sizeof t);

    const char *p = raw;
    while (*p && isspace((unsigned char)*p)) p++;
    if (*p == '/') p++;

    size_t i = 0;
    while (*p && !isspace((unsigned char)*p) && i < 63)
        t.name[i++] = (char)tolower((unsigned char)*p++);
    t.name[i] = '\0';

    while (*p && isspace((unsigned char)*p)) p++;
    strncpy(t.attrs, p, MAX_LINE_LEN - 1);
    t.attrs[MAX_LINE_LEN-1] = '\0';
    str_lower(t.attrs);

    return t;
}

static char *get_attr(const char *attrs, const char *name) {
    /* Find name= (case-insensitive attrs already lowercased) */
    size_t nlen = strlen(name);
    const char *p = attrs;
    while (*p) {
        if (strncmp(p, name, nlen) == 0 && p[nlen] == '=') {
            p += nlen + 1;
            char delim = ' ';
            if (*p == '"' || *p == '\'') delim = *p++;
            const char *end = (delim == ' ')
                              ? strpbrk(p, " \t\r\n>") : strchr(p, delim);
            if (!end) end = p + strlen(p);
            size_t vlen = (size_t)(end - p);
            char *val   = malloc(vlen + 1);
            if (!val) return NULL;
            memcpy(val, p, vlen);
            val[vlen] = '\0';
            return val;
        }
        p++;
    }
    return NULL;
}

/* ─── Text accumulation helpers ──────────────────────── */

typedef struct {
    char  buf[MAX_LINE_LEN * 4];
    int   pos;
    int   bold;
    int   italic;
    int   code;
    int   dim;
    int   indent;
    int   in_pre;
    int   in_head;
    int   skip;         /* inside <script>, <style>, <noscript> etc. */
} RenderState;

static void flush_text(Browser *b, RenderState *rs, ElemType type,
                        const char *href, int link_idx) {
    if (rs->pos <= 0) return;
    rs->buf[rs->pos] = '\0';

    char *decoded = html_decode_entities(rs->buf);
    char *trimmed = str_trim(decoded);

    if (*trimmed || type == ELEM_PARAGRAPH_BREAK || type == ELEM_RULE) {
        /* Word-wrap */
        int max_width = b->term_cols - rs->indent * 2 - 4;
        if (max_width < 20) max_width = 20;

        if (type == ELEM_LINK || !rs->in_pre) {
            /* Simple wrap */
            while ((int)strlen(trimmed) > max_width) {
                /* Find last space within max_width */
                int cut = max_width;
                while (cut > 0 && trimmed[cut] != ' ') cut--;
                if (cut == 0) cut = max_width;

                char saved = trimmed[cut];
                trimmed[cut] = '\0';
                page_add_line(b, trimmed, type, href, link_idx,
                              rs->indent, rs->bold, rs->italic,
                              rs->code, rs->dim);
                trimmed[cut] = saved;
                trimmed = trimmed + cut;
                while (*trimmed == ' ') trimmed++;
                /* Only first line gets link decoration */
                if (type == ELEM_LINK) link_idx = -2;
            }
        }

        if (*trimmed || type == ELEM_RULE || type == ELEM_PARAGRAPH_BREAK) {
            page_add_line(b, trimmed, type, href, link_idx,
                          rs->indent, rs->bold, rs->italic,
                          rs->code, rs->dim);
        }
    }

    free(decoded);
    rs->pos = 0;
    rs->buf[0] = '\0';
}

static void push_text(RenderState *rs, const char *s, size_t len) {
    if (rs->skip || rs->in_head) return;
    size_t avail = sizeof(rs->buf) - (size_t)rs->pos - 1;
    if (len > avail) len = avail;
    memcpy(rs->buf + rs->pos, s, len);
    rs->pos += (int)len;
}

/* ─── Main HTML renderer ─────────────────────────────── */

void html_render(Browser *b, const char *html, const char *base_url) {
    if (!html) return;

    RenderState rs;
    memset(&rs, 0, sizeof rs);

    /* Form tracking */
    int current_form = -1;

    /* List type tracking */
    int list_ordered[16];
    int list_depth = 0;
    int list_counters[16];
    memset(list_ordered,  0, sizeof list_ordered);
    memset(list_counters, 0, sizeof list_counters);

    /* Link tracking for current link */
    char   link_href[MAX_URL_LEN] = "";
    int    in_link = 0;
    int    link_idx_cur = -1;

    const char *p = html;

    while (*p) {
        if (*p == '<') {
            /* Start of tag */
            const char *tag_start = p + 1;
            const char *tag_end   = strchr(tag_start, '>');
            if (!tag_end) { p++; continue; }

            /* Flush accumulated text before this tag */
            if (!rs.skip) {
                if (in_link && rs.pos > 0) {
                    flush_text(b, &rs, ELEM_LINK, link_href, link_idx_cur);
                } else if (rs.pos > 0) {
                    flush_text(b, &rs, ELEM_TEXT, NULL, -1);
                }
            }

            size_t raw_len = (size_t)(tag_end - tag_start);
            char  *raw_tag = str_dup_n(tag_start, raw_len);
            Tag    tag     = parse_tag(raw_tag);
            int    closing = (tag_start[0] == '/');
            (void)(tag_end > tag_start && tag_end[-1] == '/'); /* self-close flag unused */
            free(raw_tag);

            p = tag_end + 1;

            /* ── Handle specific tags ────────────── */

            /* Skip zones */
            if (!closing && (strcmp(tag.name, "script") == 0 ||
                              strcmp(tag.name, "style")  == 0 ||
                              strcmp(tag.name, "noscript")== 0 ||
                              strcmp(tag.name, "svg")    == 0 ||
                              strcmp(tag.name, "iframe") == 0)) {
                rs.skip++;
            } else if (closing && (strcmp(tag.name, "script") == 0 ||
                                    strcmp(tag.name, "style")  == 0 ||
                                    strcmp(tag.name, "noscript")== 0 ||
                                    strcmp(tag.name, "svg")    == 0 ||
                                    strcmp(tag.name, "iframe") == 0)) {
                if (rs.skip > 0) rs.skip--;
            }

            if (rs.skip) continue;

            /* Head */
            if (!closing && strcmp(tag.name, "head") == 0) { rs.in_head = 1; continue; }
            if (closing  && strcmp(tag.name, "head") == 0) { rs.in_head = 0; continue; }

            /* Title */
            if (!closing && strcmp(tag.name, "title") == 0) {
                /* Grab everything until </title> */
                const char *tend = strstr(p, "</title>");
                if (!tend) tend = strstr(p, "</TITLE>");
                if (tend) {
                    size_t tlen = (size_t)(tend - p);
                    if (tlen >= MAX_TITLE_LEN) tlen = MAX_TITLE_LEN - 1;
                    char *raw_title = str_dup_n(p, tlen);
                    char *title     = html_decode_entities(raw_title);
                    strncpy(b->current_title, str_trim(title), MAX_TITLE_LEN - 1);
                    b->current_title[MAX_TITLE_LEN-1] = '\0';
                    free(raw_title);
                    free(title);
                    p = tend + 8;
                }
                continue;
            }

            /* Meta */
            if (!closing && strcmp(tag.name, "meta") == 0) {
                /* Detect redirect */
                char *http_equiv = get_attr(tag.attrs, "http-equiv");
                if (http_equiv && strcmp(http_equiv, "refresh") == 0) {
                    char *content = get_attr(tag.attrs, "content");
                    if (content) {
                        char *url_part = strstr(content, "url=");
                        if (!url_part) url_part = strstr(content, "URL=");
                        if (url_part) {
                            url_part += 4;
                            char *resolved = url_resolve(base_url, url_part);
                            if (resolved) {
                                strncpy(b->current_url, resolved, MAX_URL_LEN-1);
                                free(resolved);
                            }
                        }
                        free(content);
                    }
                }
                free(http_equiv);
                continue;
            }

            /* ── Block-level ─────────────────────── */

            if (strcmp(tag.name, "h1") == 0 || strcmp(tag.name, "h2") == 0 ||
                strcmp(tag.name, "h3") == 0 || strcmp(tag.name, "h4") == 0 ||
                strcmp(tag.name, "h5") == 0 || strcmp(tag.name, "h6") == 0) {
                if (!closing) {
                    page_add_line(b, "", ELEM_PARAGRAPH_BREAK, NULL, -1, 0, 0, 0, 0, 0);
                    rs.bold   = 1;
                    rs.indent = 0;
                } else {
                    flush_text(b, &rs, ELEM_HEADING, NULL, -1);
                    rs.bold   = 0;
                    page_add_line(b, "", ELEM_PARAGRAPH_BREAK, NULL, -1, 0, 0, 0, 0, 0);
                }
                continue;
            }

            if (strcmp(tag.name, "p") == 0 || strcmp(tag.name, "div") == 0 ||
                strcmp(tag.name, "article") == 0 || strcmp(tag.name, "section") == 0 ||
                strcmp(tag.name, "main") == 0  || strcmp(tag.name, "aside") == 0 ||
                strcmp(tag.name, "header") == 0|| strcmp(tag.name, "footer") == 0 ||
                strcmp(tag.name, "nav") == 0) {
                flush_text(b, &rs, ELEM_TEXT, NULL, -1);
                if (!closing)
                    page_add_line(b, "", ELEM_PARAGRAPH_BREAK, NULL, -1, 0,0,0,0,0);
                continue;
            }

            if (strcmp(tag.name, "br") == 0) {
                push_text(&rs, "\n", 1);
                flush_text(b, &rs, ELEM_TEXT, NULL, -1);
                continue;
            }

            if (strcmp(tag.name, "hr") == 0) {
                flush_text(b, &rs, ELEM_TEXT, NULL, -1);
                page_add_line(b, "", ELEM_RULE, NULL, -1, 0,0,0,0,0);
                continue;
            }

            /* Pre / code */
            if (strcmp(tag.name, "pre") == 0) {
                flush_text(b, &rs, ELEM_TEXT, NULL, -1);
                rs.in_pre = !closing;
                rs.code   = !closing;
                continue;
            }
            if (strcmp(tag.name, "code") == 0 || strcmp(tag.name, "kbd") == 0 ||
                strcmp(tag.name, "samp") == 0 || strcmp(tag.name, "tt") == 0) {
                rs.code = !closing;
                continue;
            }

            /* Inline formatting */
            if (strcmp(tag.name, "b")     == 0 || strcmp(tag.name, "strong") == 0)
                { rs.bold   = !closing; continue; }
            if (strcmp(tag.name, "i")     == 0 || strcmp(tag.name, "em")     == 0 ||
                strcmp(tag.name, "cite")  == 0 || strcmp(tag.name, "dfn")    == 0)
                { rs.italic = !closing; continue; }
            if (strcmp(tag.name, "small") == 0 || strcmp(tag.name, "sup")    == 0 ||
                strcmp(tag.name, "sub")   == 0)
                { rs.dim    = !closing; continue; }
            if (strcmp(tag.name, "span")  == 0) { continue; }

            /* Blockquote */
            if (strcmp(tag.name, "blockquote") == 0) {
                flush_text(b, &rs, ELEM_TEXT, NULL, -1);
                if (!closing) rs.indent++;
                else if (rs.indent > 0) rs.indent--;
                continue;
            }

            /* Lists */
            if (strcmp(tag.name, "ul") == 0 || strcmp(tag.name, "ol") == 0) {
                flush_text(b, &rs, ELEM_TEXT, NULL, -1);
                if (!closing) {
                    if (list_depth < 15) {
                        list_ordered[list_depth]  = (strcmp(tag.name,"ol")==0);
                        list_counters[list_depth] = 0;
                        list_depth++;
                    }
                    rs.indent++;
                } else {
                    if (list_depth > 0) list_depth--;
                    if (rs.indent > 0) rs.indent--;
                }
                continue;
            }

            if (strcmp(tag.name, "li") == 0 && !closing) {
                flush_text(b, &rs, ELEM_TEXT, NULL, -1);
                page_add_line(b, "", ELEM_PARAGRAPH_BREAK, NULL, -1, 0,0,0,0,0);
                /* Bullet prefix injected in push_text via LIST_ITEM type */
                char prefix[16];
                if (list_depth > 0 && list_ordered[list_depth-1]) {
                    list_counters[list_depth-1]++;
                    snprintf(prefix, sizeof prefix, "%d. ",
                             list_counters[list_depth-1]);
                } else {
                    strcpy(prefix, "* ");
                }
                push_text(&rs, prefix, strlen(prefix));
                continue;
            }

            /* Tables — minimal */
            if (strcmp(tag.name, "td") == 0 || strcmp(tag.name, "th") == 0) {
                if (!closing) {
                    flush_text(b, &rs, ELEM_TEXT, NULL, -1);
                    push_text(&rs, "| ", 2);
                } else {
                    push_text(&rs, " ", 1);
                }
                continue;
            }
            if (strcmp(tag.name, "tr") == 0 && closing) {
                flush_text(b, &rs, ELEM_TEXT, NULL, -1);
                continue;
            }

            /* Anchors */
            if (strcmp(tag.name, "a") == 0) {
                if (!closing) {
                    char *href_raw = get_attr(tag.attrs, "href");
                    if (href_raw && *href_raw && href_raw[0] != '#' &&
                        strncmp(href_raw, "javascript:", 11) != 0 &&
                        strncmp(href_raw, "mailto:", 7) != 0) {
                        char *resolved = url_resolve(base_url, href_raw);
                        if (resolved) {
                            int idx = b->link_count;
                            if (idx < MAX_LINKS) {
                                strncpy(b->links[idx].url, resolved, MAX_URL_LEN-1);
                                b->links[idx].url[MAX_URL_LEN-1] = '\0';
                                b->link_count++;
                                strncpy(link_href, resolved, MAX_URL_LEN-1);
                                link_href[MAX_URL_LEN-1] = '\0';
                                link_idx_cur = idx;
                                in_link = 1;
                            }
                            free(resolved);
                        }
                    } else if (href_raw && strncmp(href_raw, "mailto:", 7) == 0) {
                        int idx = b->link_count;
                        if (idx < MAX_LINKS) {
                            strncpy(b->links[idx].url, href_raw, MAX_URL_LEN-1);
                            b->links[idx].url[MAX_URL_LEN-1] = '\0';
                            b->link_count++;
                            strncpy(link_href, href_raw, MAX_URL_LEN-1);
                            link_href[MAX_URL_LEN-1] = '\0';
                            link_idx_cur = idx;
                            in_link = 1;
                        }
                    }
                    free(href_raw);
                } else {
                    /* Close anchor */
                    if (in_link) {
                        flush_text(b, &rs, ELEM_LINK, link_href, link_idx_cur);
                        /* Update link text */
                        if (link_idx_cur >= 0 && link_idx_cur < b->link_count) {
                            /* text already stored in page lines */
                        }
                        in_link       = 0;
                        link_href[0]  = '\0';
                        link_idx_cur  = -1;
                    }
                }
                continue;
            }

            /* Images — render alt text */
            if (strcmp(tag.name, "img") == 0) {
                char *alt = get_attr(tag.attrs, "alt");
                char *src = get_attr(tag.attrs, "src");
                if (alt && *alt) {
                    char img_text[256];
                    snprintf(img_text, sizeof img_text, "[img: %s]", alt);
                    page_add_line(b, img_text, ELEM_IMAGE, NULL, -1,
                                  rs.indent, 0, 0, 0, 1);
                } else if (src) {
                    page_add_line(b, "[image]", ELEM_IMAGE, NULL, -1,
                                  rs.indent, 0, 0, 0, 1);
                }
                free(alt);
                free(src);
                continue;
            }

            /* Forms */
            if (strcmp(tag.name, "form") == 0 && !closing) {
                if (b->form_count < MAX_INPUTS) {
                    Form *f = &b->forms[b->form_count];
                    char *action = get_attr(tag.attrs, "action");
                    char *method = get_attr(tag.attrs, "method");
                    if (action) {
                        char *resolved = url_resolve(base_url, action);
                        strncpy(f->action, resolved ? resolved : action,
                                MAX_URL_LEN - 1);
                        free(resolved);
                        free(action);
                    } else {
                        strncpy(f->action, base_url, MAX_URL_LEN - 1);
                    }
                    f->action[MAX_URL_LEN-1] = '\0';
                    if (method) {
                        strncpy(f->method, method, 15);
                        str_lower(f->method);
                        free(method);
                    } else {
                        strcpy(f->method, "get");
                    }
                    f->input_start = b->input_count;
                    f->input_count = 0;
                    current_form   = b->form_count;
                    b->form_count++;
                }
                continue;
            }
            if (strcmp(tag.name, "form") == 0 && closing) {
                if (current_form >= 0)
                    b->forms[current_form].input_count =
                        b->input_count - b->forms[current_form].input_start;
                current_form = -1;
                continue;
            }

            /* Input fields */
            if (strcmp(tag.name, "input") == 0 ||
                strcmp(tag.name, "textarea") == 0 ||
                strcmp(tag.name, "select") == 0) {
                if (!closing && b->input_count < MAX_INPUTS) {
                    InputField *inp = &b->inputs[b->input_count];
                    char *iname = get_attr(tag.attrs, "name");
                    char *itype = get_attr(tag.attrs, "type");
                    char *ival  = get_attr(tag.attrs, "value");
                    char *iph   = get_attr(tag.attrs, "placeholder");

                    if (iname) { strncpy(inp->name, iname, 127); free(iname); }
                    if (itype) { strncpy(inp->type, itype, 31);  free(itype); }
                    else        strcpy(inp->type, "text");
                    if (ival)  { strncpy(inp->value, ival, 511); free(ival);  }
                    if (iph)   { strncpy(inp->placeholder, iph, 127); free(iph); }
                    inp->form_idx = current_form;
                    inp->line_no  = b->page_line_count;

                    inp->name[127]        = '\0';
                    inp->type[31]         = '\0';
                    inp->value[511]       = '\0';
                    inp->placeholder[127] = '\0';

                    if (strcmp(inp->type, "hidden") != 0) {
                        /* Show interactive fields */
                        char field_text[256];
                        if (strcmp(inp->type, "submit") == 0 ||
                            strcmp(inp->type, "button") == 0) {
                            snprintf(field_text, sizeof field_text,
                                     "[ %s ]",
                                     inp->value[0] ? inp->value : "Submit");
                            page_add_line(b, field_text, ELEM_BUTTON, NULL,
                                          -1, rs.indent, 1, 0, 0, 0);
                        } else if (strcmp(inp->type, "password") == 0) {
                            snprintf(field_text, sizeof field_text,
                                     "[Password: %-20s]",
                                     inp->placeholder[0] ? inp->placeholder : "");
                            page_add_line(b, field_text, ELEM_INPUT, NULL,
                                          b->input_count, rs.indent, 0, 0, 1, 0);
                        } else {
                            snprintf(field_text, sizeof field_text,
                                     "[%-30s]",
                                     inp->value[0] ? inp->value :
                                     (inp->placeholder[0] ? inp->placeholder :
                                      inp->name));
                            page_add_line(b, field_text, ELEM_INPUT, NULL,
                                          b->input_count, rs.indent, 0, 0, 1, 0);
                        }
                    }
                    b->input_count++;
                }
                continue;
            }

        } else {
            /* Text node */
            const char *start = p;
            while (*p && *p != '<') p++;
            size_t len = (size_t)(p - start);

            if (len > 0 && !rs.skip && !rs.in_head) {
                if (rs.in_pre) {
                    /* Preserve whitespace */
                    push_text(&rs, start, len);
                } else {
                    /* Collapse whitespace */
                    for (size_t i = 0; i < len; i++) {
                        unsigned char c = (unsigned char)start[i];
                        if (isspace(c)) {
                            if (rs.pos > 0 && rs.buf[rs.pos-1] != ' ')
                                push_text(&rs, " ", 1);
                        } else {
                            push_text(&rs, (char*)start+i, 1);
                        }
                    }
                }
            }
        }
    }

    /* Flush any remaining text */
    if (rs.pos > 0) {
        if (in_link)
            flush_text(b, &rs, ELEM_LINK, link_href, link_idx_cur);
        else
            flush_text(b, &rs, ELEM_TEXT, NULL, -1);
    }
}

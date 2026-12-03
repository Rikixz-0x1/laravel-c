#include "lc/http.h"

#include <ctype.h>

void lc_request_init(lc_request *req, lc_arena *arena)
{
    memset(req, 0, sizeof(*req));
    req->arena = arena;
    req->method = (char *)"GET";
    req->path = (char *)"/";
    req->query = (char *)"";
    req->body = (char *)"";
}

const char *lc_request_header(lc_request *req, const char *name)
{
    for (size_t i = 0; i < req->header_count; i++) {
        if (lc_header_eq(req->headers[i].name, name))
            return req->headers[i].value;
    }
    return NULL;
}

const char *lc_request_param(lc_request *req, const char *name)
{
    for (size_t i = 0; i < req->param_count; i++) {
        if (strcmp(req->params[i].key, name) == 0)
            return req->params[i].value;
    }
    return NULL;
}

static void request_parse_query(lc_request *req)
{
    if (req->query_count || !req->query || !*req->query) return;

    char *copy = lc_arena_strdup(req->arena, req->query);
    size_t cap = 8;
    req->query_params = lc_arena_alloc(req->arena, cap * sizeof(lc_pair));

    char *cursor = copy;
    while (cursor && *cursor) {
        char *amp = strchr(cursor, '&');
        if (amp) *amp = '\0';

        char *eq = strchr(cursor, '=');
        char *key = cursor;
        char *val = (char *)"";
        if (eq) {
            *eq = '\0';
            val = eq + 1;
        }
        if (*key) {
            lc_url_decode(key);
            lc_url_decode(val);
            if (req->query_count == cap) {
                size_t ncap = cap * 2;
                lc_pair *next = lc_arena_alloc(req->arena, ncap * sizeof(lc_pair));
                memcpy(next, req->query_params, req->query_count * sizeof(lc_pair));
                req->query_params = next;
                cap = ncap;
            }
            req->query_params[req->query_count].key = key;
            req->query_params[req->query_count].value = val;
            req->query_count++;
        }

        cursor = amp ? amp + 1 : NULL;
    }
}

const char *lc_request_query(lc_request *req, const char *name)
{
    request_parse_query(req);
    for (size_t i = 0; i < req->query_count; i++) {
        if (strcmp(req->query_params[i].key, name) == 0)
            return req->query_params[i].value;
    }
    return NULL;
}

lc_json_value *lc_request_json(lc_request *req)
{
    if (!req->json_parsed) {
        req->json_parsed = true;
        if (req->body && req->body_len)
            req->json = lc_json_parse(req->arena, req->body, req->body_len);
    }
    return req->json;
}

const char *lc_request_input(lc_request *req, const char *name,
                             const char *fallback)
{
    lc_json_value *body = lc_request_json(req);
    const char *v = lc_json_get_string(body, name, NULL);
    if (v) return v;
    return lc_request_query(req, name) ? lc_request_query(req, name) : fallback;
}

const char *lc_request_method(lc_request *req)
{
    return req->method;
}

bool lc_request_is_method(lc_request *req, const char *method)
{
    return lc_header_eq(req->method, method);
}

bool lc_request_wants_json(lc_request *req)
{
    const char *accept = lc_request_header(req, "Accept");
    if (accept && strstr(accept, "application/json")) return true;
    const char *xhr = lc_request_header(req, "X-Requested-With");
    return xhr && strstr(xhr, "XMLHttpRequest") != NULL;
}

/* ---- response -------------------------------------------------------- */

void lc_response_init(lc_response *res, lc_arena *arena, int status)
{
    memset(res, 0, sizeof(*res));
    res->arena = arena;
    res->status = status;
    lc_sb_init(&res->body, arena);
}

void lc_response_status(lc_response *res, int status)
{
    res->status = status;
}

void lc_response_header(lc_response *res, const char *name, const char *value)
{
    size_t n = res->header_count + 1;
    lc_header *next = lc_arena_alloc(res->arena, n * sizeof(lc_header));
    if (res->header_count)
        memcpy(next, res->headers, res->header_count * sizeof(lc_header));
    next[res->header_count].name = lc_arena_strdup(res->arena, name);
    next[res->header_count].value = lc_arena_strdup(res->arena, value);
    res->headers = next;
    res->header_count = n;
}

void lc_response_set_header(lc_response *res, const char *name,
                            const char *value)
{
    for (size_t i = 0; i < res->header_count; i++) {
        if (lc_header_eq(res->headers[i].name, name)) {
            res->headers[i].value = lc_arena_strdup(res->arena, value);
            return;
        }
    }
    lc_response_header(res, name, value);
}

static void response_ensure_content_type(lc_response *res, const char *type)
{
    for (size_t i = 0; i < res->header_count; i++) {
        if (lc_header_eq(res->headers[i].name, "Content-Type")) return;
    }
    lc_response_header(res, "Content-Type", type);
}

void lc_response_text(lc_response *res, int status, const char *text)
{
    res->status = status;
    response_ensure_content_type(res, "text/plain; charset=utf-8");
    lc_sb_clear(&res->body);
    lc_sb_puts(&res->body, text ? text : "");
}

void lc_response_html(lc_response *res, int status, const char *html)
{
    res->status = status;
    response_ensure_content_type(res, "text/html; charset=utf-8");
    lc_sb_clear(&res->body);
    lc_sb_puts(&res->body, html ? html : "");
}

void lc_response_json(lc_response *res, int status, const char *json)
{
    res->status = status;
    response_ensure_content_type(res, "application/json");
    lc_sb_clear(&res->body);
    lc_sb_puts(&res->body, json ? json : "{}");
}

void lc_response_json_writer(lc_response *res, int status, lc_json *j)
{
    lc_response_json(res, status, lc_json_done(j));
}

void lc_response_error(lc_response *res, int status, const char *message)
{
    lc_sb sb;
    lc_sb_init(&sb, res->arena);
    lc_json j;
    lc_json_init(&j, &sb);
    lc_json_obj(&j);
    lc_json_key(&j, "message");
    lc_json_str(&j, message ? message : lc_status_text(status));
    lc_json_key(&j, "status");
    lc_json_int(&j, status);
    lc_json_end(&j);
    lc_response_json(res, status, lc_sb_cstr(&sb));
}

void lc_response_redirect(lc_response *res, int status, const char *location)
{
    res->status = status;
    lc_response_header(res, "Location", location);
    lc_sb_clear(&res->body);
}

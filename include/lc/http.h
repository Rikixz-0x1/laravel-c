/* Request / response primitives. */
#ifndef LC_HTTP_H
#define LC_HTTP_H

#include "lc/lc.h"
#include "lc/mem.h"
#include "lc/str.h"
#include "lc/json.h"

typedef struct {
    char *name;
    char *value;
} lc_header;

typedef struct {
    char *key;
    char *value;
} lc_pair;

typedef struct lc_request {
    lc_arena *arena;
    struct lc_app *app;
    char     *method;
    char     *path;
    char     *query;
    char     *body;
    size_t    body_len;
    lc_header *headers;
    size_t     header_count;
    lc_pair   *params;    /* route params */
    size_t     param_count;
    lc_pair   *query_params;
    size_t     query_count;
    char     *remote_addr;
    lc_json_value *json;
    bool       json_parsed;
} lc_request;

typedef struct lc_response {
    lc_arena  *arena;
    int        status;
    lc_header *headers;
    size_t     header_count;
    lc_sb      body;
    bool       sent;
} lc_response;

/* middleware returns 0 to continue, anything else to halt. */
typedef int (*lc_middleware_fn)(lc_request *req, lc_response *res);
typedef void (*lc_handler_fn)(lc_request *req, lc_response *res);

void lc_request_init(lc_request *req, lc_arena *arena);
const char *lc_request_header(lc_request *req, const char *name);
const char *lc_request_param(lc_request *req, const char *name);
const char *lc_request_query(lc_request *req, const char *name);
lc_json_value *lc_request_json(lc_request *req);
const char *lc_request_input(lc_request *req, const char *name,
                             const char *fallback);
const char *lc_request_method(lc_request *req);
bool lc_request_is_method(lc_request *req, const char *method);
bool lc_request_wants_json(lc_request *req);

void lc_response_init(lc_response *res, lc_arena *arena, int status);
void lc_response_status(lc_response *res, int status);
void lc_response_header(lc_response *res, const char *name, const char *value);
void lc_response_set_header(lc_response *res, const char *name,
                            const char *value);
void lc_response_text(lc_response *res, int status, const char *text);
void lc_response_html(lc_response *res, int status, const char *html);
void lc_response_json(lc_response *res, int status, const char *json);
void lc_response_json_writer(lc_response *res, int status, lc_json *j);
void lc_response_error(lc_response *res, int status, const char *message);
void lc_response_redirect(lc_response *res, int status, const char *location);

#endif

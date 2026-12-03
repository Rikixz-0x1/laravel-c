/* HTTP router with Laravel-style URI placeholders ("/users/{id}"). */
#ifndef LC_ROUTER_H
#define LC_ROUTER_H

#include "lc/http.h"

#define LC_METHOD_GET     0x01
#define LC_METHOD_POST    0x02
#define LC_METHOD_PUT     0x04
#define LC_METHOD_PATCH   0x08
#define LC_METHOD_DELETE  0x10
#define LC_METHOD_OPTIONS 0x20
#define LC_METHOD_HEAD    0x40
#define LC_METHOD_ANY     0x7f

typedef struct lc_route {
    char             *method_label;
    unsigned          methods;
    char             *path;
    lc_handler_fn     handler;
    lc_middleware_fn *middleware;
    size_t            middleware_count;
    char             *name;
    int               order;
    lc_arena         *arena;
} lc_route;

typedef struct {
    lc_route *routes;
    size_t    count;
    size_t    cap;
    lc_arena *arena;
    char     *prefix;
} lc_router;

lc_router *lc_router_new(lc_arena *arena);
void       lc_router_destroy(lc_router *r);

void lc_router_set_prefix(lc_router *r, const char *prefix);
lc_route *lc_router_add(lc_router *r, unsigned methods, const char *path,
                        lc_handler_fn handler);

lc_route *lc_router_get(lc_router *r, const char *path, lc_handler_fn handler);
lc_route *lc_router_post(lc_router *r, const char *path, lc_handler_fn handler);
lc_route *lc_router_put(lc_router *r, const char *path, lc_handler_fn handler);
lc_route *lc_router_patch(lc_router *r, const char *path, lc_handler_fn handler);
lc_route *lc_router_delete(lc_router *r, const char *path, lc_handler_fn handler);
lc_route *lc_router_any(lc_router *r, const char *path, lc_handler_fn handler);

void lc_route_middleware(lc_route *route, lc_middleware_fn fn);
void lc_router_use(lc_router *r, lc_middleware_fn fn);
unsigned lc_router_allowed(lc_router *r, const char *path);
lc_route *lc_router_match(lc_router *r, const char *method, const char *path,
                          lc_request *req);
const char *lc_method_label(unsigned methods);

#endif

#include "lc/router.h"

#include <ctype.h>

static bool pattern_has_param(const char *path)
{
    return strchr(path, '{') != NULL || strchr(path, '*') != NULL;
}

static unsigned method_bit(const char *method)
{
    if (!method) return 0;
    if (lc_strcaseeq(method, "GET"))     return LC_METHOD_GET;
    if (lc_strcaseeq(method, "POST"))    return LC_METHOD_POST;
    if (lc_strcaseeq(method, "PUT"))     return LC_METHOD_PUT;
    if (lc_strcaseeq(method, "PATCH"))   return LC_METHOD_PATCH;
    if (lc_strcaseeq(method, "DELETE"))  return LC_METHOD_DELETE;
    if (lc_strcaseeq(method, "OPTIONS")) return LC_METHOD_OPTIONS;
    if (lc_strcaseeq(method, "HEAD"))    return LC_METHOD_HEAD;
    return 0;
}

const char *lc_method_label(unsigned methods)
{
    switch (methods) {
    case LC_METHOD_GET:    return "GET";
    case LC_METHOD_POST:   return "POST";
    case LC_METHOD_PUT:    return "PUT";
    case LC_METHOD_PATCH:  return "PATCH";
    case LC_METHOD_DELETE: return "DELETE";
    case LC_METHOD_ANY:    return "ANY";
    default:               return "MIXED";
    }
}

lc_router *lc_router_new(lc_arena *arena)
{
    lc_router *r = lc_arena_zalloc(arena, sizeof(*r));
    r->arena = arena;
    r->prefix = (char *)"";
    r->cap = 32;
    r->routes = lc_arena_alloc(arena, r->cap * sizeof(lc_route));
    return r;
}

void lc_router_destroy(lc_router *r)
{
    (void)r; /* router memory lives in the application arena */
}

void lc_router_set_prefix(lc_router *r, const char *prefix)
{
    r->prefix = lc_arena_strdup(r->arena, prefix ? prefix : "");
}

lc_route *lc_router_add(lc_router *r, unsigned methods, const char *path,
                        lc_handler_fn handler)
{
    if (r->count == r->cap) {
        size_t ncap = r->cap * 2;
        lc_route *next = lc_arena_alloc(r->arena, ncap * sizeof(lc_route));
        memcpy(next, r->routes, r->count * sizeof(lc_route));
        r->routes = next;
        r->cap = ncap;
    }

    lc_route *route = &r->routes[r->count++];
    memset(route, 0, sizeof(*route));
    route->methods = methods;
    route->handler = handler;
    route->arena = r->arena;
    route->order = (int)r->count;

    lc_sb full;
    lc_sb_init(&full, r->arena);
    if (r->prefix && *r->prefix) {
        lc_sb_puts(&full, r->prefix);
        if (path[0] != '/') lc_sb_putc(&full, '/');
    }
    if (path[0] != '/') lc_sb_putc(&full, '/');
    lc_sb_puts(&full, path);
    route->path = lc_arena_strdup(r->arena, lc_sb_cstr(&full));
    route->method_label = (char *)lc_method_label(methods);
    return route;
}

lc_route *lc_router_get(lc_router *r, const char *path, lc_handler_fn handler)
{
    return lc_router_add(r, LC_METHOD_GET, path, handler);
}

lc_route *lc_router_post(lc_router *r, const char *path, lc_handler_fn handler)
{
    return lc_router_add(r, LC_METHOD_POST, path, handler);
}

lc_route *lc_router_put(lc_router *r, const char *path, lc_handler_fn handler)
{
    return lc_router_add(r, LC_METHOD_PUT, path, handler);
}

lc_route *lc_router_patch(lc_router *r, const char *path, lc_handler_fn handler)
{
    return lc_router_add(r, LC_METHOD_PATCH, path, handler);
}

lc_route *lc_router_delete(lc_router *r, const char *path, lc_handler_fn handler)
{
    return lc_router_add(r, LC_METHOD_DELETE, path, handler);
}

lc_route *lc_router_any(lc_router *r, const char *path, lc_handler_fn handler)
{
    return lc_router_add(r, LC_METHOD_ANY, path, handler);
}

void lc_route_middleware(lc_route *route, lc_middleware_fn fn)
{
    if (!route || !route->arena) return;
    size_t n = route->middleware_count + 1;
    lc_middleware_fn *next = lc_arena_alloc(route->arena, n * sizeof(*next));
    if (route->middleware_count)
        memcpy(next, route->middleware, route->middleware_count * sizeof(*next));
    next[route->middleware_count] = fn;
    route->middleware = next;
    route->middleware_count = n;
}

/* Add middleware to the most recently registered route. */
void lc_router_use(lc_router *r, lc_middleware_fn fn)
{
    if (r->count == 0) return;
    lc_route_middleware(&r->routes[r->count - 1], fn);
}

static int params_in(const char *path)
{
    int n = 0;
    for (const char *p = path; *p; p++) {
        if (*p == '{' || *p == '*') n++;
    }
    return n;
}

static bool match_pattern(const char *pattern, const char *path,
                          lc_request *req, int reserve)
{
    const char *p = pattern;
    const char *u = path;
    if (*p == '/') p++;
    if (*u == '/') u++;

    int used = 0;
    while (*p || *u) {
        const char *pseg = p;
        while (*p && *p != '/') p++;
        size_t plen = (size_t)(p - pseg);

        const char *useg = u;
        while (*u && *u != '/') u++;
        size_t ulen = (size_t)(u - useg);

        if (plen == 1 && pseg[0] == '*') {
            if (req && used < reserve) {
                req->params[used].key = (char *)"*";
                req->params[used].value = lc_arena_strdup(req->arena, useg);
                used++;
            }
            p += plen;
            u += strlen(u);
            break;
        }

        if (plen >= 2 && pseg[0] == '{' && pseg[plen - 1] == '}') {
            if (req && used < reserve) {
                req->params[used].key =
                    lc_arena_strndup(req->arena, pseg + 1, plen - 2);
                req->params[used].value =
                    lc_arena_strndup(req->arena, useg, ulen);
                used++;
            }
        } else {
            if (plen != ulen || memcmp(pseg, useg, plen) != 0) return false;
        }

        if (*p == '/') p++;
        if (*u == '/') u++;
    }

    if (req && used != reserve) return false;
    if (req) req->param_count = (size_t)used;
    return true;
}

static lc_route *match_pass(lc_router *r, unsigned method, const char *path,
                            lc_request *req, bool with_params)
{
    for (size_t i = 0; i < r->count; i++) {
        lc_route *route = &r->routes[i];
        if (!(route->methods & method)) continue;
        if (pattern_has_param(route->path) != with_params) continue;

        int reserve = params_in(route->path);
        if (reserve > 0 && req) {
            req->params = lc_arena_alloc(req->arena,
                                         (size_t)reserve * sizeof(lc_pair));
            req->param_count = 0;
        }
        if (match_pattern(route->path, path, req, reserve)) return route;
    }
    return NULL;
}

lc_route *lc_router_match(lc_router *r, const char *method, const char *path,
                          lc_request *req)
{
    unsigned bit = method_bit(method);
    if (!bit) return NULL;
    if (bit == LC_METHOD_HEAD) bit = LC_METHOD_GET;

    lc_route *route = match_pass(r, bit, path, req, false);
    if (!route) route = match_pass(r, bit, path, req, true);
    return route;
}

unsigned lc_router_allowed(lc_router *r, const char *path)
{
    unsigned allowed = 0;
    for (size_t i = 0; i < r->count; i++) {
        if (match_pattern(r->routes[i].path, path, NULL, 0))
            allowed |= r->routes[i].methods;
    }
    if (allowed & LC_METHOD_GET) allowed |= LC_METHOD_HEAD;
    return allowed;
}

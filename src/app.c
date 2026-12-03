#include "lc/app.h"

#include <ctype.h>
#include <unistd.h>

/* ---- config ---------------------------------------------------------- */

lc_config *lc_config_new(lc_arena *arena)
{
    lc_config *c = lc_arena_zalloc(arena, sizeof(*c));
    c->arena = arena;
    c->cap = 32;
    c->entries = lc_arena_alloc(arena, c->cap * sizeof(lc_config_entry));
    return c;
}

void lc_config_set(lc_config *c, const char *key, const char *value)
{
    for (size_t i = 0; i < c->count; i++) {
        if (strcmp(c->entries[i].key, key) == 0) {
            c->entries[i].value = lc_arena_strdup(c->arena, value);
            return;
        }
    }
    if (c->count == c->cap) {
        size_t ncap = c->cap * 2;
        lc_config_entry *next = lc_arena_alloc(c->arena,
                                               ncap * sizeof(lc_config_entry));
        memcpy(next, c->entries, c->count * sizeof(lc_config_entry));
        c->entries = next;
        c->cap = ncap;
    }
    c->entries[c->count].key = lc_arena_strdup(c->arena, key);
    c->entries[c->count].value = lc_arena_strdup(c->arena, value);
    c->count++;
}

/* "app.name" -> "APP_NAME" */
static void config_env_key(char *dst, size_t cap, const char *key)
{
    size_t i = 0;
    for (; key[i] && i + 1 < cap; i++) {
        char ch = key[i];
        dst[i] = (ch == '.' || ch == '-') ? '_' : (char)toupper((unsigned char)ch);
    }
    dst[i] = '\0';
}

const char *lc_config_get_c(lc_config *c, const char *key, const char *fallback)
{
    char env_key[128];
    config_env_key(env_key, sizeof(env_key), key);
    const char *from_env = getenv(env_key);
    if (from_env && *from_env) return from_env;

    for (size_t i = 0; i < c->count; i++) {
        if (strcmp(c->entries[i].key, key) == 0) return c->entries[i].value;
    }
    return fallback;
}

long long lc_config_get_int(lc_config *c, const char *key, long long fallback)
{
    const char *v = lc_config_get_c(c, key, NULL);
    if (!v || !*v) return fallback;
    return strtoll(v, NULL, 10);
}

bool lc_config_get_bool(lc_config *c, const char *key, bool fallback)
{
    const char *v = lc_config_get_c(c, key, NULL);
    if (!v) return fallback;
    return lc_strcaseeq(v, "true") || lc_strcaseeq(v, "1") ||
           lc_strcaseeq(v, "yes") || lc_strcaseeq(v, "on");
}

int lc_config_load_file(lc_config *c, const char *path)
{
    FILE *fp = fopen(path, "r");
    if (!fp) return -1;

    char line[1024];
    while (fgets(line, sizeof(line), fp)) {
        char *s = lc_trim(line);
        if (!*s || *s == '#' || *s == ';') continue;
        char *eq = strchr(s, '=');
        if (!eq) continue;
        *eq = '\0';
        char *key = lc_trim(s);
        char *val = lc_trim(eq + 1);
        size_t vlen = strlen(val);
        if (vlen >= 2 && ((val[0] == '"' && val[vlen - 1] == '"') ||
                          (val[0] == '\'' && val[vlen - 1] == '\''))) {
            val[vlen - 1] = '\0';
            val++;
        }
        if (*key) lc_config_set(c, key, val);
    }
    fclose(fp);
    return 0;
}

int lc_config_load_env(lc_config *c)
{
    const char *path = getenv("LC_ENV_FILE");
    char buf[1024];

    if (path && *path) {
        return lc_config_load_env_path(c, path);
    }

    char cwd[768];
    if (!getcwd(cwd, sizeof(cwd))) return -1;
    snprintf(buf, sizeof(buf), "%s/.env", cwd);
    return lc_config_load_env_path(c, buf);
}

int lc_config_load_env_path(lc_config *c, const char *path)
{
    if (!path || !*path) return -1;
    FILE *fp = fopen(path, "r");
    if (!fp) return -1;

    char line[1024];
    while (fgets(line, sizeof(line), fp)) {
        char *s = lc_trim(line);
        if (!*s || *s == '#') continue;
        char *eq = strchr(s, '=');
        if (!eq) continue;
        *eq = '\0';
        char *key = lc_trim(s);
        char *val = lc_trim(eq + 1);
        size_t vlen = strlen(val);
        if (vlen >= 2 && ((val[0] == '"' && val[vlen - 1] == '"') ||
                          (val[0] == '\'' && val[vlen - 1] == '\''))) {
            val[vlen - 1] = '\0';
            val++;
        }
        if (*key) {
            lc_config_set(c, key, val);
            setenv(key, val, 0); /* real environment wins */
        }
    }
    fclose(fp);
    return 0;
}

void lc_config_dump(lc_config *c)
{
    for (size_t i = 0; i < c->count; i++)
        printf("%-28s = %s\n", c->entries[i].key, c->entries[i].value);
}

/* ---- container ------------------------------------------------------- */

lc_container *lc_container_new(lc_arena *arena)
{
    lc_container *c = lc_arena_zalloc(arena, sizeof(*c));
    c->arena = arena;
    c->cap = 32;
    c->items = lc_arena_alloc(arena, c->cap * sizeof(lc_binding));
    return c;
}

static lc_binding *container_find(lc_container *c, const char *name)
{
    for (size_t i = 0; i < c->count; i++) {
        if (strcmp(c->items[i].name, name) == 0) return &c->items[i];
    }
    return NULL;
}

static void container_put(lc_container *c, const char *name,
                          lc_factory_fn factory, void *context, bool singleton)
{
    lc_binding *existing = container_find(c, name);
    if (existing) {
        existing->factory = factory;
        existing->context = context;
        existing->singleton = singleton;
        existing->resolved = false;
        existing->instance = NULL;
        return;
    }
    if (c->count == c->cap) {
        size_t ncap = c->cap * 2;
        lc_binding *next = lc_arena_alloc(c->arena, ncap * sizeof(lc_binding));
        memcpy(next, c->items, c->count * sizeof(lc_binding));
        c->items = next;
        c->cap = ncap;
    }
    lc_binding *b = &c->items[c->count++];
    b->name = lc_arena_strdup(c->arena, name);
    b->factory = factory;
    b->context = context;
    b->singleton = singleton;
    b->resolved = false;
    b->instance = NULL;
}

void lc_container_bind(lc_container *c, const char *name,
                       lc_factory_fn factory, void *context)
{
    container_put(c, name, factory, context, false);
}

void lc_container_singleton(lc_container *c, const char *name,
                            lc_factory_fn factory, void *context)
{
    container_put(c, name, factory, context, true);
}

void lc_container_instance(lc_container *c, const char *name, void *instance)
{
    container_put(c, name, NULL, NULL, true);
    lc_binding *b = container_find(c, name);
    b->instance = instance;
    b->resolved = true;
}

bool lc_container_bound(lc_container *c, const char *name)
{
    return container_find(c, name) != NULL;
}

void *lc_container_make(lc_container *c, const char *name, void *app)
{
    lc_binding *b = container_find(c, name);
    if (!b) return NULL;
    if (b->singleton && b->resolved) return b->instance;
    void *value = b->factory ? b->factory((lc_app *)app, b->context) : b->instance;
    if (b->singleton) {
        b->instance = value;
        b->resolved = true;
    }
    return value;
}

/* ---- application ----------------------------------------------------- */

lc_app *lc_app_create(const char *base_path)
{
    lc_app *app = lc_xcalloc(1, sizeof(*app));
    app->arena = lc_arena_new(64 * 1024);

    char cwd[1024];
    if (!base_path || !*base_path) {
        base_path = getcwd(cwd, sizeof(cwd)) ? cwd : ".";
    }
    app->base_path = lc_xstrdup(base_path);

    app->config = lc_config_new(app->arena);
    app->container = lc_container_new(app->arena);

    char conf[1200];
    snprintf(conf, sizeof(conf), "%s/config/app.conf", app->base_path);
    lc_config_load_file(app->config, conf);
    /* Laravel reads .env from the project root; LC_ENV_FILE overrides. */
    const char *env_override = getenv("LC_ENV_FILE");
    if (env_override && *env_override) {
        lc_config_load_env(app->config);
    } else {
        char envfile[1300];
        snprintf(envfile, sizeof(envfile), "%s/.env", app->base_path);
        lc_config_load_env_path(app->config, envfile);
    }

    const char *env = lc_config_get_c(app->config, "app.env", "production");
    app->env = lc_xstrdup(env);
    app->debug = lc_config_get_bool(app->config, "app.debug", false);

    app->router = lc_router_new(app->arena);

    lc_container_instance(app->container, "app", app);
    lc_container_instance(app->container, "config", app->config);
    lc_container_instance(app->container, "router", app->router);
    lc_container_instance(app->container, "container", app->container);
    return app;
}

void lc_app_destroy(lc_app *app)
{
    if (!app) return;
    lc_arena_free(app->arena);
    free(app->base_path);
    free(app->env);
    free(app);
}

void lc_app_register(lc_app *app, lc_provider provider)
{
    if (app->provider_count == app->provider_cap) {
        size_t ncap = app->provider_cap ? app->provider_cap * 2 : 8;
        app->providers = lc_xrealloc(app->providers, ncap * sizeof(lc_provider));
        app->provider_cap = ncap;
    }
    app->providers[app->provider_count++] = provider;
}

void lc_app_boot(lc_app *app)
{
    for (size_t i = 0; i < app->provider_count; i++) {
        if (app->providers[i].register_fn)
            app->providers[i].register_fn(app);
    }
    for (size_t i = 0; i < app->provider_count; i++) {
        if (app->providers[i].boot_fn)
            app->providers[i].boot_fn(app);
    }
    app->booted = true;
}

void lc_app_middleware(lc_app *app, lc_middleware_fn fn)
{
    if (app->middleware_count == app->middleware_cap) {
        size_t ncap = app->middleware_cap ? app->middleware_cap * 2 : 8;
        app->middleware = lc_xrealloc(app->middleware,
                                      ncap * sizeof(lc_middleware_fn));
        app->middleware_cap = ncap;
    }
    app->middleware[app->middleware_count++] = fn;
}

void *lc_app_make(lc_app *app, const char *name)
{
    return lc_container_make(app->container, name, app);
}

bool lc_app_bound(lc_app *app, const char *name)
{
    return lc_container_bound(app->container, name);
}

lc_config *lc_app_config(lc_app *app)
{
    return app->config;
}

char *lc_path(lc_app *app, const char *relative)
{
    char buf[2048];
    snprintf(buf, sizeof(buf), "%s/%s", app->base_path, relative);
    return lc_arena_strdup(app->arena, buf);
}

const char *lc_env(lc_app *app, const char *key, const char *fallback)
{
    return lc_config_get_c(app->config, key, fallback);
}

void lc_abort(lc_response *res, int status, const char *message)
{
    lc_response_error(res, status, message);
}

static void allow_header(unsigned allowed, char *buf, size_t cap)
{
    static const struct {
        unsigned bit;
        const char *name;
    } methods[] = {
        { LC_METHOD_GET, "GET" },       { LC_METHOD_HEAD, "HEAD" },
        { LC_METHOD_POST, "POST" },     { LC_METHOD_PUT, "PUT" },
        { LC_METHOD_PATCH, "PATCH" },   { LC_METHOD_DELETE, "DELETE" },
        { LC_METHOD_OPTIONS, "OPTIONS" },
    };
    size_t len = 0;
    buf[0] = '\0';
    for (size_t i = 0; i < sizeof(methods) / sizeof(methods[0]); i++) {
        if (!(allowed & methods[i].bit)) continue;
        int n = snprintf(buf + len, cap - len, "%s%s", len ? ", " : "",
                         methods[i].name);
        if (n < 0 || (size_t)n >= cap - len) break;
        len += (size_t)n;
    }
}

void lc_app_handle(lc_app *app, lc_request *req, lc_response *res)
{
    req->app = app;

    for (size_t i = 0; i < app->middleware_count; i++) {
        if (app->middleware[i] && app->middleware[i](req, res)) return;
    }

    lc_route *route = lc_router_match(app->router, req->method, req->path, req);
    if (!route) {
        unsigned allowed = lc_router_allowed(app->router, req->path);
        if (allowed) {
            char allow[128];
            allow_header(allowed, allow, sizeof(allow));
            lc_response_header(res, "Allow", allow);
            if (lc_request_is_method(req, "OPTIONS")) {
                res->status = 204;
                return;
            }
            lc_response_error(res, 405, "Method not allowed.");
            return;
        }
        lc_response_error(res, 404,
                          "No route matched. The page you requested was not found.");
        return;
    }

    for (size_t i = 0; i < route->middleware_count; i++) {
        if (route->middleware[i] && route->middleware[i](req, res)) return;
    }

    route->handler(req, res);
}

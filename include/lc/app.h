/* Application kernel: config, service container, providers, kernel pipeline. */
#ifndef LC_APP_H
#define LC_APP_H

#include "lc/lc.h"
#include "lc/mem.h"
#include "lc/http.h"
#include "lc/router.h"
#include "lc/str.h"

/* ---- config ---------------------------------------------------------- */

typedef struct {
    char *key;
    char *value;
} lc_config_entry;

typedef struct {
    lc_arena         *arena;
    lc_config_entry  *entries;
    size_t            count;
    size_t            cap;
} lc_config;

lc_config *lc_config_new(lc_arena *arena);
void       lc_config_set(lc_config *c, const char *key, const char *value);
const char *lc_config_get_c(lc_config *c, const char *key, const char *fallback);
long long  lc_config_get_int(lc_config *c, const char *key, long long fallback);
bool       lc_config_get_bool(lc_config *c, const char *key, bool fallback);
int        lc_config_load_file(lc_config *c, const char *path);
int        lc_config_load_env(lc_config *c);
int        lc_config_load_env_path(lc_config *c, const char *path);
void       lc_config_dump(lc_config *c);

/* ---- container ------------------------------------------------------- */

typedef void *(*lc_factory_fn)(struct lc_app *app, void *context);

typedef struct {
    char         *name;
    lc_factory_fn factory;
    void         *context;
    bool          singleton;
    bool          resolved;
    void         *instance;
} lc_binding;

typedef struct {
    lc_arena  *arena;
    lc_binding *items;
    size_t     count;
    size_t     cap;
} lc_container;

lc_container *lc_container_new(lc_arena *arena);
void          lc_container_bind(lc_container *c, const char *name,
                                lc_factory_fn factory, void *context);
void          lc_container_singleton(lc_container *c, const char *name,
                                     lc_factory_fn factory, void *context);
void          lc_container_instance(lc_container *c, const char *name,
                                    void *instance);
void         *lc_container_make(lc_container *c, const char *name, void *app);
bool          lc_container_bound(lc_container *c, const char *name);

/* ---- service providers ---------------------------------------------- */

typedef struct {
    const char *name;
    void (*register_fn)(struct lc_app *app);
    void (*boot_fn)(struct lc_app *app);
} lc_provider;

/* ---- application ----------------------------------------------------- */

typedef struct lc_app {
    char           *base_path;
    lc_arena       *arena;
    lc_config      *config;
    lc_container   *container;
    lc_router      *router;
    lc_provider    *providers;
    size_t          provider_count;
    size_t          provider_cap;
    lc_middleware_fn *middleware;
    size_t          middleware_count;
    size_t          middleware_cap;
    char           *env;
    bool            debug;
    bool            booted;
} lc_app;

lc_app *lc_app_create(const char *base_path);
void    lc_app_destroy(lc_app *app);

void lc_app_register(lc_app *app, lc_provider provider);
void lc_app_boot(lc_app *app);
void lc_app_middleware(lc_app *app, lc_middleware_fn fn);

void *lc_app_make(lc_app *app, const char *name);
bool  lc_app_bound(lc_app *app, const char *name);
lc_config *lc_app_config(lc_app *app);

/* Kernel entry point for one request. */
void lc_app_handle(lc_app *app, lc_request *req, lc_response *res);

/* Helpers */
char *lc_path(lc_app *app, const char *relative);
const char *lc_env(lc_app *app, const char *key, const char *fallback);
void lc_abort(lc_response *res, int status, const char *message);

#endif

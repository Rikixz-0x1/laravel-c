#include "app/Providers/AppServiceProvider.h"
#include "routes/web.h"

#include "lc/db.h"
#include "lc/support.h"

/* ---- database -------------------------------------------------------- */

static void *database_factory(lc_app *app, void *context)
{
    (void)context;
    char path[1200];
    snprintf(path, sizeof(path), "%s/database/database.sqlite", app->base_path);
    lc_db *db = lc_db_open(app->arena, path);
    if (!db->handle)
        lc_error("database: cannot open %s", path);
    return db;
}

/* ---- middleware ------------------------------------------------------ */

static int middleware_cors(lc_request *req, lc_response *res)
{
    (void)req;
    lc_response_header(res, "Access-Control-Allow-Origin", "*");
    lc_response_header(res, "Access-Control-Allow-Methods",
                       "GET, POST, PUT, PATCH, DELETE, OPTIONS");
    lc_response_header(res, "Access-Control-Allow-Headers",
                       "Content-Type, Authorization, Accept");
    return 0;
}

static int middleware_powered_by(lc_request *req, lc_response *res)
{
    (void)req;
    lc_response_header(res, "X-Powered-By", LC_FRAMEWORK_NAME "/" LC_VERSION);
    return 0;
}

static int middleware_request_log(lc_request *req, lc_response *res)
{
    (void)res;
    lc_info("%s %s from %s", req->method, req->path,
            req->remote_addr ? req->remote_addr : "-");
    return 0;
}

/* ---- providers ------------------------------------------------------- */

static void register_database(lc_app *app)
{
    lc_container_singleton(app->container, "db", database_factory, NULL);
    /* Resolve at boot so request threads only ever read the cached instance. */
    lc_app_make(app, "db");
}

static void boot_http(lc_app *app)
{
    lc_app_middleware(app, middleware_cors);
    lc_app_middleware(app, middleware_powered_by);
    if (lc_config_get_bool(app->config, "logging.requests", false))
        lc_app_middleware(app, middleware_request_log);
}

static void boot_routes(lc_app *app)
{
    routes_register(app->router);
}

void app_register_providers(lc_app *app)
{
    lc_app_register(app, (lc_provider){
        .name = "DatabaseServiceProvider",
        .register_fn = register_database,
    });
    lc_app_register(app, (lc_provider){
        .name = "HttpServiceProvider",
        .boot_fn = boot_http,
    });
    lc_app_register(app, (lc_provider){
        .name = "RouteServiceProvider",
        .boot_fn = boot_routes,
    });
}

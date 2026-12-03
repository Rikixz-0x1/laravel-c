#include "app/Http/Controllers/Controller.h"

#include "lc/app.h"
#include "lc/support.h"

static long long fib(long long n)
{
    if (n < 2) return n;
    return fib(n - 1) + fib(n - 2);
}

static void render_welcome(lc_request *req, lc_response *res)
{
    lc_router *router = lc_app_make(req->app, "router");
    char routes[16];
    snprintf(routes, sizeof(routes), "%zu", router ? router->count : 0);

    lc_view_var vars[] = {
        { "app_name", "Laravel C", false },
        { "version",  LC_VERSION, false },
        { "environment", req->app->env, false },
        { "routes", routes, false },
        { "year", "2026", false },
    };

    char *html = lc_view_render(req->arena, req->app->base_path,
                                "welcome", vars, sizeof(vars) / sizeof(vars[0]));
    if (!html) {
        lc_response_text(res, 200,
                         "Laravel C is running. Create resources/views/welcome.html "
                         "to render the dashboard.");
        return;
    }
    lc_response_html(res, 200, html);
}

void handle_home(lc_request *req, lc_response *res)
{
    render_welcome(req, res);
}

void handle_welcome(lc_request *req, lc_response *res)
{
    render_welcome(req, res);
}

void handle_ping(lc_request *req, lc_response *res)
{
    (void)req;
    lc_response_json(res, 200,
                     "{\"pong\":true,\"framework\":\"Laravel\",\"version\":\"12.x\"}");
}

void handle_health(lc_request *req, lc_response *res)
{
    (void)req;
    lc_sb sb;
    lc_sb_init(&sb, req->arena);
    lc_json j;
    lc_json_init(&j, &sb);
    lc_json_obj(&j);
    lc_json_key(&j, "status");
    lc_json_str(&j, "ok");
    lc_json_key(&j, "framework");
    lc_json_str(&j, LC_FRAMEWORK_NAME);
    lc_json_key(&j, "version");
    lc_json_str(&j, LC_VERSION);
    lc_json_key(&j, "uptime_ok");
    lc_json_bool(&j, true);
    lc_json_end(&j);
    lc_response_json(res, 200, lc_sb_cstr(&sb));
}

void handle_compute(lc_request *req, lc_response *res)
{
    long long n = 25;
    const char *q = lc_request_query(req, "n");
    if (q && *q) {
        long long parsed = strtoll(q, NULL, 10);
        if (parsed >= 0 && parsed <= 38) n = parsed;
    }

    long long result = fib(n);
    lc_sb sb;
    lc_sb_init(&sb, req->arena);
    lc_json j;
    lc_json_init(&j, &sb);
    lc_json_obj(&j);
    lc_json_key(&j, "n");
    lc_json_int(&j, n);
    lc_json_key(&j, "result");
    lc_json_int(&j, result);
    lc_json_end(&j);
    lc_response_json(res, 200, lc_sb_cstr(&sb));
}

void handle_item_show(lc_request *req, lc_response *res)
{
    const char *raw = lc_request_param(req, "id");
    char *end = NULL;
    long long id = raw ? strtoll(raw, &end, 10) : 0;
    if (!raw || !*raw || (end && *end) || id <= 0) {
        lc_response_error(res, 404, "Item not found.");
        return;
    }

    lc_sb sb;
    lc_sb_init(&sb, req->arena);
    lc_json j;
    lc_json_init(&j, &sb);
    lc_json_obj(&j);
    lc_json_key(&j, "id");
    lc_json_int(&j, id);
    lc_json_key(&j, "name");
    lc_json_printf(&j, "\"Item %lld\"", id);
    lc_json_key(&j, "price");
    lc_json_printf(&j, "%.1f", (double)id + 0.5);
    lc_json_key(&j, "in_stock");
    lc_json_bool(&j, id % 2 == 0);
    lc_json_key(&j, "tags");
    lc_json_arr(&j);
    lc_json_str(&j, "alpha");
    lc_json_str(&j, "beta");
    lc_json_end(&j);
    lc_json_key(&j, "meta");
    lc_json_obj(&j);
    lc_json_key(&j, "sku");
    lc_json_printf(&j, "\"SKU-%04lld\"", id);
    lc_json_end(&j);
    lc_json_end(&j);
    lc_response_json(res, 200, lc_sb_cstr(&sb));
}

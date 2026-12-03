#include "app/Http/Controllers/Controller.h"

#include "lc/app.h"
#include "lc/db.h"
#include "lc/support.h"

static lc_db *db_of(lc_request *req)
{
    lc_db *db = lc_app_make(req->app, "db");
    if (!db || !db->handle) return NULL;
    return db;
}

static long long route_id(lc_request *req, bool *ok)
{
    const char *raw = lc_request_param(req, "id");
    char *end = NULL;
    long long id = raw ? strtoll(raw, &end, 10) : 0;
    *ok = raw && *raw && (!end || !*end) && id > 0;
    return id;
}

static bool find_user(lc_request *req, long long id, lc_row **out)
{
    lc_query q;
    lc_query_init(&q, db_of(req), "users");
    lc_query_select(&q, "id, name, email, created_at");
    lc_query_where_int(&q, "id", "=", id);
    *out = lc_query_first(&q, req->arena);
    return *out != NULL;
}

void handle_users_index(lc_request *req, lc_response *res)
{
    lc_db *db = db_of(req);
    if (!db) {
        lc_response_error(res, 500, "Database is not available.");
        return;
    }

    long limit = 25;
    long offset = 0;
    const char *qlimit = lc_request_query(req, "limit");
    const char *qoffset = lc_request_query(req, "offset");
    if (qlimit && *qlimit) limit = strtol(qlimit, NULL, 10);
    if (qoffset && *qoffset) offset = strtol(qoffset, NULL, 10);
    if (limit < 1) limit = 1;
    if (limit > 100) limit = 100;
    if (offset < 0) offset = 0;

    lc_query q;
    lc_query_init(&q, db, "users");
    lc_query_select(&q, "id, name, email, created_at");
    lc_query_order_by(&q, "id", "ASC");
    lc_query_limit(&q, limit, offset);

    lc_result *rows = lc_query_get(&q, req->arena);
    if (!rows) {
        lc_response_error(res, 500, lc_db_error(db));
        return;
    }

    lc_sb data;
    lc_sb_init(&data, req->arena);
    lc_result_json(rows, &data);

    lc_sb payload;
    lc_sb_init(&payload, req->arena);
    lc_json j;
    lc_json_init(&j, &payload);
    lc_json_obj(&j);
    lc_json_key(&j, "data");
    lc_json_raw(&j, lc_sb_cstr(&data));
    lc_json_key(&j, "count");
    lc_json_int(&j, (long long)rows->count);
    lc_json_end(&j);
    lc_response_json(res, 200, lc_sb_cstr(&payload));
}

void handle_users_show(lc_request *req, lc_response *res)
{
    bool ok = false;
    long long id = route_id(req, &ok);
    if (!ok) {
        lc_response_error(res, 404, "User not found.");
        return;
    }
    if (!db_of(req)) {
        lc_response_error(res, 500, "Database is not available.");
        return;
    }

    lc_row *row = NULL;
    if (!find_user(req, id, &row)) {
        lc_response_error(res, 404, "User not found.");
        return;
    }

    lc_sb row_json;
    lc_sb_init(&row_json, req->arena);
    lc_row_json(row, &row_json);

    lc_sb payload;
    lc_sb_init(&payload, req->arena);
    lc_json j;
    lc_json_init(&j, &payload);
    lc_json_obj(&j);
    lc_json_key(&j, "data");
    lc_json_raw(&j, lc_sb_cstr(&row_json));
    lc_json_end(&j);
    lc_response_json(res, 200, lc_sb_cstr(&payload));
}

void handle_users_store(lc_request *req, lc_response *res)
{
    lc_db *db = db_of(req);
    if (!db) {
        lc_response_error(res, 500, "Database is not available.");
        return;
    }

    lc_json_value *input = lc_request_json(req);
    static const char *const rules[] = {
        "name:required|string|min:2|max:80",
        "email:required|email|max:120",
    };

    lc_sb errors;
    lc_sb_init(&errors, req->arena);
    if (!lc_validate(input, rules, 2, &errors, NULL)) {
        lc_validate_abort(res, &errors);
        return;
    }

    const char *name = lc_json_get_string(input, "name", NULL);
    const char *email = lc_json_get_string(input, "email", NULL);
    if (!name || !email) {
        lc_response_error(res, 422, "The given data was invalid.");
        return;
    }

    lc_query q;
    lc_query_init(&q, db, "users");
    const char *cols[] = { "name", "email" };
    const char *vals[] = { name, email };
    long long id = lc_query_insert(&q, cols, vals, 2);
    if (id < 0) {
        lc_response_error(res, 500, lc_db_error(db));
        return;
    }

    lc_row *row = NULL;
    if (!find_user(req, id, &row)) {
        lc_response_error(res, 500, "The user could not be loaded.");
        return;
    }

    lc_sb row_json;
    lc_sb_init(&row_json, req->arena);
    lc_row_json(row, &row_json);

    lc_sb payload;
    lc_sb_init(&payload, req->arena);
    lc_json j;
    lc_json_init(&j, &payload);
    lc_json_obj(&j);
    lc_json_key(&j, "data");
    lc_json_raw(&j, lc_sb_cstr(&row_json));
    lc_json_end(&j);

    char location[64];
    snprintf(location, sizeof(location), "/api/users/%lld", id);
    lc_response_header(res, "Location", location);
    lc_response_json(res, 201, lc_sb_cstr(&payload));
}

void handle_users_update(lc_request *req, lc_response *res)
{
    lc_db *db = db_of(req);
    if (!db) {
        lc_response_error(res, 500, "Database is not available.");
        return;
    }

    bool ok = false;
    long long id = route_id(req, &ok);
    if (!ok) {
        lc_response_error(res, 404, "User not found.");
        return;
    }

    lc_row *existing = NULL;
    if (!find_user(req, id, &existing)) {
        lc_response_error(res, 404, "User not found.");
        return;
    }

    lc_json_value *input = lc_request_json(req);
    static const char *const rules[] = {
        "name:required|string|min:2|max:80",
        "email:required|email|max:120",
    };

    lc_sb errors;
    lc_sb_init(&errors, req->arena);
    if (!lc_validate(input, rules, 2, &errors, NULL)) {
        lc_validate_abort(res, &errors);
        return;
    }

    const char *name = lc_json_get_string(input, "name", NULL);
    const char *email = lc_json_get_string(input, "email", NULL);

    lc_query q;
    lc_query_init(&q, db, "users");
    lc_query_where_int(&q, "id", "=", id);
    const char *cols[] = { "name", "email" };
    const char *vals[] = { name, email };
    int changed = lc_query_update(&q, cols, vals, 2);
    if (changed < 0) {
        lc_response_error(res, 500, lc_db_error(db));
        return;
    }

    lc_row *row = NULL;
    if (!find_user(req, id, &row)) {
        lc_response_error(res, 404, "User not found.");
        return;
    }

    lc_sb row_json;
    lc_sb_init(&row_json, req->arena);
    lc_row_json(row, &row_json);

    lc_sb payload;
    lc_sb_init(&payload, req->arena);
    lc_json j;
    lc_json_init(&j, &payload);
    lc_json_obj(&j);
    lc_json_key(&j, "data");
    lc_json_raw(&j, lc_sb_cstr(&row_json));
    lc_json_end(&j);
    lc_response_json(res, 200, lc_sb_cstr(&payload));
}

void handle_users_destroy(lc_request *req, lc_response *res)
{
    lc_db *db = db_of(req);
    if (!db) {
        lc_response_error(res, 500, "Database is not available.");
        return;
    }

    bool ok = false;
    long long id = route_id(req, &ok);
    if (!ok) {
        lc_response_error(res, 404, "User not found.");
        return;
    }

    lc_query q;
    lc_query_init(&q, db, "users");
    lc_query_where_int(&q, "id", "=", id);
    int changed = lc_query_delete(&q);
    if (changed < 0) {
        lc_response_error(res, 500, lc_db_error(db));
        return;
    }
    if (changed == 0) {
        lc_response_error(res, 404, "User not found.");
        return;
    }

    res->status = 204;
    lc_sb_clear(&res->body);
}

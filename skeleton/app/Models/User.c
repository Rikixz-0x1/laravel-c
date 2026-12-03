#include "app/Models/User.h"

/* The default model, Laravel's app/Models/User.php equivalent. Queries stay
   explicit: no reflection, no hydration. */
lc_result *User_all(lc_app *app, lc_arena *arena, long limit, long offset)
{
    lc_query q;
    lc_query_init(&q, lc_app_make(app, "db"), "users");
    lc_query_select(&q, "id, name, email, created_at");
    lc_query_order_by(&q, "id", "ASC");
    lc_query_limit(&q, limit, offset);
    return lc_query_get(&q, arena);
}

lc_row *User_find(lc_app *app, lc_arena *arena, long long id)
{
    lc_query q;
    lc_query_init(&q, lc_app_make(app, "db"), "users");
    lc_query_select(&q, "id, name, email, created_at");
    lc_query_where_int(&q, "id", "=", id);
    return lc_query_first(&q, arena);
}

long long User_create(lc_db *db, const char *name, const char *email)
{
    lc_query q;
    lc_query_init(&q, db, "users");
    const char *cols[] = { "name", "email" };
    const char *vals[] = { name, email };
    return lc_query_insert(&q, cols, vals, 2);
}

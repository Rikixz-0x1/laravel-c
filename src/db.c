#include "lc/db.h"

#include <ctype.h>

lc_db *lc_db_open(lc_arena *arena, const char *path)
{
    lc_db *db = lc_arena_zalloc(arena, sizeof(*db));
    db->path = lc_arena_strdup(arena, path);
    int rc = sqlite3_open_v2(path, &db->handle,
                             SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE |
                                 SQLITE_OPEN_FULLMUTEX,
                             NULL);
    if (rc != SQLITE_OK) {
        if (db->handle) sqlite3_close(db->handle);
        db->handle = NULL;
        db->last_error = rc;
        return db;
    }
    sqlite3_busy_timeout(db->handle, 3000);
    sqlite3_exec(db->handle, "PRAGMA journal_mode=WAL;", NULL, NULL, NULL);
    sqlite3_exec(db->handle, "PRAGMA synchronous=NORMAL;", NULL, NULL, NULL);
    return db;
}

void lc_db_close(lc_db *db)
{
    if (db && db->handle) {
        sqlite3_close(db->handle);
        db->handle = NULL;
    }
}

int lc_db_exec(lc_db *db, const char *sql)
{
    if (!db || !db->handle) return SQLITE_MISUSE;
    char *err = NULL;
    int rc = sqlite3_exec(db->handle, sql, NULL, NULL, &err);
    if (err) sqlite3_free(err);
    db->last_error = rc;
    return rc;
}

const char *lc_db_error(lc_db *db)
{
    if (!db || !db->handle) return "database is not connected";
    return sqlite3_errmsg(db->handle);
}

long long lc_db_last_id(lc_db *db)
{
    return db && db->handle ? sqlite3_last_insert_rowid(db->handle) : 0;
}

void lc_query_init(lc_query *q, lc_db *db, const char *table)
{
    memset(q, 0, sizeof(*q));
    q->db = db;
    q->table = table;
    q->columns = "*";
    q->limit = -1;
    q->offset = 0;
}

lc_query *lc_query_select(lc_query *q, const char *columns)
{
    q->columns = columns;
    return q;
}

static void where_join(lc_query *q)
{
    if (q->where_len) return;
    memcpy(q->where, " WHERE ", 7);
    q->where_len = 7;
    q->where[7] = '\0';
}

static void where_append(lc_query *q, const char *col, const char *op,
                         const char *placeholder)
{
    size_t need = strlen(col) + strlen(op) + strlen(placeholder) + 8;
    if (q->where_len + need + 1 >= sizeof(q->where)) return;
    where_join(q);
    int n = snprintf(q->where + q->where_len, sizeof(q->where) - q->where_len,
                     "%s `%s` %s %s",
                     q->where_len > 7 ? " AND" : "", col, op, placeholder);
    if (n > 0) q->where_len += (size_t)n;
}

lc_query *lc_query_where_str(lc_query *q, const char *col, const char *op,
                             const char *value)
{
    if (q->param_count >= LC_MAX_WHERE) return q;
    where_append(q, col, op, "?");
    q->params[q->param_count++] = value ? value : "";
    return q;
}

lc_query *lc_query_where_int(lc_query *q, const char *col, const char *op,
                             long long value)
{
    if (q->param_count >= LC_MAX_WHERE) return q;
    where_append(q, col, op, "?");
    snprintf(q->param_bufs[q->param_count], sizeof(q->param_bufs[0]),
             "%lld", value);
    q->params[q->param_count] = q->param_bufs[q->param_count];
    q->param_count++;
    return q;
}

lc_query *lc_query_order_by(lc_query *q, const char *col, const char *dir)
{
    q->order_by = col;
    q->order_dir = dir ? dir : "ASC";
    return q;
}

lc_query *lc_query_limit(lc_query *q, long limit, long offset)
{
    q->limit = limit;
    q->offset = offset;
    return q;
}

static void build_select(lc_query *q, lc_sb *sql)
{
    lc_sb_printf(sql, "SELECT %s FROM `%s`%s", q->columns, q->table, q->where);
    if (q->order_by)
        lc_sb_printf(sql, " ORDER BY `%s` %s", q->order_by,
                     q->order_dir ? q->order_dir : "ASC");
    if (q->limit >= 0) lc_sb_printf(sql, " LIMIT %ld OFFSET %ld", q->limit,
                                    q->offset);
}

static void bind_params(sqlite3_stmt *stmt, lc_query *q)
{
    for (size_t i = 0; i < q->param_count; i++) {
        sqlite3_bind_text(stmt, (int)(i + 1), q->params[i], -1,
                          SQLITE_TRANSIENT);
    }
}

lc_result *lc_query_get(lc_query *q, lc_arena *arena)
{
    if (!q->db || !q->db->handle) return NULL;

    lc_sb sql;
    lc_sb_init(&sql, arena);
    build_select(q, &sql);

    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(q->db->handle, lc_sb_cstr(&sql), -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        q->db->last_error = rc;
        return NULL;
    }
    bind_params(stmt, q);

    lc_result *result = lc_arena_zalloc(arena, sizeof(*result));
    size_t row_cap = 0;

    int ncols = sqlite3_column_count(stmt);
    result->ncols = (size_t)ncols;
    result->cols = lc_arena_alloc(arena, (size_t)ncols * sizeof(char *));
    for (int i = 0; i < ncols; i++) {
        const char *name = sqlite3_column_name(stmt, i);
        result->cols[i] = lc_arena_strdup(arena, name ? name : "");
    }

    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        if (result->count == row_cap) {
            size_t ncap = row_cap ? row_cap * 2 : 16;
            lc_row *rows = lc_arena_alloc(arena, ncap * sizeof(lc_row));
            if (result->count) memcpy(rows, result->rows,
                                      result->count * sizeof(lc_row));
            result->rows = rows;
            row_cap = ncap;
        }
        lc_row *row = &result->rows[result->count];
        row->ncols = (size_t)ncols;
        row->cols = result->cols;
        row->vals = lc_arena_alloc(arena, (size_t)ncols * sizeof(char *));
        row->types = lc_arena_alloc(arena, (size_t)ncols * sizeof(int));
        for (int i = 0; i < ncols; i++) {
            row->types[i] = sqlite3_column_type(stmt, i);
            const unsigned char *text = sqlite3_column_text(stmt, i);
            if (!text) {
                row->vals[i] = NULL;
            } else {
                int len = sqlite3_column_bytes(stmt, i);
                row->vals[i] = lc_arena_strndup(arena, (const char *)text,
                                                (size_t)len);
            }
        }
        result->count++;
    }

    if (rc != SQLITE_DONE) q->db->last_error = rc;
    sqlite3_finalize(stmt);
    return result;
}

lc_row *lc_query_first(lc_query *q, lc_arena *arena)
{
    long old_limit = q->limit;
    long old_offset = q->offset;
    q->limit = 1;
    q->offset = 0;
    lc_result *result = lc_query_get(q, arena);
    q->limit = old_limit;
    q->offset = old_offset;
    if (!result || result->count == 0) return NULL;
    return &result->rows[0];
}

long long lc_query_insert(lc_query *q, const char **cols, const char **vals,
                          size_t n)
{
    if (!q->db || !q->db->handle || n == 0) return -1;

    lc_sb sql;
    lc_sb_init(&sql, NULL);
    lc_sb_printf(&sql, "INSERT INTO `%s` (", q->table);
    for (size_t i = 0; i < n; i++)
        lc_sb_printf(&sql, "%s`%s`", i ? ", " : "", cols[i]);
    lc_sb_puts(&sql, ") VALUES (");
    for (size_t i = 0; i < n; i++) lc_sb_puts(&sql, i ? ", ?" : "?");
    lc_sb_putc(&sql, ')');

    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(q->db->handle, lc_sb_cstr(&sql), -1, &stmt, NULL);
    lc_sb_free(&sql);
    if (rc != SQLITE_OK) {
        q->db->last_error = rc;
        return -1;
    }
    for (size_t i = 0; i < n; i++)
        sqlite3_bind_text(stmt, (int)(i + 1), vals[i] ? vals[i] : "", -1,
                          SQLITE_TRANSIENT);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    q->db->last_error = rc;
    return rc == SQLITE_DONE ? sqlite3_last_insert_rowid(q->db->handle) : -1;
}

static void build_update(lc_query *q, lc_sb *sql, const char **cols, size_t n)
{
    lc_sb_printf(sql, "UPDATE `%s` SET ", q->table);
    for (size_t i = 0; i < n; i++)
        lc_sb_printf(sql, "%s`%s` = ?", i ? ", " : "", cols[i]);
    lc_sb_puts(sql, q->where);
}

int lc_query_update(lc_query *q, const char **cols, const char **vals, size_t n)
{
    if (!q->db || !q->db->handle || n == 0) return -1;

    lc_sb sql;
    lc_sb_init(&sql, NULL);
    build_update(q, &sql, cols, n);

    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(q->db->handle, lc_sb_cstr(&sql), -1, &stmt, NULL);
    lc_sb_free(&sql);
    if (rc != SQLITE_OK) {
        q->db->last_error = rc;
        return -1;
    }
    int idx = 1;
    for (size_t i = 0; i < n; i++)
        sqlite3_bind_text(stmt, idx++, vals[i] ? vals[i] : "", -1,
                          SQLITE_TRANSIENT);
    for (size_t i = 0; i < q->param_count; i++)
        sqlite3_bind_text(stmt, idx++, q->params[i], -1, SQLITE_TRANSIENT);

    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    q->db->last_error = rc;
    return rc == SQLITE_DONE ? sqlite3_changes(q->db->handle) : -1;
}

int lc_query_delete(lc_query *q)
{
    if (!q->db || !q->db->handle) return -1;

    lc_sb sql;
    lc_sb_init(&sql, NULL);
    lc_sb_printf(&sql, "DELETE FROM `%s`%s", q->table, q->where);

    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(q->db->handle, lc_sb_cstr(&sql), -1, &stmt, NULL);
    lc_sb_free(&sql);
    if (rc != SQLITE_OK) {
        q->db->last_error = rc;
        return -1;
    }
    bind_params(stmt, q);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    q->db->last_error = rc;
    return rc == SQLITE_DONE ? sqlite3_changes(q->db->handle) : -1;
}

const char *lc_row_get(lc_row *row, const char *col)
{
    if (!row) return "";
    for (size_t i = 0; i < row->ncols; i++) {
        if (row->cols[i] && strcmp(row->cols[i], col) == 0)
            return row->vals[i] ? row->vals[i] : "";
    }
    return "";
}

long long lc_row_get_int(lc_row *row, const char *col)
{
    return strtoll(lc_row_get(row, col), NULL, 10);
}

void lc_row_json(lc_row *row, lc_sb *out)
{
    lc_json j;
    lc_json_init(&j, out);
    lc_json_obj(&j);
    for (size_t i = 0; i < row->ncols; i++) {
        lc_json_key(&j, row->cols[i]);
        int type = row->types ? row->types[i] : SQLITE_TEXT;
        if (type == SQLITE_NULL) {
            lc_json_null(&j);
        } else if (type == SQLITE_INTEGER) {
            lc_json_int(&j, strtoll(row->vals[i] ? row->vals[i] : "0", NULL, 10));
        } else if (type == SQLITE_FLOAT) {
            lc_json_double(&j, strtod(row->vals[i] ? row->vals[i] : "0", NULL));
        } else {
            lc_json_str(&j, row->vals[i]);
        }
    }
    lc_json_end(&j);
}

void lc_result_json(lc_result *result, lc_sb *out)
{
    lc_json j;
    lc_json_init(&j, out);
    lc_json_arr(&j);
    if (result) {
        for (size_t i = 0; i < result->count; i++) {
            lc_row *row = &result->rows[i];
            lc_json_obj(&j);
            for (size_t c = 0; c < result->ncols; c++) {
                lc_json_key(&j, result->cols[c]);
                int type = row->types ? row->types[c] : SQLITE_TEXT;
                const char *value = row->vals[c];
                if (type == SQLITE_NULL || !value) {
                    lc_json_null(&j);
                } else if (type == SQLITE_INTEGER) {
                    lc_json_int(&j, strtoll(value, NULL, 10));
                } else if (type == SQLITE_FLOAT) {
                    lc_json_double(&j, strtod(value, NULL));
                } else {
                    lc_json_str(&j, value);
                }
            }
            lc_json_end(&j);
        }
    }
    lc_json_end(&j);
}

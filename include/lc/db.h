/* SQLite-backed query builder (the "Eloquent" corner of Laravel C). */
#ifndef LC_DB_H
#define LC_DB_H

#include "lc/lc.h"
#include "lc/mem.h"
#include "lc/json.h"
#include <sqlite3.h>

typedef struct {
    sqlite3 *handle;
    char    *path;
    int      last_error;
} lc_db;

lc_db *lc_db_open(lc_arena *arena, const char *path);
void   lc_db_close(lc_db *db);
int    lc_db_exec(lc_db *db, const char *sql);
const char *lc_db_error(lc_db *db);
long long  lc_db_last_id(lc_db *db);

typedef struct {
    char  **cols;
    char  **vals;
    int    *types;
    size_t  ncols;
} lc_row;

typedef struct {
    lc_row  *rows;
    size_t   count;
    size_t   ncols;
    char   **cols;
} lc_result;

#define LC_MAX_WHERE 16

typedef struct {
    lc_db      *db;
    const char *table;
    const char *columns;
    size_t      where_len;
    char        where[2048];
    const char *params[LC_MAX_WHERE];
    char        param_bufs[LC_MAX_WHERE][32];
    size_t      param_count;
    const char *order_by;
    const char *order_dir;
    long        limit;
    long        offset;
} lc_query;

void lc_query_init(lc_query *q, lc_db *db, const char *table);
lc_query *lc_query_select(lc_query *q, const char *columns);
lc_query *lc_query_where_str(lc_query *q, const char *col, const char *op,
                             const char *value);
lc_query *lc_query_where_int(lc_query *q, const char *col, const char *op,
                             long long value);
lc_query *lc_query_order_by(lc_query *q, const char *col, const char *dir);
lc_query *lc_query_limit(lc_query *q, long limit, long offset);

/* Result is copied into `arena`. */
lc_result *lc_query_get(lc_query *q, lc_arena *arena);
lc_row    *lc_query_first(lc_query *q, lc_arena *arena);

long long lc_query_insert(lc_query *q, const char **cols, const char **vals,
                          size_t n);
int       lc_query_update(lc_query *q, const char **cols, const char **vals,
                          size_t n);
int       lc_query_delete(lc_query *q);

const char *lc_row_get(lc_row *row, const char *col);
long long   lc_row_get_int(lc_row *row, const char *col);
void        lc_result_json(lc_result *result, lc_sb *out);
void        lc_row_json(lc_row *row, lc_sb *out);

#endif

/* JSON writer and a small recursive-descent parser. */
#ifndef LC_JSON_H
#define LC_JSON_H

#include "lc/lc.h"
#include "lc/mem.h"
#include "lc/str.h"

/* ---- writer ---------------------------------------------------------- */

typedef struct {
    lc_sb *out;
    int    depth;
    int    after_key;
    struct {
        char   kind;  /* '{' or '[' */
        size_t count;
    } stack[64];
} lc_json;

void lc_json_init(lc_json *j, lc_sb *out);

lc_json *lc_json_obj(lc_json *j);
lc_json *lc_json_arr(lc_json *j);
lc_json *lc_json_end(lc_json *j);
lc_json *lc_json_key(lc_json *j, const char *key);
lc_json *lc_json_str(lc_json *j, const char *value);
lc_json *lc_json_strn(lc_json *j, const char *value, size_t len);
lc_json *lc_json_int(lc_json *j, long long value);
lc_json *lc_json_double(lc_json *j, double value);
lc_json *lc_json_bool(lc_json *j, bool value);
lc_json *lc_json_null(lc_json *j);
lc_json *lc_json_raw(lc_json *j, const char *raw);
lc_json *lc_json_printf(lc_json *j, const char *fmt, ...)
             __attribute__((format(printf, 2, 3)));
const char *lc_json_done(lc_json *j);

/* ---- values / parser ------------------------------------------------- */

enum lc_json_type {
    LC_JSON_NULL = 0,
    LC_JSON_BOOL,
    LC_JSON_NUMBER,
    LC_JSON_STRING,
    LC_JSON_ARRAY,
    LC_JSON_OBJECT
};

typedef struct lc_json_value {
    enum lc_json_type      type;
    bool                   boolean;
    double                 number;
    char                  *string;
    struct lc_json_value **items;
    char                 **keys;
    size_t                 count;
    size_t                 cap;
} lc_json_value;

lc_json_value *lc_json_parse(lc_arena *arena, const char *text, size_t len);
lc_json_value *lc_json_get(lc_json_value *obj, const char *key);
lc_json_value *lc_json_at(lc_json_value *arr, size_t index);
const char    *lc_json_get_string(lc_json_value *obj, const char *key,
                                  const char *fallback);
long long      lc_json_get_int(lc_json_value *obj, const char *key,
                               long long fallback);
bool           lc_json_get_bool(lc_json_value *obj, const char *key,
                                bool fallback);
bool           lc_json_is_null(lc_json_value *v);

/* Encode one parsed value back to compact JSON. */
void lc_json_encode_value(lc_sb *out, lc_json_value *v);

#endif

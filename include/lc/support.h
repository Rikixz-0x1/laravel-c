/* Validation, logging and the tiny view engine. */
#ifndef LC_SUPPORT_H
#define LC_SUPPORT_H

#include "lc/lc.h"
#include "lc/mem.h"
#include "lc/str.h"
#include "lc/json.h"
#include "lc/http.h"

/* ---- validation ------------------------------------------------------ */

/*
 * Rules are given as "field:rule|rule|rule", for example:
 *   "name:required|string|min:3|max:60"
 *   "email:required|email"
 *   "age:nullable|integer|min:18"
 * Returns true when valid. On failure `errors` receives a JSON object of
 * field -> [messages] (Laravel-style).
 */
bool lc_validate(lc_json_value *input, const char *const *rules, size_t n,
                 lc_sb *errors, lc_sb *validated_json);
void lc_validate_abort(lc_response *res, lc_sb *errors);

/* ---- logging --------------------------------------------------------- */

typedef enum {
    LC_LOG_DEBUG = 0,
    LC_LOG_INFO,
    LC_LOG_WARN,
    LC_LOG_ERROR
} lc_log_level;

void lc_log_set_level(lc_log_level level);
void lc_log(lc_log_level level, const char *fmt, ...)
        __attribute__((format(printf, 2, 3)));
#define lc_info(...)  lc_log(LC_LOG_INFO, __VA_ARGS__)
#define lc_warn(...)  lc_log(LC_LOG_WARN, __VA_ARGS__)
#define lc_error(...) lc_log(LC_LOG_ERROR, __VA_ARGS__)
#define lc_debug(...) lc_log(LC_LOG_DEBUG, __VA_ARGS__)

/* ---- views ----------------------------------------------------------- */

typedef struct {
    const char *key;
    const char *value;
    bool        raw; /* false = HTML-escape the value */
} lc_view_var;

/*
 * Resolves "<base>/resources/views/<name>.html", substitutes {{ key }} /
 * {{key}} placeholders, and returns a NUL-terminated buffer from `arena`.
 * Returns NULL when the view cannot be read.
 */
char *lc_view_render(lc_arena *arena, const char *base_path, const char *name,
                     lc_view_var *vars, size_t n);
void  lc_view_escape(lc_sb *out, const char *s);

#endif

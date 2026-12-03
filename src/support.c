#include "lc/support.h"

#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <sys/stat.h>
#include <time.h>

/* ---- validation ------------------------------------------------------ */

typedef struct {
    const char *field;
    const char *rules;
} rule_spec;

static bool all_digits(const char *s)
{
    if (!s || !*s) return false;
    if (*s == '-' || *s == '+') s++;
    if (!*s) return false;
    for (; *s; s++) {
        if (!isdigit((unsigned char)*s)) return false;
    }
    return true;
}

static bool valid_email(const char *s)
{
    if (!s) return false;
    const char *at = strchr(s, '@');
    if (!at || at == s) return false;
    if (strchr(at + 1, '@')) return false;
    const char *dot = strrchr(at + 1, '.');
    if (!dot || dot == at + 1 || !dot[1]) return false;
    for (const char *p = s; *p; p++) {
        if (isspace((unsigned char)*p)) return false;
    }
    return true;
}

static size_t utf8_len(const char *s)
{
    /* Counts bytes; good enough for ASCII payloads and quota checks. */
    return s ? strlen(s) : 0;
}

static const char *rule_arg(const char *rule, size_t len)
{
    (void)rule;
    (void)len;
    return NULL;
}

static void add_error(lc_json *errors, const char *field, const char *msg)
{
    lc_json_key(errors, field);
    lc_json_arr(errors);
    lc_json_str(errors, msg);
    lc_json_end(errors);
}

static bool check_rules(const char *field, const char *rules,
                        lc_json_value *input, lc_json *errors, bool *present)
{
    lc_json_value *value = lc_json_get(input, field);
    *present = value && value->type != LC_JSON_NULL;

    char msg[256];
    char token[64];
    char field_label[128];
    snprintf(field_label, sizeof(field_label), "%s", field);
    for (char *p = field_label; *p; p++) {
        if (*p == '_') *p = ' ';
    }

    bool nullable = false;
    for (const char *r = rules; *r; ) {
        const char *bar = strchr(r, '|');
        size_t len = bar ? (size_t)(bar - r) : strlen(r);
        if (len >= sizeof(token)) len = sizeof(token) - 1;
        memcpy(token, r, len);
        token[len] = '\0';

        char *colon = strchr(token, ':');
        const char *arg = NULL;
        if (colon) {
            *colon = '\0';
            arg = colon + 1;
        }

        if (strcmp(token, "nullable") == 0) {
            nullable = true;
            goto next_rule;
        }
        if (!*present) {
            if (strcmp(token, "required") == 0) {
                snprintf(msg, sizeof(msg), "The %s field is required.", field_label);
                add_error(errors, field, msg);
                return false;
            }
            if (!nullable) {
                snprintf(msg, sizeof(msg), "The %s field is required.", field_label);
                add_error(errors, field, msg);
                return false;
            }
            goto next_rule;
        }
        if (nullable && value->type == LC_JSON_NULL) goto next_rule;

        if (strcmp(token, "required") == 0) {
            bool empty = (value->type == LC_JSON_STRING && value->string[0] == '\0') ||
                         (value->type == LC_JSON_ARRAY && value->count == 0);
            if (empty) {
                snprintf(msg, sizeof(msg), "The %s field is required.", field_label);
                add_error(errors, field, msg);
                return false;
            }
        } else if (strcmp(token, "string") == 0) {
            if (value->type != LC_JSON_STRING) {
                snprintf(msg, sizeof(msg), "The %s field must be a string.", field_label);
                add_error(errors, field, msg);
                return false;
            }
        } else if (strcmp(token, "integer") == 0) {
            if (value->type == LC_JSON_NUMBER) {
                if (value->number != (double)(long long)value->number) goto invalid_int;
            } else if (value->type == LC_JSON_STRING) {
                if (!all_digits(value->string)) goto invalid_int;
            } else {
invalid_int:
                snprintf(msg, sizeof(msg), "The %s field must be an integer.", field_label);
                add_error(errors, field, msg);
                return false;
            }
        } else if (strcmp(token, "numeric") == 0) {
            if (value->type != LC_JSON_NUMBER && !all_digits(value->string)) {
                snprintf(msg, sizeof(msg), "The %s field must be a number.", field_label);
                add_error(errors, field, msg);
                return false;
            }
        } else if (strcmp(token, "boolean") == 0) {
            if (value->type != LC_JSON_BOOL && value->type != LC_JSON_NUMBER) {
                snprintf(msg, sizeof(msg), "The %s field must be true or false.", field_label);
                add_error(errors, field, msg);
                return false;
            }
        } else if (strcmp(token, "email") == 0) {
            if (value->type != LC_JSON_STRING || !valid_email(value->string)) {
                snprintf(msg, sizeof(msg), "The %s field must be a valid email address.", field_label);
                add_error(errors, field, msg);
                return false;
            }
        } else if (strcmp(token, "alpha") == 0) {
            if (value->type != LC_JSON_STRING) goto invalid_alpha;
            for (const char *s = value->string; *s; s++) {
                if (!isalpha((unsigned char)*s)) goto invalid_alpha;
            }
            goto next_rule;
invalid_alpha:
            snprintf(msg, sizeof(msg), "The %s field may only contain letters.", field_label);
            add_error(errors, field, msg);
            return false;
        } else if (strcmp(token, "url") == 0) {
            if (value->type != LC_JSON_STRING ||
                (strncmp(value->string, "http://", 7) != 0 &&
                 strncmp(value->string, "https://", 8) != 0)) {
                snprintf(msg, sizeof(msg), "The %s field must be a valid URL.", field_label);
                add_error(errors, field, msg);
                return false;
            }
        } else if (strcmp(token, "min") == 0 || strcmp(token, "max") == 0 ||
                   strcmp(token, "size") == 0) {
            if (!arg) goto next_rule;
            long limit = strtol(arg, NULL, 10);
            long actual = 0;
            if (value->type == LC_JSON_STRING) actual = (long)utf8_len(value->string);
            else if (value->type == LC_JSON_ARRAY) actual = (long)value->count;
            else if (value->type == LC_JSON_NUMBER) actual = (long)value->number;
            bool bad = false;
            if (strcmp(token, "min") == 0) bad = actual < limit;
            else if (strcmp(token, "max") == 0) bad = actual > limit;
            else bad = actual != limit;
            if (bad) {
                if (strcmp(token, "min") == 0)
                    snprintf(msg, sizeof(msg), "The %s field must be at least %ld.", field_label, limit);
                else if (strcmp(token, "max") == 0)
                    snprintf(msg, sizeof(msg), "The %s field may not be greater than %ld.", field_label, limit);
                else
                    snprintf(msg, sizeof(msg), "The %s field must be exactly %ld.", field_label, limit);
                add_error(errors, field, msg);
                return false;
            }
        } else if (strcmp(token, "in") == 0) {
            if (!arg || value->type != LC_JSON_STRING) goto next_rule;
            bool found = false;
            const char *start = arg;
            while (*start) {
                const char *comma = strchr(start, ',');
                size_t n = comma ? (size_t)(comma - start) : strlen(start);
                if (strlen(value->string) == n &&
                    strncmp(value->string, start, n) == 0) {
                    found = true;
                    break;
                }
                if (!comma) break;
                start = comma + 1;
            }
            if (!found) {
                snprintf(msg, sizeof(msg), "The selected %s is invalid.", field_label);
                add_error(errors, field, msg);
                return false;
            }
        }

next_rule:
        if (!bar) break;
        r = bar + 1;
    }

    (void)rule_arg;
    return true;
}

bool lc_validate(lc_json_value *input, const char *const *rules, size_t n,
                 lc_sb *errors, lc_sb *validated_json)
{
    if (!input || input->type != LC_JSON_OBJECT) {
        lc_sb_clear(errors);
        lc_sb_puts(errors, "{\"input\":[\"The request body must be a JSON object.\"]}");
        return false;
    }

    lc_sb_clear(errors);
    lc_json ej;
    lc_json_init(&ej, errors);
    lc_json_obj(&ej);

    bool valid = true;
    lc_json vj;
    if (validated_json) {
        lc_sb_clear(validated_json);
        lc_json_init(&vj, validated_json);
        lc_json_obj(&vj);
    }

    for (size_t i = 0; i < n; i++) {
        const char *spec = rules[i];
        const char *colon = strchr(spec, ':');
        if (!colon) continue;
        char field[128];
        size_t flen = (size_t)(colon - spec);
        if (flen >= sizeof(field)) flen = sizeof(field) - 1;
        memcpy(field, spec, flen);
        field[flen] = '\0';

        bool present = false;
        if (!check_rules(field, colon + 1, input, &ej, &present)) {
            valid = false;
        }
        if (present && validated_json) {
            lc_json_key(&vj, field);
            lc_json_encode_value(validated_json, lc_json_get(input, field));
        }
    }

    lc_json_end(&ej);
    if (validated_json) lc_json_end(&vj);
    if (!valid) {
        lc_json_done(&ej);
    }
    return valid;
}

void lc_validate_abort(lc_response *res, lc_sb *errors)
{
    lc_sb payload;
    lc_sb_init(&payload, res->arena);
    lc_json j;
    lc_json_init(&j, &payload);
    lc_json_obj(&j);
    lc_json_key(&j, "message");
    lc_json_str(&j, "The given data was invalid.");
    lc_json_key(&j, "errors");
    lc_json_raw(&j, errors->data ? errors->data : "{}");
    lc_json_end(&j);
    lc_response_json(res, 422, lc_sb_cstr(&payload));
}

/* ---- logging --------------------------------------------------------- */

static lc_log_level log_level = LC_LOG_INFO;

void lc_log_set_level(lc_log_level level)
{
    log_level = level;
}

void lc_log(lc_log_level level, const char *fmt, ...)
{
    if (level < log_level) return;
    static const char *names[] = { "DEBUG", "INFO", "WARN", "ERROR" };
    char stamp[32];
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", &tm);

    flockfile(stderr);
    fprintf(stderr, "%s [%s] ", stamp, names[level]);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    funlockfile(stderr);
}

/* ---- views ----------------------------------------------------------- */

void lc_view_escape(lc_sb *out, const char *s)
{
    if (!s) return;
    for (const char *p = s; *p; p++) {
        switch (*p) {
        case '&': lc_sb_puts(out, "&amp;"); break;
        case '<': lc_sb_puts(out, "&lt;"); break;
        case '>': lc_sb_puts(out, "&gt;"); break;
        case '"': lc_sb_puts(out, "&quot;"); break;
        case '\'': lc_sb_puts(out, "&#039;"); break;
        default: lc_sb_putc(out, *p);
        }
    }
}

char *lc_view_render(lc_arena *arena, const char *base_path, const char *name,
                     lc_view_var *vars, size_t n)
{
    char path[1024];
    snprintf(path, sizeof(path), "%s/resources/views/%s.html", base_path, name);

    FILE *fp = fopen(path, "rb");
    if (!fp) return NULL;

    fseek(fp, 0, SEEK_END);
    long size = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (size < 0) {
        fclose(fp);
        return NULL;
    }
    char *src = lc_arena_alloc(arena, (size_t)size + 1);
    size_t read = fread(src, 1, (size_t)size, fp);
    src[read] = '\0';
    fclose(fp);

    lc_sb out;
    lc_sb_init(&out, arena);

    const char *cursor = src;
    while (*cursor) {
        const char *open = strstr(cursor, "{{");
        if (!open) {
            lc_sb_puts(&out, cursor);
            break;
        }
        lc_sb_putn(&out, cursor, (size_t)(open - cursor));
        const char *close = strstr(open + 2, "}}");
        if (!close) {
            lc_sb_puts(&out, open);
            break;
        }
        char key[128];
        const char *kstart = open + 2;
        const char *kend = close;
        while (kstart < kend && isspace((unsigned char)*kstart)) kstart++;
        while (kend > kstart && isspace((unsigned char)kend[-1])) kend--;
        size_t klen = (size_t)(kend - kstart);
        if (klen >= sizeof(key)) klen = sizeof(key) - 1;
        memcpy(key, kstart, klen);
        key[klen] = '\0';

        const char *value = NULL;
        bool raw = false;
        if (key[0] == '!') {
            raw = true;
            memmove(key, key + 1, strlen(key));
            lc_trim(key);
        }
        for (size_t i = 0; i < n; i++) {
            if (strcmp(vars[i].key, key) == 0) {
                value = vars[i].value;
                if (vars[i].raw) raw = true;
                break;
            }
        }
        if (value) {
            if (raw) lc_sb_puts(&out, value);
            else lc_view_escape(&out, value);
        }
        cursor = close + 2;
    }

    return lc_sb_cstr(&out);
}

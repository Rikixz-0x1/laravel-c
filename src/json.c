#include "lc/json.h"

#include <ctype.h>
#include <math.h>

/* ---- writer ---------------------------------------------------------- */

void lc_json_init(lc_json *j, lc_sb *out)
{
    memset(j, 0, sizeof(*j));
    j->out = out;
}

static void json_escape(lc_sb *out, const char *s, size_t n)
{
    lc_sb_putc(out, '"');
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        switch (c) {
        case '"':  lc_sb_puts(out, "\\\""); break;
        case '\\': lc_sb_puts(out, "\\\\"); break;
        case '\b': lc_sb_puts(out, "\\b"); break;
        case '\f': lc_sb_puts(out, "\\f"); break;
        case '\n': lc_sb_puts(out, "\\n"); break;
        case '\r': lc_sb_puts(out, "\\r"); break;
        case '\t': lc_sb_puts(out, "\\t"); break;
        default:
            if (c < 0x20) lc_sb_printf(out, "\\u%04x", c);
            else lc_sb_putc(out, (char)c);
        }
    }
    lc_sb_putc(out, '"');
}

static void before_value(lc_json *j)
{
    if (j->depth <= 0) return;
    if (j->after_key) {
        j->after_key = 0;
        return;
    }
    if (j->stack[j->depth - 1].count > 0) lc_sb_putc(j->out, ',');
    j->stack[j->depth - 1].count++;
}

lc_json *lc_json_obj(lc_json *j)
{
    before_value(j);
    lc_sb_putc(j->out, '{');
    if (j->depth < 64) {
        j->stack[j->depth].kind = '{';
        j->stack[j->depth].count = 0;
        j->depth++;
    }
    return j;
}

lc_json *lc_json_arr(lc_json *j)
{
    before_value(j);
    lc_sb_putc(j->out, '[');
    if (j->depth < 64) {
        j->stack[j->depth].kind = '[';
        j->stack[j->depth].count = 0;
        j->depth++;
    }
    return j;
}

lc_json *lc_json_end(lc_json *j)
{
    if (j->depth <= 0) return j;
    j->depth--;
    lc_sb_putc(j->out, j->stack[j->depth].kind == '{' ? '}' : ']');
    j->after_key = 0;
    return j;
}

lc_json *lc_json_key(lc_json *j, const char *key)
{
    if (j->depth <= 0) return j;
    if (j->stack[j->depth - 1].count > 0) lc_sb_putc(j->out, ',');
    json_escape(j->out, key, strlen(key));
    lc_sb_putc(j->out, ':');
    j->stack[j->depth - 1].count++;
    j->after_key = 1;
    return j;
}

lc_json *lc_json_str(lc_json *j, const char *value)
{
    before_value(j);
    if (!value) lc_sb_puts(j->out, "null");
    else json_escape(j->out, value, strlen(value));
    return j;
}

lc_json *lc_json_strn(lc_json *j, const char *value, size_t len)
{
    before_value(j);
    if (!value) lc_sb_puts(j->out, "null");
    else json_escape(j->out, value, len);
    return j;
}

lc_json *lc_json_int(lc_json *j, long long value)
{
    before_value(j);
    lc_sb_printf(j->out, "%lld", value);
    return j;
}

lc_json *lc_json_double(lc_json *j, double value)
{
    before_value(j);
    if (isnan(value) || isinf(value)) lc_sb_puts(j->out, "null");
    else lc_sb_printf(j->out, "%.17g", value);
    return j;
}

lc_json *lc_json_bool(lc_json *j, bool value)
{
    before_value(j);
    lc_sb_puts(j->out, value ? "true" : "false");
    return j;
}

lc_json *lc_json_null(lc_json *j)
{
    before_value(j);
    lc_sb_puts(j->out, "null");
    return j;
}

lc_json *lc_json_raw(lc_json *j, const char *raw)
{
    before_value(j);
    lc_sb_puts(j->out, raw ? raw : "null");
    return j;
}

lc_json *lc_json_printf(lc_json *j, const char *fmt, ...)
{
    char stackbuf[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(stackbuf, sizeof(stackbuf), fmt, ap);
    va_end(ap);
    if (n < 0) return lc_json_null(j);
    before_value(j);
    if ((size_t)n < sizeof(stackbuf)) {
        lc_sb_putn(j->out, stackbuf, (size_t)n);
    } else {
        char *big = lc_xmalloc((size_t)n + 1);
        va_start(ap, fmt);
        vsnprintf(big, (size_t)n + 1, fmt, ap);
        va_end(ap);
        lc_sb_puts(j->out, big);
        free(big);
    }
    return j;
}

const char *lc_json_done(lc_json *j)
{
    while (j->depth > 0) lc_json_end(j);
    return lc_sb_cstr(j->out);
}

/* ---- parser ---------------------------------------------------------- */

typedef struct {
    const char *s;
    size_t      len;
    size_t      pos;
    lc_arena   *arena;
    int         depth;
} json_parser;

static void jp_ws(json_parser *p)
{
    while (p->pos < p->len) {
        char c = p->s[p->pos];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') p->pos++;
        else break;
    }
}

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static char *jp_string(json_parser *p)
{
    if (p->pos >= p->len || p->s[p->pos] != '"') return NULL;
    p->pos++;

    size_t cap = 32, len = 0;
    char *buf = lc_arena_alloc(p->arena, cap);

    while (p->pos < p->len) {
        if (len + 8 >= cap) {
            size_t ncap = cap * 2;
            char *nbuf = lc_arena_alloc(p->arena, ncap);
            memcpy(nbuf, buf, len);
            buf = nbuf;
            cap = ncap;
        }

        unsigned char c = (unsigned char)p->s[p->pos++];
        if (c == '"') {
            buf[len] = '\0';
            return buf;
        }
        if (c == '\\') {
            if (p->pos >= p->len) return NULL;
            char esc = p->s[p->pos++];
            unsigned codepoint = 0;
            switch (esc) {
            case '"':  c = '"'; break;
            case '\\': c = '\\'; break;
            case '/':  c = '/'; break;
            case 'b':  c = '\b'; break;
            case 'f':  c = '\f'; break;
            case 'n':  c = '\n'; break;
            case 'r':  c = '\r'; break;
            case 't':  c = '\t'; break;
            case 'u':
                if (p->pos + 4 > p->len) return NULL;
                for (int i = 0; i < 4; i++) {
                    int v = hexval(p->s[p->pos + (size_t)i]);
                    if (v < 0) return NULL;
                    codepoint = codepoint * 16 + (unsigned)v;
                }
                p->pos += 4;
                if (codepoint < 0x80) {
                    buf[len++] = (char)codepoint;
                } else if (codepoint < 0x800) {
                    buf[len++] = (char)(0xC0 | (codepoint >> 6));
                    buf[len++] = (char)(0x80 | (codepoint & 0x3F));
                } else {
                    buf[len++] = (char)(0xE0 | (codepoint >> 12));
                    buf[len++] = (char)(0x80 | ((codepoint >> 6) & 0x3F));
                    buf[len++] = (char)(0x80 | (codepoint & 0x3F));
                }
                continue;
            default:
                return NULL;
            }
        }
        buf[len++] = (char)c;
    }
    return NULL;
}

static lc_json_value *jp_new(json_parser *p, enum lc_json_type type)
{
    lc_json_value *v = lc_arena_zalloc(p->arena, sizeof(*v));
    v->type = type;
    return v;
}

static bool jp_append(json_parser *p, lc_json_value *v, lc_json_value *item,
                      char *key)
{
    if (v->count == v->cap) {
        size_t ncap = v->cap ? v->cap * 2 : 8;
        lc_json_value **items = lc_arena_alloc(p->arena, ncap * sizeof(*items));
        char **keys = lc_arena_alloc(p->arena, ncap * sizeof(*keys));
        if (v->count) {
            memcpy(items, v->items, v->count * sizeof(*items));
            memcpy(keys, v->keys, v->count * sizeof(*keys));
        }
        v->items = items;
        v->keys = keys;
        v->cap = ncap;
    }
    v->items[v->count] = item;
    v->keys[v->count] = key;
    v->count++;
    return true;
}

static lc_json_value *jp_value(json_parser *p);

static lc_json_value *jp_object(json_parser *p)
{
    lc_json_value *v = jp_new(p, LC_JSON_OBJECT);
    p->pos++; /* '{' */
    jp_ws(p);
    if (p->pos < p->len && p->s[p->pos] == '}') {
        p->pos++;
        return v;
    }
    while (p->pos < p->len) {
        jp_ws(p);
        char *key = jp_string(p);
        if (!key) return NULL;
        jp_ws(p);
        if (p->pos >= p->len || p->s[p->pos] != ':') return NULL;
        p->pos++;
        lc_json_value *item = jp_value(p);
        if (!item) return NULL;
        jp_append(p, v, item, key);
        jp_ws(p);
        if (p->pos >= p->len) return NULL;
        if (p->s[p->pos] == ',') {
            p->pos++;
            continue;
        }
        if (p->s[p->pos] == '}') {
            p->pos++;
            return v;
        }
        return NULL;
    }
    return NULL;
}

static lc_json_value *jp_array(json_parser *p)
{
    lc_json_value *v = jp_new(p, LC_JSON_ARRAY);
    p->pos++; /* '[' */
    jp_ws(p);
    if (p->pos < p->len && p->s[p->pos] == ']') {
        p->pos++;
        return v;
    }
    while (p->pos < p->len) {
        lc_json_value *item = jp_value(p);
        if (!item) return NULL;
        jp_append(p, v, item, NULL);
        jp_ws(p);
        if (p->pos >= p->len) return NULL;
        if (p->s[p->pos] == ',') {
            p->pos++;
            continue;
        }
        if (p->s[p->pos] == ']') {
            p->pos++;
            return v;
        }
        return NULL;
    }
    return NULL;
}

static lc_json_value *jp_value(json_parser *p)
{
    if (p->depth > 64) return NULL;
    jp_ws(p);
    if (p->pos >= p->len) return NULL;

    char c = p->s[p->pos];
    if (c == '{') {
        p->depth++;
        lc_json_value *v = jp_object(p);
        p->depth--;
        return v;
    }
    if (c == '[') {
        p->depth++;
        lc_json_value *v = jp_array(p);
        p->depth--;
        return v;
    }
    if (c == '"') {
        char *s = jp_string(p);
        if (!s) return NULL;
        lc_json_value *v = jp_new(p, LC_JSON_STRING);
        v->string = s;
        return v;
    }
    if (c == 't' && p->pos + 4 <= p->len &&
        memcmp(p->s + p->pos, "true", 4) == 0) {
        p->pos += 4;
        lc_json_value *v = jp_new(p, LC_JSON_BOOL);
        v->boolean = true;
        return v;
    }
    if (c == 'f' && p->pos + 5 <= p->len &&
        memcmp(p->s + p->pos, "false", 5) == 0) {
        p->pos += 5;
        lc_json_value *v = jp_new(p, LC_JSON_BOOL);
        v->boolean = false;
        return v;
    }
    if (c == 'n' && p->pos + 4 <= p->len &&
        memcmp(p->s + p->pos, "null", 4) == 0) {
        p->pos += 4;
        return jp_new(p, LC_JSON_NULL);
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
        const char *start = p->s + p->pos;
        char *end = NULL;
        double num = strtod(start, &end);
        if (end == start) return NULL;
        p->pos += (size_t)(end - start);
        lc_json_value *v = jp_new(p, LC_JSON_NUMBER);
        v->number = num;
        return v;
    }
    return NULL;
}

lc_json_value *lc_json_parse(lc_arena *arena, const char *text, size_t len)
{
    if (!text) return NULL;
    json_parser p = { text, len, 0, arena, 0 };
    lc_json_value *v = jp_value(&p);
    if (!v) return NULL;
    jp_ws(&p);
    if (p.pos != p.len) return NULL;
    return v;
}

lc_json_value *lc_json_get(lc_json_value *obj, const char *key)
{
    if (!obj || obj->type != LC_JSON_OBJECT || !key) return NULL;
    for (size_t i = 0; i < obj->count; i++) {
        if (obj->keys[i] && strcmp(obj->keys[i], key) == 0)
            return obj->items[i];
    }
    return NULL;
}

lc_json_value *lc_json_at(lc_json_value *arr, size_t index)
{
    if (!arr || arr->type != LC_JSON_ARRAY || index >= arr->count) return NULL;
    return arr->items[index];
}

const char *lc_json_get_string(lc_json_value *obj, const char *key,
                               const char *fallback)
{
    lc_json_value *v = lc_json_get(obj, key);
    if (!v || v->type != LC_JSON_STRING) return fallback;
    return v->string;
}

long long lc_json_get_int(lc_json_value *obj, const char *key, long long fallback)
{
    lc_json_value *v = lc_json_get(obj, key);
    if (!v) return fallback;
    if (v->type == LC_JSON_NUMBER) return (long long)v->number;
    if (v->type == LC_JSON_STRING) return strtoll(v->string, NULL, 10);
    return fallback;
}

bool lc_json_get_bool(lc_json_value *obj, const char *key, bool fallback)
{
    lc_json_value *v = lc_json_get(obj, key);
    if (!v) return fallback;
    if (v->type == LC_JSON_BOOL) return v->boolean;
    if (v->type == LC_JSON_NUMBER) return v->number != 0;
    return fallback;
}

bool lc_json_is_null(lc_json_value *v)
{
    return !v || v->type == LC_JSON_NULL;
}

static void encode_value(lc_json *j, lc_json_value *v)
{
    if (!v) {
        lc_json_null(j);
        return;
    }
    switch (v->type) {
    case LC_JSON_NULL:   lc_json_null(j); break;
    case LC_JSON_BOOL:   lc_json_bool(j, v->boolean); break;
    case LC_JSON_NUMBER: lc_json_double(j, v->number); break;
    case LC_JSON_STRING: lc_json_str(j, v->string); break;
    case LC_JSON_ARRAY:
        lc_json_arr(j);
        for (size_t i = 0; i < v->count; i++) encode_value(j, v->items[i]);
        lc_json_end(j);
        break;
    case LC_JSON_OBJECT:
        lc_json_obj(j);
        for (size_t i = 0; i < v->count; i++) {
            lc_json_key(j, v->keys[i]);
            encode_value(j, v->items[i]);
        }
        lc_json_end(j);
        break;
    }
}

void lc_json_encode_value(lc_sb *out, lc_json_value *v)
{
    lc_json j;
    lc_json_init(&j, out);
    encode_value(&j, v);
}

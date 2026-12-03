#include "lc/str.h"

void lc_sb_init(lc_sb *sb, lc_arena *arena)
{
    sb->data = NULL;
    sb->len = 0;
    sb->cap = 0;
    sb->arena = arena;
}

void lc_sb_free(lc_sb *sb)
{
    if (!sb->arena && sb->data) free(sb->data);
    sb->data = NULL;
    sb->len = sb->cap = 0;
}

void lc_sb_clear(lc_sb *sb)
{
    sb->len = 0;
    if (sb->data && sb->cap) sb->data[0] = '\0';
}

void lc_sb_reserve(lc_sb *sb, size_t extra)
{
    size_t need = sb->len + extra + 1;
    if (need <= sb->cap) return;

    size_t cap = sb->cap ? sb->cap : 128;
    while (cap < need) cap *= 2;

    char *next;
    if (sb->arena) {
        next = lc_arena_alloc(sb->arena, cap);
        if (sb->data && sb->len) memcpy(next, sb->data, sb->len);
    } else {
        next = lc_xrealloc(sb->data, cap);
    }
    sb->data = next;
    sb->cap = cap;
    if (sb->len == 0) sb->data[0] = '\0';
}

void lc_sb_putc(lc_sb *sb, char c)
{
    lc_sb_reserve(sb, 1);
    sb->data[sb->len++] = c;
    sb->data[sb->len] = '\0';
}

void lc_sb_putn(lc_sb *sb, const char *s, size_t n)
{
    if (!n) return;
    lc_sb_reserve(sb, n);
    memcpy(sb->data + sb->len, s, n);
    sb->len += n;
    sb->data[sb->len] = '\0';
}

void lc_sb_puts(lc_sb *sb, const char *s)
{
    if (s) lc_sb_putn(sb, s, strlen(s));
}

void lc_sb_vprintf(lc_sb *sb, const char *fmt, va_list ap)
{
    va_list copy;
    va_copy(copy, ap);
    int n = vsnprintf(NULL, 0, fmt, copy);
    va_end(copy);
    if (n <= 0) return;
    lc_sb_reserve(sb, (size_t)n);
    vsnprintf(sb->data + sb->len, sb->cap - sb->len, fmt, ap);
    sb->len += (size_t)n;
}

void lc_sb_printf(lc_sb *sb, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    lc_sb_vprintf(sb, fmt, ap);
    va_end(ap);
}

void lc_sb_append(lc_sb *sb, const lc_sb *other)
{
    if (other && other->len) lc_sb_putn(sb, other->data, other->len);
}

char *lc_sb_cstr(lc_sb *sb)
{
    lc_sb_reserve(sb, 0);
    sb->data[sb->len] = '\0';
    return sb->data;
}

char *lc_sb_detach(lc_sb *sb)
{
    char *out = lc_sb_cstr(sb);
    if (!sb->arena) {
        sb->data = NULL;
        sb->len = sb->cap = 0;
    }
    return out;
}

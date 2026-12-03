/* Growable string builder. */
#ifndef LC_STR_H
#define LC_STR_H

#include "lc/lc.h"
#include "lc/mem.h"
#include <stdarg.h>

typedef struct {
    char     *data;
    size_t    len;
    size_t    cap;
    lc_arena *arena; /* optional: allocate buffers from an arena */
} lc_sb;

void  lc_sb_init(lc_sb *sb, lc_arena *arena);
void  lc_sb_free(lc_sb *sb);
void  lc_sb_clear(lc_sb *sb);
void  lc_sb_reserve(lc_sb *sb, size_t extra);
void  lc_sb_putc(lc_sb *sb, char c);
void  lc_sb_puts(lc_sb *sb, const char *s);
void  lc_sb_putn(lc_sb *sb, const char *s, size_t n);
void  lc_sb_printf(lc_sb *sb, const char *fmt, ...)
          __attribute__((format(printf, 2, 3)));
void  lc_sb_vprintf(lc_sb *sb, const char *fmt, va_list ap);
void  lc_sb_append(lc_sb *sb, const lc_sb *other);
char *lc_sb_cstr(lc_sb *sb);
char *lc_sb_detach(lc_sb *sb);

#endif

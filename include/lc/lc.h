/*
 * Laravel C — a small, Laravel-shaped application framework for C.
 * Common definitions shared by every module.
 */
#ifndef LC_LC_H
#define LC_LC_H

#define LC_VERSION "0.1.0"
#define LC_FRAMEWORK_NAME "Laravel C"

/* Compile-time fallback used by installed binaries to find the framework
   headers, skeleton, and static library. Overridable with LARAVELC_HOME. */
#ifndef LC_FRAMEWORK_HOME
#define LC_FRAMEWORK_HOME ""
#endif

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- memory ---------------------------------------------------------- */

void *lc_xmalloc(size_t n);
void *lc_xcalloc(size_t n, size_t size);
void *lc_xrealloc(void *p, size_t n);
char *lc_xstrdup(const char *s);
char *lc_xstrndup(const char *s, size_t n);

/* ---- misc ------------------------------------------------------------ */

void        lc_url_decode(char *s);
const char *lc_status_text(int code);
const char *lc_mime_type(const char *path);
double      lc_now_ms(void);
int64_t     lc_now_unix(void);
void        lc_rfc1123(char *buf, size_t cap, time_t t);
char       *lc_trim(char *s);
bool        lc_streq(const char *a, const char *b);
bool        lc_strcaseeq(const char *a, const char *b);
int         lc_strcasecmp_ascii(const char *a, const char *b);
size_t      lc_fmt(char *buf, size_t cap, const char *fmt, ...)
                __attribute__((format(printf, 3, 4)));

/* case-insensitive ASCII helpers used by the HTTP layer */
int lc_header_eq(const char *a, const char *b);

#ifdef __cplusplus
}
#endif

#endif /* LC_LC_H */

#include "lc/lc.h"

#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <sys/time.h>
#include <unistd.h>

void *lc_xmalloc(size_t n)
{
    void *p = malloc(n ? n : 1);
    if (!p) {
        fputs("fatal: out of memory\n", stderr);
        abort();
    }
    return p;
}

void *lc_xcalloc(size_t n, size_t size)
{
    void *p = calloc(n ? n : 1, size ? size : 1);
    if (!p) {
        fputs("fatal: out of memory\n", stderr);
        abort();
    }
    return p;
}

void *lc_xrealloc(void *p, size_t n)
{
    void *q = realloc(p, n ? n : 1);
    if (!q) {
        fputs("fatal: out of memory\n", stderr);
        abort();
    }
    return q;
}

char *lc_xstrdup(const char *s)
{
    size_t n = strlen(s);
    char  *d = lc_xmalloc(n + 1);
    memcpy(d, s, n + 1);
    return d;
}

char *lc_xstrndup(const char *s, size_t n)
{
    char *d = lc_xmalloc(n + 1);
    memcpy(d, s, n);
    d[n] = '\0';
    return d;
}

bool lc_streq(const char *a, const char *b)
{
    if (a == b) return true;
    if (!a || !b) return false;
    return strcmp(a, b) == 0;
}

int lc_strcasecmp_ascii(const char *a, const char *b)
{
    while (*a && *b) {
        int ca = tolower((unsigned char)*a);
        int cb = tolower((unsigned char)*b);
        if (ca != cb) return ca - cb;
        a++;
        b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

bool lc_strcaseeq(const char *a, const char *b)
{
    if (!a || !b) return false;
    return lc_strcasecmp_ascii(a, b) == 0;
}

int lc_header_eq(const char *a, const char *b)
{
    return lc_strcasecmp_ascii(a, b) == 0;
}

size_t lc_fmt(char *buf, size_t cap, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, cap, fmt, ap);
    va_end(ap);
    return n < 0 ? 0 : (size_t)n;
}

void lc_url_decode(char *s)
{
    char *src = s, *dst = s;
    while (*src) {
        if (*src == '%' && isxdigit((unsigned char)src[1]) &&
            isxdigit((unsigned char)src[2])) {
            char hex[3] = { src[1], src[2], 0 };
            *dst++ = (char)strtol(hex, NULL, 16);
            src += 3;
        } else if (*src == '+') {
            *dst++ = ' ';
            src++;
        } else {
            *dst++ = *src++;
        }
    }
    *dst = '\0';
}

char *lc_trim(char *s)
{
    while (*s && isspace((unsigned char)*s)) s++;
    char *end = s + strlen(s);
    while (end > s && isspace((unsigned char)end[-1])) end--;
    *end = '\0';
    return s;
}

const char *lc_status_text(int code)
{
    switch (code) {
    case 200: return "OK";
    case 201: return "Created";
    case 202: return "Accepted";
    case 204: return "No Content";
    case 301: return "Moved Permanently";
    case 302: return "Found";
    case 304: return "Not Modified";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 409: return "Conflict";
    case 413: return "Payload Too Large";
    case 422: return "Unprocessable Entity";
    case 429: return "Too Many Requests";
    case 431: return "Request Header Fields Too Large";
    case 500: return "Internal Server Error";
    case 501: return "Not Implemented";
    case 502: return "Bad Gateway";
    case 503: return "Service Unavailable";
    case 505: return "HTTP Version Not Supported";
    default:  return "OK";
    }
}

const char *lc_mime_type(const char *path)
{
    const char *dot = strrchr(path, '.');
    if (!dot) return "application/octet-stream";
    if (lc_strcaseeq(dot, ".html") || lc_strcaseeq(dot, ".htm"))
        return "text/html; charset=utf-8";
    if (lc_strcaseeq(dot, ".css")) return "text/css; charset=utf-8";
    if (lc_strcaseeq(dot, ".js"))  return "application/javascript";
    if (lc_strcaseeq(dot, ".json")) return "application/json";
    if (lc_strcaseeq(dot, ".png")) return "image/png";
    if (lc_strcaseeq(dot, ".jpg") || lc_strcaseeq(dot, ".jpeg"))
        return "image/jpeg";
    if (lc_strcaseeq(dot, ".svg")) return "image/svg+xml";
    if (lc_strcaseeq(dot, ".ico")) return "image/x-icon";
    if (lc_strcaseeq(dot, ".txt")) return "text/plain; charset=utf-8";
    return "application/octet-stream";
}

double lc_now_ms(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (double)tv.tv_sec * 1000.0 + (double)tv.tv_usec / 1000.0;
}

int64_t lc_now_unix(void)
{
    return (int64_t)time(NULL);
}

void lc_rfc1123(char *buf, size_t cap, time_t t)
{
    static const char *days[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
    static const char *mons[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                  "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    struct tm tm;
    gmtime_r(&t, &tm);
    snprintf(buf, cap, "%s, %02d %s %04d %02d:%02d:%02d GMT",
             days[tm.tm_wday], tm.tm_mday, mons[tm.tm_mon],
             tm.tm_year + 1900, tm.tm_hour, tm.tm_min, tm.tm_sec);
}

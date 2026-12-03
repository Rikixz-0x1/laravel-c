/* Bump allocator used for request-scoped memory. */
#ifndef LC_MEM_H
#define LC_MEM_H

#include "lc/lc.h"

typedef struct lc_ablock lc_ablock;

struct lc_ablock {
    lc_ablock     *next;
    size_t         cap;
    size_t         used;
    unsigned char *data;
};

typedef struct {
    lc_ablock *head;
    lc_ablock *cur;
    size_t     block_size;
} lc_arena;

lc_arena *lc_arena_new(size_t block_size);
void     *lc_arena_alloc(lc_arena *a, size_t size);
void     *lc_arena_zalloc(lc_arena *a, size_t size);
char     *lc_arena_strdup(lc_arena *a, const char *s);
char     *lc_arena_strndup(lc_arena *a, const char *s, size_t n);
void      lc_arena_reset(lc_arena *a);
void      lc_arena_free(lc_arena *a);

#endif

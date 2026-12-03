#include "lc/mem.h"

#include <stdint.h>

#define LC_ARENA_MIN_BLOCK 4096
#define LC_ARENA_ALIGN     16

static lc_ablock *arena_block_new(size_t size)
{
    lc_ablock *b = lc_xmalloc(sizeof(*b) + size + LC_ARENA_ALIGN);
    b->next = NULL;
    b->used = 0;

    unsigned char *base = (unsigned char *)(b + 1);
    uintptr_t raw = (uintptr_t)base;
    uintptr_t aligned = (raw + (LC_ARENA_ALIGN - 1)) & ~(uintptr_t)(LC_ARENA_ALIGN - 1);
    b->data = (unsigned char *)aligned;
    b->cap = size - (size_t)(b->data - base);
    return b;
}

lc_arena *lc_arena_new(size_t block_size)
{
    lc_arena *a = lc_xcalloc(1, sizeof(*a));
    a->block_size = block_size < LC_ARENA_MIN_BLOCK ? LC_ARENA_MIN_BLOCK : block_size;
    a->head = arena_block_new(a->block_size);
    a->cur = a->head;
    return a;
}

void *lc_arena_alloc(lc_arena *a, size_t size)
{
    if (size == 0) size = 1;
    size = (size + (LC_ARENA_ALIGN - 1)) & ~(size_t)(LC_ARENA_ALIGN - 1);

    for (;;) {
        if (a->cur && a->cur->used + size <= a->cur->cap) {
            void *p = a->cur->data + a->cur->used;
            a->cur->used += size;
            return p;
        }

        if (a->cur && a->cur->next) {
            a->cur = a->cur->next;
            continue;
        }

        size_t grow = a->block_size;
        if (grow < size + 256) grow = size + 256;
        lc_ablock *b = arena_block_new(grow);
        if (a->cur) {
            a->cur->next = b;
        } else {
            a->head = b;
        }
        a->cur = b;
    }
}

void *lc_arena_zalloc(lc_arena *a, size_t size)
{
    void *p = lc_arena_alloc(a, size);
    memset(p, 0, size);
    return p;
}

char *lc_arena_strdup(lc_arena *a, const char *s)
{
    if (!s) return NULL;
    size_t n = strlen(s);
    char *d = lc_arena_alloc(a, n + 1);
    memcpy(d, s, n + 1);
    return d;
}

char *lc_arena_strndup(lc_arena *a, const char *s, size_t n)
{
    char *d = lc_arena_alloc(a, n + 1);
    memcpy(d, s, n);
    d[n] = '\0';
    return d;
}

void lc_arena_reset(lc_arena *a)
{
    for (lc_ablock *b = a->head; b; b = b->next) b->used = 0;
    a->cur = a->head;
}

void lc_arena_free(lc_arena *a)
{
    if (!a) return;
    lc_ablock *b = a->head;
    while (b) {
        lc_ablock *next = b->next;
        free(b);
        b = next;
    }
    free(a);
}

#ifndef MUSIC_MEMORY_H
#define MUSIC_MEMORY_H
#include <stdlib.h>
#include <string.h>
#ifdef MUSIC_CAMERA
extern void *__mem_malloc(size_t, unsigned int, const char *, unsigned int);
extern void __mem_free(void *);
static inline void *music_calloc(size_t count, size_t size)
{
    if (size && count > (size_t)-1 / size) return 0;
    size_t bytes = count * size;
    void *ptr = __mem_malloc(bytes, 0, __FILE__, __LINE__);
    if (ptr) memset(ptr, 0, bytes);
    return ptr;
}
#define malloc(n) __mem_malloc((n), 0, __FILE__, __LINE__)
#define calloc(n, s) music_calloc((n), (s))
#define free(p) __mem_free(p)
#endif
#endif

/*
 * memcheck.c - implementation of the checked allocator (see memcheck.h).
 *
 * Each block is laid out as:  [header: magic + size][user bytes][8 guard bytes]
 * The pointer handed to the program points at the user bytes.
 */
#include <stdio.h>
#include "memcheck.h"

#undef malloc          /* inside this file we need the real functions */
#undef calloc
#undef free

#define MAGIC_ALIVE 0xA11C0DE5u
#define MAGIC_FREED 0xDEADBEEFu
#define GUARD_SIZE  8
#define GUARD_BYTE  0xAB

typedef struct {
    unsigned int magic;
    size_t size;
} BlockHeader;

static long long allocations = 0, frees = 0, live_bytes = 0, errors = 0;

void *mc_malloc(size_t size, const char *file, int line)
{
    (void)file; (void)line;
    unsigned char *raw = malloc(sizeof(BlockHeader) + size + GUARD_SIZE);
    if (raw == NULL)
        return NULL;
    BlockHeader *header = (BlockHeader *)raw;
    header->magic = MAGIC_ALIVE;
    header->size = size;
    memset(raw + sizeof(BlockHeader) + size, GUARD_BYTE, GUARD_SIZE);
    allocations++;
    live_bytes += (long long)size;
    return raw + sizeof(BlockHeader);
}

void *mc_calloc(size_t count, size_t size, const char *file, int line)
{
    void *pointer = mc_malloc(count * size, file, line);
    if (pointer != NULL)
        memset(pointer, 0, count * size);
    return pointer;
}

void mc_free(void *pointer, const char *file, int line)
{
    if (pointer == NULL)
        return;                                    /* free(NULL) is allowed */
    unsigned char *raw = (unsigned char *)pointer - sizeof(BlockHeader);
    BlockHeader *header = (BlockHeader *)raw;
    if (header->magic != MAGIC_ALIVE) {
        printf("    MEMCHECK ERROR: %s free at %s:%d\n",
               header->magic == MAGIC_FREED ? "double" : "invalid", file, line);
        errors++;
        return;
    }
    unsigned char *guard = raw + sizeof(BlockHeader) + header->size;
    for (int i = 0; i < GUARD_SIZE; i++) {
        if (guard[i] != GUARD_BYTE) {
            printf("    MEMCHECK ERROR: buffer overflow detected when freeing at %s:%d\n", file, line);
            errors++;
            break;
        }
    }
    header->magic = MAGIC_FREED;
    frees++;
    live_bytes -= (long long)header->size;
    free(raw);
}

int mc_report(void)
{
    long long leaks = allocations - frees;
    printf("memcheck: %lld allocations, %lld frees, %lld leaked blocks (%lld bytes), %lld errors\n",
           allocations, frees, leaks, live_bytes, errors);
    return (int)(leaks + errors);
}

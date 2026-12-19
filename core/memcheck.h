/*
 * memcheck.h - tiny allocation checker used ONLY by the memory-check test build
 * (build_memcheck.bat / build_memcheck.sh). Normal builds never include it.
 *
 * The build adds "-include core/memcheck.h", so every malloc/calloc/free in the
 * library is redirected to the checked versions in memcheck.c, which:
 *   - count allocations and frees (a leak = something never freed),
 *   - detect freeing a pointer twice or freeing a pointer never allocated,
 *   - put guard bytes after each block and report if they were overwritten.
 * It is a simple teaching tool, not a replacement for AddressSanitizer/Valgrind.
 */
#ifndef MEMCHECK_H
#define MEMCHECK_H

#include <stdlib.h>   /* included first, so the macros below don't rename the real prototypes */
#include <string.h>

void *mc_malloc(size_t size, const char *file, int line);
void *mc_calloc(size_t count, size_t size, const char *file, int line);
void  mc_free(void *pointer, const char *file, int line);
int   mc_report(void);   /* prints a summary, returns the number of problems found */

#define malloc(size)        mc_malloc(size, __FILE__, __LINE__)
#define calloc(count, size) mc_calloc(count, size, __FILE__, __LINE__)
#define free(pointer)       mc_free(pointer, __FILE__, __LINE__)

#endif

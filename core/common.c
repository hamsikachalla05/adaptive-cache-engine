/*
 * common.c - tiny helpers: tracing, timing, TTL check and string copies.
 */
#define _POSIX_C_SOURCE 199309L   /* needed for clock_gettime() on Linux */

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "common.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif

/*
 * Append one formatted line to the trace buffer. Policies call this to explain
 * what they did ("moved node to head", "cleared reference bit", ...).
 * Passing trace == NULL disables tracing (used during benchmarks for speed).
 */
void trace_add(char *trace, const char *format, ...)
{
    if (trace == NULL)
        return;

    size_t used = strlen(trace);
    if (used >= TRACE_LEN - 2)
        return;                                   /* buffer full: drop the line */

    va_list args;
    va_start(args, format);
    vsnprintf(trace + used, TRACE_LEN - used - 1, format, args);
    va_end(args);

    used = strlen(trace);
    trace[used] = '\n';                           /* one explanation per line */
    trace[used + 1] = '\0';
}

/* High-resolution monotonic clock, in seconds. */
double time_now(void)
{
#ifdef _WIN32
    LARGE_INTEGER frequency, counter;
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&counter);
    return (double)counter.QuadPart / (double)frequency.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
#endif
}

/* expire_at == 0 means "no TTL", so such entries never expire. */
int is_expired(double expire_at, double now)
{
    return expire_at > 0 && now >= expire_at;
}

/* Our own strdup(): allocate strlen+1 bytes and copy the text including '\0'. */
char *copy_string(const char *text)
{
    size_t length = strlen(text) + 1;
    char *copy = malloc(length);
    if (copy != NULL)
        memcpy(copy, text, length);
    return copy;
}

/* Copy a key into a MAX_KEY_LEN array, always leaving a terminating '\0'. */
void copy_key(char *dest, const char *key)
{
    strncpy(dest, key, MAX_KEY_LEN - 1);
    dest[MAX_KEY_LEN - 1] = '\0';
}

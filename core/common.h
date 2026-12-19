/*
 * common.h - constants and small helpers shared by every cache module.
 */
#ifndef COMMON_H
#define COMMON_H

#define MAX_KEY_LEN  64      /* keys are copied into fixed char arrays of this size */
#define TRACE_LEN    4096    /* size of the "what just happened" explanation buffer */

/* Every policy's get() returns one of these codes. */
#define RESULT_MISS     0
#define RESULT_HIT      1
#define RESULT_EXPIRED  2    /* key was present but its TTL had passed (counted as a miss) */

/*
 * EntryInfo is a read-only "photograph" of one cache entry. It is used for
 *  - the visualisation (Python reads an array of these through ctypes), and
 *  - migrating entries when the adaptive engine switches policy.
 * Fields that a policy does not use are left as 0.
 */
typedef struct {
    char        key[MAX_KEY_LEN];
    const char *value;        /* points into the cache; valid until the next change */
    double      expire_at;    /* absolute time in seconds, 0 = never expires */
    long long   frequency;    /* LFU: number of accesses */
    long long   last_used;    /* LFU: logical time of last access (tie-breaker) */
    int         ref_bit;      /* Second Chance: reference bit */
    int         slot;         /* LRU: position from MRU end, LFU/SC: array index */
    int         bucket;       /* hash table bucket this key lives in */
    int         in_use;       /* 0 for an empty LFU/SC slot */
    int         next_victim;  /* 1 = this entry would be evicted next (only set when full) */
} EntryInfo;

void   trace_add(char *trace, const char *format, ...);  /* append one line of explanation */
double time_now(void);                                  /* monotonic time in seconds */
int    is_expired(double expire_at, double now);        /* 1 if TTL has passed */
char  *copy_string(const char *text);                   /* malloc'd copy, caller frees */
void   copy_key(char *dest, const char *key);           /* safe copy into a key array */

#endif

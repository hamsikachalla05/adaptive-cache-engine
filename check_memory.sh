#!/bin/sh
# Memory checks on Linux: static analysis, the built-in allocation checker,
# and (if available) AddressSanitizer / Valgrind.
set -e
mkdir -p build
SOURCES="core/common.c core/hashtable.c core/lru.c core/lfu.c core/second_chance.c core/cache.c core/adaptive.c"

echo "=== 1. gcc -fanalyzer ==="
for f in $SOURCES; do gcc -std=c99 -fanalyzer -c "$f" -o build/analyzer_tmp.o; done

echo "=== 2. tests with the allocation checker ==="
gcc -std=c99 -g -DMEMCHECK -include core/memcheck.h -o build/test_memcheck core/test_cache.c core/memcheck.c $SOURCES
./build/test_memcheck

echo "=== 3. AddressSanitizer + UndefinedBehaviorSanitizer ==="
gcc -std=c99 -g -fsanitize=address,undefined -o build/test_asan core/test_cache.c $SOURCES && ./build/test_asan

if command -v valgrind >/dev/null; then
    echo "=== 4. valgrind ==="
    gcc -std=c99 -g -o build/test_valgrind core/test_cache.c $SOURCES
    valgrind --leak-check=full --error-exitcode=1 ./build/test_valgrind
fi

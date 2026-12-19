#!/bin/sh
# Build the shared library and the C test program on Linux / macOS.
# Usage:  sh build.sh
set -e
mkdir -p build
SOURCES="core/common.c core/hashtable.c core/lru.c core/lfu.c core/second_chance.c core/cache.c core/adaptive.c"
FLAGS="-O2 -std=c99 -Wall -Wextra"

gcc $FLAGS -shared -fPIC -o build/libcache_engine.so $SOURCES
gcc $FLAGS -o build/test_cache core/test_cache.c $SOURCES
echo "Built build/libcache_engine.so and build/test_cache"

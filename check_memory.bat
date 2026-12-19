@echo off
REM Memory checks that work with plain MinGW gcc (it ships no AddressSanitizer runtime):
REM  1. gcc -fanalyzer : static analysis for leaks, double free, use-after-free, NULL derefs
REM  2. test build with core\memcheck.h : counts every malloc/free, detects double/invalid
REM     frees and overwritten guard bytes, and reports leaks at the end of the tests.
if not exist build mkdir build
set SOURCES=core\common.c core\hashtable.c core\lru.c core\lfu.c core\second_chance.c core\cache.c core\adaptive.c

echo === 1. gcc -fanalyzer (static analysis) ===
type NUL > build\analyzer.txt
for %%f in (%SOURCES%) do gcc -std=c99 -fanalyzer -c %%f -o build\analyzer_tmp.o 2>>build\analyzer.txt
findstr /C:"warning" build\analyzer.txt >NUL && (type build\analyzer.txt & echo Analyzer reported warnings) || echo No analyzer warnings

echo === 2. tests with the allocation checker ===
gcc -std=c99 -g -DMEMCHECK -include core\memcheck.h -o build\test_memcheck.exe core\test_cache.c core\memcheck.c %SOURCES% || exit /b 1
build\test_memcheck.exe

@echo off
REM Build the shared library and the C test program on Windows (MinGW-w64 / MSYS2 gcc).
REM Usage:  build.bat        (gcc must be on PATH, e.g. C:\msys64\ucrt64\bin)
if not exist build mkdir build
set SOURCES=core\common.c core\hashtable.c core\lru.c core\lfu.c core\second_chance.c core\cache.c core\adaptive.c
set FLAGS=-O2 -std=c99 -Wall -Wextra

gcc %FLAGS% -shared -static-libgcc -o build\cache_engine.dll %SOURCES% || exit /b 1
gcc %FLAGS% -o build\test_cache.exe core\test_cache.c %SOURCES% || exit /b 1
echo Built build\cache_engine.dll and build\test_cache.exe

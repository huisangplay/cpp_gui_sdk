@echo off
REM ============================================================================
REM  build_min_header.bat -- write the comment-free copy of gui.hpp.
REM
REM  gui.hpp carries a lot of prose: the reasoning behind each fix, the Win32
REM  behaviour that was measured, the alternatives that were rejected. That
REM  prose belongs in the repository, but not in a header that only gets
REM  compiled.
REM
REM  This script produces `gui_min.hpp`: the same declarations, the same
REM  behaviour, with every comment and every blank line removed. It is a
REM  drop-in replacement for gui.hpp.
REM
REM  The stripper TOKENIZES the source, so it knows the difference between a
REM  comment and a "//" inside a string literal, a "/" inside a division, or a
REM  "/*" inside a raw string. The preprocessor directives are copied
REM  verbatim, because the preprocessor does not understand "//" and an
REM  "#if"/"#endif" block has to keep its nesting.
REM
REM  Usage:
REM      build_min_header.bat           write gui_min.hpp
REM      build_min_header.bat out.hpp   write a differently-named copy
REM ============================================================================

setlocal
cd /d "%~dp0"

set "OUT=%~1"
if "%OUT%"=="" set "OUT=gui_min.hpp"

if not exist "tools\strip_comments.exe" (
    echo Building tools\strip_comments.exe ...
    g++ -std=c++20 -O1 -Wall -Wextra tools\strip_comments.cpp -o tools\strip_comments.exe
    if errorlevel 1 (
        echo ERROR: could not build tools\strip_comments.exe.
        exit /b 1
    )
)

tools\strip_comments.exe gui.hpp "%OUT%"
if errorlevel 1 (
    echo ERROR: the stripper failed.
    exit /b 1
)

REM Prove the result still compiles. A stripped header that does not build
REM is worse than no stripped header at all, so this is not optional.
echo.
echo Checking that the stripped header compiles ...
g++ -std=c++20 -fsyntax-only -I. -x c++ "%OUT%"
if errorlevel 1 (
    echo ERROR: the stripped header does not compile.
    exit /b 1
)

echo.
echo Wrote %OUT% -- it compiles.
exit /b 0

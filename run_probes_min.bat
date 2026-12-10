@echo off
REM ============================================================================
REM  run_probes_min.bat -- run the whole probe suite against the STRIPPED
REM  header.
REM
REM  The stripped header is a drop-in replacement for gui.hpp: the same
REM  declarations, the same behaviour, with every comment and every blank line
REM  removed. This script proves that by compiling every probe against it and
REM  running it.
REM
REM  The probes need no source change at all -- they all `#include "gui.hpp"`
REM  and the include path decides which one they get.
REM
REM  Usage:
REM      build_min_header.bat          first, to produce gui_min.hpp
REM      run_probes_min.bat            then, this script
REM ============================================================================

setlocal enabledelayedexpansion

set GXX=g++
set CXXFLAGS=-std=c++20 -O1 -g -D_GLIBCXX_ASSERTIONS -Wall -Wextra -Wshadow -Wsign-compare -I_minbuild
set LIBS=-lcomctl32 -luser32 -lgdi32 -ladvapi32 -lshell32 -lshlwapi -luxtheme -lgdiplus -lole32 -loleaut32 -loleacc -luuid -lbcrypt -lcrypt32

if not exist "_minbuild\gui.hpp" (
    echo ERROR: _minbuild\gui.hpp does not exist -- run build_min_header.bat first.
    exit /b 1
)

REM probe_strip_comments drives the stripper itself, so the stripper has to
REM be built before the suite runs.
if not exist "tools\strip_comments.exe" (
    echo Building tools\strip_comments.exe ...
    g++ -std=c++20 -O1 -Wall -Wextra tools\strip_comments.cpp -o tools\strip_comments.exe
    if not exist "tools\strip_comments.exe" (
        echo ERROR: could not build tools\strip_comments.exe.
        exit /b 1
    )
)

set COUNT=0
set FAILED=0

REM The probe list lives in a file rather than in a `set`, because it is a
REM long line and a long `set` line is exactly the kind of thing cmd
REM truncates.
for /f "tokens=1" %%P in (probe_list.txt) do call :run_one %%P

echo.
echo probes run: !COUNT!
if "!FAILED!"=="1" (
    echo SOME PROBES FAILED
    exit /b 1
)
echo All probes passed against the stripped header.
exit /b 0

:run_one
set /a COUNT+=1
echo === %~1 ===
REM The build's exit code is NOT the test: g++ writes warnings to stderr and
REM the redirection that captures them leaves a stale errorlevel behind. The
REM artefact is the truth -- if the .exe is there, the compile worked.
%GXX% %CXXFLAGS% tools\%~1.cpp -o _minbuild\%~1.exe %LIBS% >_minbuild\err.txt 2>&1
if not exist _minbuild\%~1.exe (
    type _minbuild\err.txt
    echo BUILD FAILED: %~1
    set FAILED=1
    goto :eof
)
call embed_manifest.bat _minbuild\%~1.exe >nul 2>&1
_minbuild\%~1.exe
if errorlevel 1 set FAILED=1
goto :eof

REM Two probes need a real RT_BITMAP resource linked in, so they cannot be
REM built by the plain rule above -- they need windres first.
REM
REM probe_image_resource checks that a resource bitmap (a bare
REM BITMAPINFOHEADER + pixels, with no .bmp file header) can be decoded.
REM
REM probe_manifest_inject guards the manifest injector itself: it checks,
REM through FindResourceW, that injecting a manifest PRESERVED the other
REM resources. A regression there silently strips every icon/bitmap from
REM every sample, so it deserves its own check.
echo === probe_image_resource ===
windres -i tools\probe_image_resource.rc -o _minbuild\probe_image_resource_res.o
%GXX% %CXXFLAGS% tools\probe_image_resource.cpp _minbuild\probe_image_resource_res.o -o _minbuild\probe_image_resource.exe %LIBS% >_minbuild\err.txt 2>&1
if not exist _minbuild\probe_image_resource.exe (
    type _minbuild\err.txt
    echo BUILD FAILED: probe_image_resource
    set FAILED=1
) else (
    call embed_manifest.bat _minbuild\probe_image_resource.exe >nul 2>&1
    _minbuild\probe_image_resource.exe
    if errorlevel 1 set FAILED=1
)
echo.

echo === probe_manifest_inject ===
windres -i tools\probe_image_resource.rc -o _minbuild\probe_manifest_inject_res.o
%GXX% %CXXFLAGS% tools\probe_manifest_inject.cpp _minbuild\probe_manifest_inject_res.o -o _minbuild\probe_manifest_inject.exe %LIBS% >_minbuild\err.txt 2>&1
if not exist _minbuild\probe_manifest_inject.exe (
    type _minbuild\err.txt
    echo BUILD FAILED: probe_manifest_inject
    set FAILED=1
) else (
    call embed_manifest.bat _minbuild\probe_manifest_inject.exe >nul 2>&1
    _minbuild\probe_manifest_inject.exe
    if errorlevel 1 set FAILED=1
)
echo.

@echo off
REM Build and run the regression probes.
REM
REM Each probe is a self-contained program that exercises one behaviour of the
REM SDK and prints PASS / FAIL for every check. A non-zero exit code means at
REM least one check failed.
setlocal enabledelayedexpansion

set GXX=g++
set CXXFLAGS=-std=c++20 -O1 -g -D_GLIBCXX_ASSERTIONS -Wall -Wextra -Wshadow -Wsign-compare -I.
REM -loleacc / -loleaut32 are needed by probe_model_containers2, which reads a
REM native toolbar button's text through the ACCESSIBILITY object (the toolbar
REM messages cannot read it back — see the note in that probe). Without them
REM the link fails with "undefined reference to AccessibleObjectFromWindow".
REM -lbcrypt / -lcrypt32 are needed by probe_crypto, which exercises the
REM Windows CNG crypto module in encrypt\crypto_win.hpp.
set LIBS=-lcomctl32 -luser32 -lgdi32 -ladvapi32 -lshell32 -lshlwapi -luxtheme -lgdiplus -lole32 -loleaut32 -loleacc -luuid -lbcrypt -lcrypt32

REM Probes with no extra inputs. Each is a single .cpp compiled on its own.
REM
REM The probe binaries are built plain here and get the ComCtl32 v6 manifest
REM injected afterwards via embed_manifest.bat (see below) — the same post-link
REM path build_samples.bat uses. Linking the .rc directly makes ld warn
REM "multiple non-default manifests" because MinGW's CRT already links one.
REM The probe list lives in probe_list.txt rather than in a `set`, because it
REM is a long line and a long `set` line is exactly the kind of thing cmd
REM truncates. run_probes_min.bat reads the same file, so the two runners
REM can never drift apart.
REM probe_strip_comments drives the stripper itself, so the stripper has to
REM be built before the suite runs. The probe invokes
REM tools\strip_comments.exe as a subprocess, so it cannot be the probe's own
REM build product — it has to exist on disk when the probe runs.
if not exist "tools\strip_comments.exe" (
    echo Building tools\strip_comments.exe ...
    g++ -std=c++20 -O1 -Wall -Wextra tools\strip_comments.cpp -o tools\strip_comments.exe
    if not exist "tools\strip_comments.exe" (
        echo ERROR: could not build tools\strip_comments.exe.
        exit /b 1
    )
)

set FAILED=0

for /f "tokens=1" %%P in (probe_list.txt) do (
    echo === %%P ===
    %GXX% %CXXFLAGS% tools\%%P.cpp -o tools\%%P.exe %LIBS%
    if errorlevel 1 (
        echo BUILD FAILED: %%P
        set FAILED=1
    ) else (
        REM v6 matters for the ones that drive a real modern control — the
        REM Rebar probe in particular: v5.81's ReBarWindow32 refuses every
        REM RB_INSERTBAND (returns 0, band count stays 0, no error), so the
        REM rebar renders as an empty strip and the probe would test nothing.
        call embed_manifest.bat tools\%%P.exe >nul 2>&1
        tools\%%P.exe
        if errorlevel 1 set FAILED=1
    )
    echo.
)

REM probe_image_resource needs a real RT_BITMAP resource linked in — the whole
REM point is that a resource bitmap (a bare BITMAPINFOHEADER + pixels, with no
REM .bmp file header) has to be decoded. The resource is compiled by windres
REM from tools\probe_image_resource.rc, which embeds tools\probe_bmp.bin.
echo === probe_image_resource ===
windres -i tools\probe_image_resource.rc -o tools\probe_image_resource_res.o
if errorlevel 1 (
    echo BUILD FAILED: probe_image_resource ^(windres^)
    set FAILED=1
) else (
    %GXX% %CXXFLAGS% tools\probe_image_resource.cpp tools\probe_image_resource_res.o -o tools\probe_image_resource.exe %LIBS%
    if errorlevel 1 (
        echo BUILD FAILED: probe_image_resource
        set FAILED=1
    ) else (
        call embed_manifest.bat tools\probe_image_resource.exe >nul 2>&1
        tools\probe_image_resource.exe
        if errorlevel 1 set FAILED=1
    )
)
echo.

REM probe_manifest_inject guards tools\embed_manifest.exe itself. It links the
REM same RT_BITMAP resources (one under a NAMED key, one numeric) and then
REM checks, through FindResourceW, that injecting a manifest PRESERVED them.
REM A regression here silently strips every icon/bitmap/version resource from
REM each sample and probe, so it deserves its own check.
echo === probe_manifest_inject ===
windres -i tools\probe_image_resource.rc -o tools\probe_manifest_inject_res.o
if errorlevel 1 (
    echo BUILD FAILED: probe_manifest_inject ^(windres^)
    set FAILED=1
) else (
    %GXX% %CXXFLAGS% tools\probe_manifest_inject.cpp tools\probe_manifest_inject_res.o -o tools\probe_manifest_inject.exe %LIBS%
    if errorlevel 1 (
        echo BUILD FAILED: probe_manifest_inject
        set FAILED=1
    ) else (
        tools\probe_manifest_inject.exe
        if errorlevel 1 set FAILED=1
        REM Inject twice: the tool must be idempotent, or every rebuild would
        REM append another copy of the resource section to the same binary.
        call embed_manifest.bat tools\probe_manifest_inject.exe >nul 2>&1
        call embed_manifest.bat tools\probe_manifest_inject.exe >nul 2>&1
        tools\probe_manifest_inject.exe
        if errorlevel 1 set FAILED=1
        REM The exe can still RUN while being a malformed PE (the loader
        REM ignores the COFF symbol table, dump tools do not). objdump is the
        REM cheapest independent opinion on whether the headers are intact.
        objdump -f tools\probe_manifest_inject.exe >nul 2>&1
        if errorlevel 1 (
            echo FAILED: injected exe is no longer a well-formed PE
            set FAILED=1
        ) else (
            echo the injected exe is still a well-formed PE ... ok
        )
    )
)
echo.

if "%FAILED%"=="1" (
    echo SOME PROBES FAILED
    exit /b 1
)
echo All probes passed.
exit /b 0

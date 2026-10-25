@echo off
rem ============================================================================
rem  embed_manifest.bat -- embed the application manifest into a Win32 EXE
rem
rem  Two ways to get the manifest into a binary:
rem
rem    1. POST-LINK (this script) -- take an exe that is already built and
rem       inject gui.manifest into its resource section:
rem
rem           embed_manifest.bat myapp.exe
rem           embed_manifest.bat myapp.exe path\to\gui.manifest
rem
rem       The manifest lands at resource id 1 (CREATEPROCESS_MANIFEST_RESOURCE_ID),
rem       replacing the placeholder manifest that MinGW's CRT links in by
rem       default. Everything else in the resource section -- icons, version
rem       info, string tables -- is preserved.
rem
rem    2. AT LINK TIME (simpler, recommended for a normal build) -- compile
rem       gui.rc with windres and pass the resulting object to the linker:
rem
rem           windres -i gui.rc -o gui_res.o
rem           g++ ... gui_res.o -o myapp.exe
rem
rem  WHAT THE MANIFEST IS FOR
rem  ------------------------
rem  The manifest declares a dependency on ComCtl32 v6. Without it the
rem  Windows loader binds comctl32.dll to v5.81 and the process gets:
rem
rem    * flat grey Win95-era visuals instead of the modern Windows look
rem    * NO SysIPAddress32 (IpAddress), NO SysLink (Label link),
rem      NO SysPager (Pager) -- those classes do not exist in v5
rem
rem  The manifest also declares Per-Monitor-V2 DPI awareness, so the process
rem  is DPI-correct from launch instead of relying on a runtime API call.
rem
rem  TOOLING
rem  -------
rem  The Windows SDK's mt.exe is not part of a MinGW-w64 toolchain and GNU
rem  objcopy cannot rewrite a PE resource directory (it copies sections
rem  verbatim, but the directory holds offsets that must be recomputed when
rem  the section grows). So tools\embed_manifest.exe does the work: it
rem  parses the PE image, rebuilds the resource tree and appends the new
rem  .rsrc section.
rem
rem  This script builds that tool on demand if it is missing.
rem ============================================================================

setlocal enabledelayedexpansion
cd /d "%~dp0"

set "EXE=%~1"
if "%EXE%"=="" (
    echo Usage: embed_manifest.bat ^<exe^> [manifest.xml]
    echo.
    echo   Embeds the application manifest into the exe's resource section so
    echo   the process uses the modern common controls ^(ComCtl32 v6^).
    echo.
    echo   Example: embed_manifest.bat samples\01_basic_inputs.exe
    exit /b 2
)

set "MANIFEST=%~2"
if "%MANIFEST%"=="" set "MANIFEST=gui.manifest"

if not exist "%EXE%" (
    echo ERROR: '%EXE%' does not exist.
    exit /b 1
)
if not exist "%MANIFEST%" (
    echo ERROR: manifest '%MANIFEST%' does not exist.
    exit /b 1
)

rem -- make sure the injector exists -----------------------------------------
set "TOOL=tools\embed_manifest.exe"
if not exist "%TOOL%" (
    echo Building the manifest injector...
    g++ -std=c++20 -O2 -I. tools\embed_manifest.cpp -o "%TOOL%"
    if errorlevel 1 (
        echo ERROR: could not build the injector.
        echo        Install MinGW-w64 g++ or pre-build tools\embed_manifest.exe.
        exit /b 1
    )
)

rem -- back up the exe -------------------------------------------------------
rem The injector rewrites the file in place, so keep a copy: a failed
rem injection would otherwise leave a corrupt binary with no way back.
if exist "%EXE%.premanifest" del /q "%EXE%.premanifest"
copy /y "%EXE%" "%EXE%.premanifest" >nul

rem -- inject ----------------------------------------------------------------
"%TOOL%" "%EXE%" "%MANIFEST%"
if errorlevel 1 (
    echo ERROR: injection failed - restoring the original.
    copy /y "%EXE%.premanifest" "%EXE%" >nul
    del /q "%EXE%.premanifest"
    exit /b 1
)

del /q "%EXE%.premanifest"
echo Done: %EXE% now carries %MANIFEST%
exit /b 0

@echo off
rem ============================================================================
rem  build_samples.bat -- compile the sample programs into EXEs.
rem
rem  Every sample is a standalone Win32 GUI application. It is linked against
rem  the SDK's headers and then gets gui.manifest embedded into its resource
rem  section, which is what makes the process use the MODERN common controls
rem  (ComCtl32 v6) and Per-Monitor-V2 DPI awareness.
rem
rem  WHY THE MANIFEST IS INJECTED AFTER THE LINK
rem  -------------------------------------------
rem  MinGW's CRT already links a manifest of its own (the longPathAware
rem  one). Linking gui.rc into the same image makes the linker complain
rem  "multiple non-default manifests" and the outcome depends on which one
rem  wins. Injecting after the link is unambiguous: the injector REPLACES the
rem  RT_MANIFEST resource (id 1, CREATEPROCESS_MANIFEST_RESOURCE_ID) with
rem  ours, so the loader can only ever find one manifest.
rem
rem  Usage:
rem      build_samples.bat            build every sample
rem      build_samples.bat 01         build only the samples whose name starts
rem                                    with "01"
rem ============================================================================

setlocal enabledelayedexpansion
cd /d "%~dp0"

set "FILTER=%~1"

if not exist "samples" (
    echo ERROR: the samples\ directory does not exist.
    exit /b 1
)

set "BUILT=0"
set "FAILED=0"

for %%F in ("samples\*.cpp") do (
    set "SRC=%%~fF"
    set "NAME=%%~nF"
    if "%FILTER%"=="" (
        call :build "!SRC!" "!NAME!"
        if errorlevel 1 set "FAILED=1"
    ) else (
        echo !NAME! | findstr /b /i /c:"%FILTER%" >nul
        if not errorlevel 1 (
            call :build "!SRC!" "!NAME!"
            if errorlevel 1 set "FAILED=1"
        )
    )
)

if "!FAILED!"=="1" (
    echo.
    echo ERROR: one or more samples failed to build.
    exit /b 1
)

if "!BUILT!"=="0" (
    echo.
    echo ERROR: no sample was built.
    exit /b 1
)

echo.
echo All done. The sample executables are in the samples\ directory.
exit /b 0

rem ============================================================================
rem  :build  %1 = full source path, %2 = output base name
rem ============================================================================
:build
echo.
echo --- Building %~2 ...
g++ -std=c++20 -O2 -Wall -Wextra -Wshadow -Wsign-compare -municode -mwindows ^
    -I. "%~1" -o "samples\%~2.exe" ^
    -lcomctl32 -luser32 -lgdi32 -ladvapi32 -lshell32 -lshlwapi -luxtheme ^
    -lgdiplus -lole32 -luuid
if errorlevel 1 (
    echo ERROR: %~2 failed to compile.
    exit /b 1
)

rem -- embed the manifest (ComCtl32 v6 + Per-Monitor-V2 DPI) -------------------
call embed_manifest.bat "samples\%~2.exe"
if errorlevel 1 (
    echo ERROR: could not embed the manifest into %~2.exe.
    exit /b 1
)

rem -- verify the manifest landed where the loader will look for it -----------
if exist "tools\check_manifest.exe" (
    tools\check_manifest.exe "samples\%~2.exe" >nul
    if errorlevel 1 (
        echo ERROR: %~2.exe does not carry the expected manifest.
        exit /b 1
    )
)

echo OK: samples\%~2.exe
set "BUILT=1"
exit /b 0

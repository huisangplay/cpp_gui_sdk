@echo off
rem ============================================================================
rem  build_crypto_tool.bat -- build the crypto tool.
rem
rem  The tool is a GUI application (a Win32 window with the SDK's widgets), so
rem  it links the same libraries the samples do, plus the two the crypto
rem  module needs:
rem
rem      -lbcrypt   Windows CNG (BCryptGenRandom, AES, PBKDF2)
rem      -lcrypt32  DPAPI (CryptProtectData)
rem
rem  The manifest is injected after the link, the same way the samples do it.
rem
rem  The executable lands next to the source, in encrypt\crypto_tool.exe.
rem ============================================================================

setlocal enabledelayedexpansion
cd /d "%~dp0"

echo.
echo --- Building encrypt\crypto_tool.exe ...

g++ -std=c++20 -O2 -Wall -Wextra -Wshadow -Wsign-compare -municode -mwindows ^
    -I. encrypt\crypto_tool.cpp -o encrypt\crypto_tool.exe ^
    -lcomctl32 -luser32 -lgdi32 -ladvapi32 -lshell32 -lshlwapi -luxtheme ^
    -lgdiplus -lole32 -luuid -lbcrypt -lcrypt32
if errorlevel 1 (
    echo ERROR: the build failed.
    exit /b 1
)

call embed_manifest.bat encrypt\crypto_tool.exe
if errorlevel 1 (
    echo ERROR: could not embed the manifest.
    exit /b 1
)

if exist "tools\check_manifest.exe" (
    tools\check_manifest.exe "encrypt\crypto_tool.exe" >nul
    if errorlevel 1 (
        echo ERROR: encrypt\crypto_tool.exe does not carry the expected manifest.
        exit /b 1
    )
)

echo OK: encrypt\crypto_tool.exe
exit /b 0

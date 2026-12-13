@echo off
REM Build and run ONE probe, with the same flags run_probes.bat uses.
REM Usage: build_one.bat <probe_name>
setlocal
set GXX=g++
set CXXFLAGS=-std=c++20 -O1 -g -D_GLIBCXX_ASSERTIONS -Wall -Wextra -Wshadow -Wsign-compare -I.
set LIBS=-lcomctl32 -luser32 -lgdi32 -ladvapi32 -lshell32 -lshlwapi -luxtheme -lgdiplus -lole32 -loleaut32 -loleacc -luuid -lbcrypt -lcrypt32
%GXX% %CXXFLAGS% tools\%1.cpp -o tools\%1.exe %LIBS%
if errorlevel 1 (
    echo BUILD FAILED: %1
    exit /b 1
)
call embed_manifest.bat tools\%1.exe >nul 2>&1
tools\%1.exe
exit /b %errorlevel%

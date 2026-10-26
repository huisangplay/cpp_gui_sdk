@echo off
REM Build and run the regression probes.
REM
REM Each probe is a self-contained program that exercises one behaviour of the
REM SDK and prints PASS / FAIL for every check. A non-zero exit code means at
REM least one check failed.
setlocal enabledelayedexpansion

set GXX=g++
set CXXFLAGS=-std=c++20 -O1 -g -D_GLIBCXX_ASSERTIONS -Wall -Wextra -Wshadow -Wsign-compare -I.
set LIBS=-lcomctl32 -luser32 -lgdi32 -ladvapi32 -lshell32 -lshlwapi -luxtheme -lgdiplus -lole32 -luuid

set PROBES=probe_observable probe_observable_copy probe_observable_unbind probe_watch_uaf probe_signal probe_clickevent probe_grid_bounds probe_grid_arrange probe_listview_sort probe_treeview_remove probe_treeview_add probe_menubar probe_menubar_ids probe_tabcontrol_remove probe_insert_selection probe_selection_api
set FAILED=0

for %%P in (%PROBES%) do (
    echo === %%P ===
    %GXX% %CXXFLAGS% tools\%%P.cpp -o tools\%%P.exe %LIBS%
    if errorlevel 1 (
        echo BUILD FAILED: %%P
        set FAILED=1
    ) else (
        tools\%%P.exe
        if errorlevel 1 set FAILED=1
    )
    echo.
)

if "%FAILED%"=="1" (
    echo SOME PROBES FAILED
    exit /b 1
)
echo All probes passed.
exit /b 0

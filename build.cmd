@echo off
cd /d "%~dp0"
if not exist build mkdir build
if "%CC%"=="" (
    where gcc >nul 2>nul && set CC=gcc
)
if "%CC%"=="" (
    echo MinGW-w64 GCC is required for native asset builds. 1>&2
    exit /b 1
)
where make >nul 2>nul
if errorlevel 1 (
    echo GNU Make is required for native asset builds. 1>&2
    exit /b 1
)
"%CC%" -std=c11 -O2 -Wall -Wextra -Werror tools\portable\harness.c -o build\harness.exe
if errorlevel 1 exit /b 1
build\harness.exe %*

@echo off
REM Builds Hermes Console with TDM-GCC. Unity build: main.c pulls in everything.
setlocal

set CC=gcc
set OUT=HermesConsole.exe

REM WINVER/_WIN32_WINNT 0x0600 exposes AlphaBlend + FR_PRIVATE in TDM-GCC's
REM older headers. -mwindows makes it a GUI app (no console window).
%CC% -std=gnu99 -O2 -Wall ^
  -DWINVER=0x0600 -D_WIN32_WINNT=0x0600 ^
  -o %OUT% src\main.c ^
  -mwindows -lgdi32 -luser32 -lmsimg32 -lcomdlg32

if errorlevel 1 (
  echo.
  echo BUILD FAILED
  exit /b 1
)

echo.
echo Built %OUT%
endlocal

@echo off
rem Sets up this checkout from your own Skate 3 files: put your ISO, the TU3 title update and any DLC in
rem "skate 3 files" (see its README.md), then run this. It checks the files, takes them out of their containers
rem unchanged, fetches the pinned tools, then builds and tests the game. research/DEV_SETUP.md
setlocal
cd /d "%~dp0"
set "PY=python"
where py >nul 2>nul
if not errorlevel 1 set "PY=py -3"
%PY% -B tools\setup\setup.py %*
set CODE=%ERRORLEVEL%
if not "%SKATE3_SETUP_NO_PAUSE%"=="1" pause
exit /b %CODE%

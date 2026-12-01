@echo off
rem The native startup screens (ESRB / EA-Black Box / press start). Its saves go to local\ (research/DEV_SETUP.md); the
rem intro movies play through ffmpeg.exe on PATH.
setlocal
pushd "%~dp0"
set "STARTUP_EXE=build\game\viewer\Release\skate3_startup_viewer.exe"
if not exist "%STARTUP_EXE%" set "STARTUP_EXE=build-vulkan-debug\viewer\Release\skate3_startup_viewer.exe"
set "STARTUP_LOCAL=%~dp0local"
if not exist "%STARTUP_EXE%" (
  echo Startup viewer is not built. Run BUILD_VIEWER.cmd first.
  pause
  popd
  exit /b 1
)
"%STARTUP_EXE%" --volume 1.0 --profile-save "%STARTUP_LOCAL%\startup-profile-data.chunk" --settings-save "%STARTUP_LOCAL%\startup-profile-settings.chunk" --team-save "%STARTUP_LOCAL%\startup-team-identity.chunk" --career-progress-save "%STARTUP_LOCAL%\startup-career-progress.s3host" %*
set "STARTUP_EXIT=%ERRORLEVEL%"
if not "%STARTUP_EXIT%"=="0" pause
popd
exit /b %STARTUP_EXIT%

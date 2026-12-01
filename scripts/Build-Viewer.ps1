# BUILD_VIEWER.cmd: configure, build and test the game with the CMake "game" preset (CMakePresets.json, build/game).
# Your Skate 3 files must be set up first (SETUP.cmd, research/DEV_SETUP.md); the build makes the TU3 code, the native shaders
# and the tests' retail cache from them.
$ErrorActionPreference='Stop'
$projectRoot=(Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
$cmakeCommand=Get-Command cmake -ErrorAction SilentlyContinue
if($cmakeCommand){$cmakeExe=$cmakeCommand.Source}
else{
    $vswhere=Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
    if(-not(Test-Path -LiteralPath $vswhere)){throw 'CMake not on PATH and Visual Studio locator is unavailable.'}
    $cmakeExe=& $vswhere -latest -products * -find 'Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe' | Select-Object -First 1
}
if(-not $cmakeExe){throw 'Install CMake or Visual Studio CMake tools.'}
$ctestExe=Join-Path (Split-Path $cmakeExe) 'ctest.exe'
Push-Location -LiteralPath $projectRoot
try{
    & $cmakeExe --preset game
    if($LASTEXITCODE -ne 0){exit $LASTEXITCODE}
    & $cmakeExe --build --preset game
    if($LASTEXITCODE -ne 0){exit $LASTEXITCODE}
    & $ctestExe --preset game
    exit $LASTEXITCODE
}finally{Pop-Location}

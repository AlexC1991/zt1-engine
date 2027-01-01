@echo off
rem ZT1 Launcher (launcher-app/), from the source. It runs on the Lab's own
rem Electron when that's here, so there's only one to install
set "E=%~dp0node_modules\electron\dist\electron.exe"
if not exist "%E%" set "E=%~dp0..\lab-app\node_modules\electron\dist\electron.exe"
if not exist "%E%" (
  echo Installing the app's packages, once...
  pushd "%~dp0"
  call npm install
  popd
  set "E=%~dp0node_modules\electron\dist\electron.exe"
)
start "" "%E%" "%~dp0." %*

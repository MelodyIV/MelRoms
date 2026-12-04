@echo off
set "MSYS_ROOT=C:\msys64"
set "MSYSTEM=UCRT64"
set "CHERE_INVOKING=1"
set "PROJ=%~dp0"
set "PROJ=%PROJ:\=/%"
set "DRIVE=%PROJ:~0,1%"
set "PROJ=/%DRIVE%/%PROJ:~3%"
set "PROJ=%PROJ:~0,-1%"

"%MSYS_ROOT%\usr\bin\bash.exe" -lc "cd '%PROJ%' && ./build.sh MelRomsInstaller.exe --install-folder=MelRoms-Player --shortcut-name=MelRoms-Player"
@echo off
rem QianQie - web version launcher (serves http://127.0.0.1:8788)
cd /d "%~dp0"
if not exist "bin\qianqie.exe" (
  echo [QianQie] first run, building... please wait
  powershell -NoProfile -ExecutionPolicy Bypass -File "build.ps1"
  if not exist "bin\qianqie.exe" (
    echo [QianQie] build failed. see messages above.
    pause
    exit /b 1
  )
)
start "" http://127.0.0.1:8788
"bin\qianqie.exe" serve

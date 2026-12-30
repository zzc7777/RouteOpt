@echo off
setlocal
chcp 65001 >nul
powershell.exe -NoProfile -File "%~dp0night.ps1" -Action Status -Batch n20261229
pause

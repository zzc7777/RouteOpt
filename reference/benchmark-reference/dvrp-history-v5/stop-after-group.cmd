@echo off
setlocal
powershell.exe -NoProfile -File "%~dp0night.ps1" -Action Stop -Batch n20261229
if errorlevel 1 goto problem
echo Stop requested. The current comparison will finish first.
echo The next start will reuse all completed runs.
pause
exit /b 0
:problem
echo Please check the batch status and the error above.
pause
exit /b 1

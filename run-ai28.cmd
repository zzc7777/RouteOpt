@echo off
setlocal
pushd "%~dp0" || exit /b 1
set "entry=validate28.py"
if /I "%~1"=="night" set "entry=night28.py"
if /I "%~1"=="night-plan" set "entry=night28.py"
if /I "%~1"=="night-verify" set "entry=night28.py"
if /I "%~1"=="status" set "entry=night28.py"
python -B -u -X utf8 "reference\benchmark-reference\dvrp-history-v11\%entry%" %*
set "ai28result=%errorlevel%"
popd
exit /b %ai28result%

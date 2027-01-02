@echo off
setlocal
pushd "%~dp0" || exit /b 1
python -B -u -X utf8 "reference\benchmark-reference\dvrp-history-v12\joint29.py" %*
set "jointresult=%errorlevel%"
popd
exit /b %jointresult%

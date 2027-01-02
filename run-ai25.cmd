@echo off
setlocal EnableExtensions DisableDelayedExpansion
set "PYTHONIOENCODING=utf-8"
set "ENTRY=%~dp0reference\benchmark-reference\dvrp-history-v8\cmd25.py"
if defined ROUTEOPT_PYTHON goto selected
set "ROUTEOPT_PYTHON=python.exe"
if exist "D:\Applications\anaconda3\envs\drl4seru\python.exe" set "ROUTEOPT_PYTHON=D:\Applications\anaconda3\envs\drl4seru\python.exe"
:selected
pushd "%~dp0" || exit /b 1
"%ROUTEOPT_PYTHON%" -B -u -X utf8 "%ENTRY%" %*
set "RESULT=%errorlevel%"
popd
exit /b %RESULT%

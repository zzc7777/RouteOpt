@echo off
setlocal EnableExtensions DisableDelayedExpansion
set "PYTHONIOENCODING=utf-8"
rem Launch only the isolated HEAVY and batch-size comparison.
set "ENTRY=%~dp0reference\benchmark-reference\dvrp-history-v6\sweep23.py"
if defined ROUTEOPT_PYTHON goto selected
set "ROUTEOPT_PYTHON=python.exe"
python.exe -B -X utf8 -c "import sys,psutil; sys.exit(sys.version_info < (3,10))" >nul 2>&1
if not errorlevel 1 goto launch
if exist "D:\Applications\anaconda3\python.exe" set "ROUTEOPT_PYTHON=D:\Applications\anaconda3\python.exe"
:selected
"%ROUTEOPT_PYTHON%" -B -X utf8 -c "import sys,psutil; sys.exit(sys.version_info < (3,10))" >nul 2>&1
if errorlevel 1 (
  echo Need Python 3.10+ with psutil. Set ROUTEOPT_PYTHON to the full path of python.exe.
  exit /b 1
)
:launch
"%ROUTEOPT_PYTHON%" -B -u -X utf8 "%ENTRY%" %*
exit /b %errorlevel%

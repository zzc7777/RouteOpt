@echo off
setlocal EnableExtensions DisableDelayedExpansion
pushd "%~dp0..\..\.." || exit /b 2
set "V=reference\benchmark-reference\dvrp-history-v7"
set "OUT=build\hp24"
set "PY=python -B -u -X utf8"
set "ARMS=--dual pair1 --methods A CPR12 CPD12 CPU12"
if /i "%~1"=="results" goto results
if /i "%~1"=="check" goto check
if /i "%~1"=="build" goto build
if /i "%~1"=="stop" goto stop
if /i "%~1"=="status" goto status
if /i "%~1"=="trace" goto trace
if /i "%~1"=="sample" goto sample
if /i "%~1"=="day" goto day
if /i "%~1"=="larger" goto larger
if /i "%~1"=="audit" goto audit
echo RouteOpt round 24. Development parents only. Choose one command.
echo results  - read packaged timings without CPLEX or a new solve
echo check    - verify frozen sources and run unit tests
echo build    - build isolated solver using CMake and CPLEX
echo trace    - audit six example states and neural predictions
echo sample   - replay 36 development states, 4 methods
echo day      - run three 100-customer days, 4 methods
echo larger   - run six 100-customer days, 4 methods, 2 passes
echo audit    - recheck completed CMD studies without solving
echo status   - show counts of finished comparisons or trajectories
echo stop     - pause before the next solver process
goto ok
:results
%PY% "%V%\evidence24.py"
if errorlevel 1 goto failed
goto ok
:check
%PY% "%V%\build24.py" --check
if errorlevel 1 goto failed
%PY% "%V%\test_repair.py" -v
if errorlevel 1 goto failed
goto ok
:build
%PY% "%V%\build24.py"
if errorlevel 1 goto failed
goto ok
:trace
set "TASK=cmd_trace --kind trace --rep 16 %ARMS%"
goto run
:sample
set "TASK=cmd_sample --rep 15 --count 6 %ARMS%"
goto run
:day
set "TASK=cmd_day --kind day --rep 17 %ARMS% --parents c107 r109 rc107"
goto run
:larger
set "TASK=cmd_larger --kind day --rep 19 --passes 2 %ARMS%"
goto run
:run
if exist "%OUT%\STOP" goto paused
if not exist "build\hp24-core\digests.json" (
    %PY% "%V%\build24.py"
    if errorlevel 1 goto failed
)
%PY% "%V%\run24.py" %TASK%
if errorlevel 1 goto failed
if /i "%~1"=="trace" (
    %PY% "%V%\check_policy.py" cmd_trace
    if errorlevel 1 goto failed
)
goto ok
:audit
for %%G in (cmd_trace cmd_sample cmd_day cmd_larger) do (
    if exist "%OUT%\runs\%%G\summary.json" (
        %PY% "%V%\audit24.py" %%G
        if errorlevel 1 goto failed
    ) else echo %%G - not completed
)
goto ok
:status
%PY% -c "from pathlib import Path; print('Pause requested' if Path('build/hp24/STOP').exists() else 'No pause requested'); [print(p.name, 'complete' if (p/'summary.json').exists() else 'pending', sum(1 for x in p.glob('p*/*/*/receipt.json')), 'solver receipts') for p in sorted(Path('build/hp24/runs').glob('*')) if p.is_dir()]"
if errorlevel 1 goto failed
goto ok
:stop
if not exist "%OUT%" mkdir "%OUT%"
if not exist "%OUT%\STOP" echo Paused by run.cmd>"%OUT%\STOP"
if not exist "%OUT%\STOP" goto failed
echo A running stage or day will finish. No new solver process will start.
goto ok
:paused
echo Paused. Rename build\hp24\STOP and repeat the same command to resume.
goto failed
:ok
popd
exit /b 0
:failed
echo Command stopped. Review output above. Existing receipts are retained.
popd
exit /b 1

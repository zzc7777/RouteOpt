[CmdletBinding()]
param(
    [ValidateSet('Verify','Build','Smoke','Run','Check')][string]$Action = 'Verify',
    [ValidateSet('dev','pilot','examples')][string]$Panel = 'dev',
    [string]$Cases = 'c107',
    [string]$Arms = 'A,FH,FU',
    [ValidateRange(1,20)][int]$Disclosure = 4,
    [ValidateRange(1,900)][int]$Limit = 45,
    [ValidateRange(1,4)][int]$Repeats = 1,
    [ValidateRange(0,1000)][int]$MaxJobs = 0,
    [ValidatePattern('^[a-zA-Z0-9][a-zA-Z0-9_-]{0,60}$')][string]$Batch = 'c107-r04',
    [string]$Python = 'python'
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$project = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '../../..')).Path
$code = Join-Path $PSScriptRoot 'src'
if ($env:R18_PROJECT -and (Resolve-Path -LiteralPath $env:R18_PROJECT).Path -ne $project) {
    throw 'Unset R18_PROJECT or point it to this project.'
}
function Invoke-DayProgram([string]$ScriptFile,[string[]]$Arguments) {
    & $Python -B -X utf8 (Join-Path $code $ScriptFile) @Arguments
    if ($LASTEXITCODE -ne 0) {throw "Failed $ScriptFile (exit $LASTEXITCODE). Existing runs are preserved."}
}
if ($Action -eq 'Verify') {
    $evidence = Join-Path $PSScriptRoot 'evidence'
    $groups = @(Get-ChildItem -LiteralPath $evidence -Directory | Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'summary.json') } | ForEach-Object { $_.FullName })
    if (-not $groups.Count) {throw 'Missing day summaries'}
    Invoke-DayProgram 'summarize20.py' (@('--check') + $groups)
    Invoke-DayProgram 'paired20.py' @($evidence)
    Invoke-DayProgram 'events20.py' $groups
    return
}
if ($Action -eq 'Build') {
    Invoke-DayProgram 'build20.py' @('--jobs','2')
    return
}
if ($Action -eq 'Smoke') {
    Invoke-DayProgram 'test20.py' @()
    return
}
$out = Join-Path $project ('build/hp20-runs/' + $Batch)
if ($Action -eq 'Run') {
    $cli = @('--out',$out,'--panel',$Panel,'--rep',[string]$Disclosure,'--cases',$Cases,'--arms',$Arms,
             '--limit',[string]$Limit,'--repeats',[string]$Repeats)
    if ($MaxJobs -gt 0) {$cli += @('--max-jobs',[string]$MaxJobs)}
    if ($Panel -eq 'examples') {
        Invoke-DayProgram 'examples20.py' $cli
    } else {
        Invoke-DayProgram 'run20.py' $cli
    }
    if ($MaxJobs -gt 0) {
        Invoke-DayProgram 'audit20.py' @($out,'--partial')
        return
    }
}
Invoke-DayProgram 'audit20.py' @($out)
Invoke-DayProgram 'summarize20.py' @($out)

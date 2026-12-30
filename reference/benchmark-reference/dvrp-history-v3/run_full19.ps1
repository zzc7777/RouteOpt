[CmdletBinding()]
param(
    [ValidateSet('Freeze','Run','Check','Verify','Smoke','Build')]
    [string]$Action = 'Freeze',
    [ValidateRange(0,1000000)][int]$MaxJobs = 0,
    [string]$Python = 'python'
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$project = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '../../..')).Path
$code = Join-Path $PSScriptRoot 'src'
if ($env:R18_PROJECT -and (Resolve-Path -LiteralPath $env:R18_PROJECT).Path -ne $project) {
    throw 'R18_PROJECT must point to this project or be unset.'
}
if ($MaxJobs -and $Action -notin @('Run','Smoke')) {throw 'Only Run and Smoke support MaxJobs.'}
if ($Action -eq 'Verify') {
    & $Python -B -X utf8 (Join-Path $code 'verify19.py')
} elseif ($Action -eq 'Build') {
    if (Test-Path -LiteralPath (Join-Path $project 'build/hp19-evaluation')) {
        throw 'Rebuilding would invalidate the existing locks. Keep the frozen executable.'
    }
    & $Python -B -X utf8 (Join-Path $code 'build19.py')
} else {
    $cli = @((Join-Path $code 'confirm19.py'),$Action.ToLowerInvariant())
    if ($MaxJobs -gt 0) {$cli += @('--max-jobs', [string]$MaxJobs)}
    & $Python -B -X utf8 @cli
}
if ($LASTEXITCODE -eq 3) {
    Write-Host "Paused. To resume, repeat -Action $Action in the same project."
    exit 3
}
if ($LASTEXITCODE -ne 0) {throw "Python returned $LASTEXITCODE"}

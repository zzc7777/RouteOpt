[CmdletBinding()]
param(
    [ValidateSet('Start','Run','Freeze','Status','Stop','StopNow','Check')][string]$Action = 'Status',
    [ValidatePattern('^[a-zA-Z0-9][a-zA-Z0-9_-]{0,45}$')][string]$Batch = 'n20261229',
    [ValidatePattern('^\d{4}-\d\d-\d\dT\d\d:\d\d(:\d\d)?$')][string]$Until,
    [ValidateRange(0,1000000)][int]$MaxJobs=0,
    [string]$Python='python'
)
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
$project=(Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '../../..')).Path
$entry=Join-Path $PSScriptRoot 'src/worker21.py'
$output=Join-Path $project ('build/hp21/'+$Batch)
$exe=(Get-Command $Python -CommandType Application | Select-Object -First 1).Source
$command=$Action.ToLowerInvariant()
if ($Action -eq 'Start') {$command='run'}
$options=@($command,'--batch',$Batch)
if ($Until) {$options+=@('--until',$Until)}
if ($MaxJobs) {$options+=@('--max-jobs',[string]$MaxJobs)}
if ($Action -ne 'Start') {
    & $exe -B -X utf8 -u $entry @options
    if ($LASTEXITCODE -ne 0) {throw "Check the output for this batch. Exit code $LASTEXITCODE."}
    return
}
New-Item -ItemType Directory -Force -Path $output | Out-Null
$runKey=Get-Date -Format 'yyyyMMdd-HHmmss-fff'
$stdout=Join-Path $output ("runner-"+$runKey+".out")
$stderr=Join-Path $output ("runner-"+$runKey+".err")
$argLine='-B -X utf8 -u "'+$entry+'" '+($options -join ' ')
$proc=Start-Process -FilePath $exe -WindowStyle Hidden -PassThru -WorkingDirectory $project -ArgumentList $argLine -RedirectStandardOutput $stdout -RedirectStandardError $stderr
$ready=$false
for ($i=0; $i -lt 45; $i++) {
    Start-Sleep -Seconds 1
    $proc.Refresh()
    if ($proc.HasExited) {
        if ($proc.ExitCode -eq 0) { Write-Output "Batch finished. $output";return }
        if (Test-Path -LiteralPath $stderr) {Get-Content -LiteralPath $stderr -Encoding UTF8 -Tail 15}
        throw 'Night worker did not start or another worker owns this batch.'
    }
    $statusPath=Join-Path $output 'status.json'
    if (Test-Path -LiteralPath $statusPath) {
        $state=Get-Content -LiteralPath $statusPath -Raw -Encoding UTF8 | ConvertFrom-Json
        if ($state.pid -eq $proc.Id) {$ready=$true;break}
    }
}
Write-Output "Worker PID $($proc.Id), ready=$ready"
Write-Output "Output $output"
Write-Output "Error log $stderr"

# Separate development solver. No production build, one process at a time.
[CmdletBinding()]
param(
    [Parameter(Position=0)]
    [ValidateSet('Check','Build','Smoke','Screen','Capture','Recorded07','Recorded09','Gate07','Stress23','Historical','Day','Train','TrainRoutes')]
    [string]$Mode = 'Check',
    [ValidatePattern('^[a-z0-9][a-z0-9_-]*$')]
    [string]$Name = 'sample',
    [ValidateRange(1,20)]
    [int]$Replicate = 9,
    [ValidateRange(1,2)]
    [int]$Passes = 1,
    [string[]]$Parents = @('c107','r109','rc107','c207','r209','rc207'),
    [string[]]$Methods = @(),
    [string]$Python = 'python',
    [switch]$Resume,
    [switch]$Verify
)
Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
if ($Verify -and $Resume) {throw 'Select Verify or Resume.'}
if (($Verify -or $Resume) -and $Mode -in @('Train','TrainRoutes','Check','Build')) {
    throw 'Only solver experiments can be resumed or verified.'
}
$scriptFile = 'stages.py'
$parameters = @()
switch ($Mode) {
    'Check' { $scriptFile='builder.py'; $parameters=@('--check') }
    'Build' { $scriptFile='builder.py' }
    'Train' { $scriptFile='training.py'; $parameters=@('both') }
    'TrainRoutes' { $scriptFile='training.py'; $parameters=@('routes') }
    'Day' { $scriptFile='day.py' }
}
if ($scriptFile -in @('stages.py','day.py')) {
    $parameters=@($Name)
    if ($scriptFile -eq 'stages.py') {
        $panels=@{Smoke='smoke';Screen='screen';Capture='fresh';Recorded07='captured07';Recorded09='captured09';Gate07='gate07';Stress23='stress23';Historical='archive03'}
        $parameters+=@('--panel',$panels[$Mode])
    }
    if ($Mode -in @('Gate07','Stress23') -and ($PSBoundParameters.ContainsKey('Parents') -or $PSBoundParameters.ContainsKey('Replicate'))) {
        throw 'The paired input frames use a fixed set of parents and replications.'
    }
    if ($Mode -eq 'Historical' -and ($Methods.Count -or $PSBoundParameters.ContainsKey('Parents') -or $PSBoundParameters.ContainsKey('Replicate'))) {
        throw 'Historical uses all recorded r03 parents and the frozen methods.'
    }
    if ($Resume) { $parameters += '--resume' }
    elseif ($Verify) { $parameters += '--verify' }
    else {
        if ($Mode -in @('Capture','Day')) {
            $parameters+=@('--parents',($Parents -join ','),'--replicate',"$Replicate")
        }
        $parameters+=@('--passes',"$Passes")
        if ($Methods.Count) { $parameters+='--methods'; $parameters+=$Methods }
    }
}
& $Python '-X' 'utf8' '-B' '-u' (Join-Path $PSScriptRoot $scriptFile) @parameters
if ($LASTEXITCODE -ne 0) { throw "Round 22 command failed with exit code $LASTEXITCODE" }

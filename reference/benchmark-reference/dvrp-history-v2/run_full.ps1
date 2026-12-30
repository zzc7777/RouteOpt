[CmdletBinding()]
param(
    [ValidateSet('Freeze','Run','Check','Build','Smoke','Prepare','Verify')]
    [string]$Action = 'Freeze',
    [ValidateSet('GH','XTW','Solomon','Development')][string]$Panel = 'GH',
    [string]$Out = '',
    [ValidateRange(0,10000000)][int]$MaxJobs = 0,
    [string]$Python = 'python'
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$project = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '../../..')).Path
$code = Join-Path $PSScriptRoot 'src'
$specification = Join-Path $code 'arms18.json'
$driver = Join-Path $code 'full18.py'
$tag = if ($Action -eq 'Smoke') { 'smoke-v2' } else { $Panel.ToLowerInvariant() }
if (-not $Out) { $Out = Join-Path $project ("build/hp18-evaluation/" + $tag) }
$outDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Out)
$lockFile = Join-Path $outDir 'lock.json'
$configuration = Get-Content -LiteralPath $specification -Encoding UTF8 -Raw | ConvertFrom-Json
$solver = [IO.Path]::GetFullPath((Join-Path $code $configuration.exe))
$buildName = ([IO.FileInfo] $solver).Directory.Parent.Parent.Parent.Name
function Invoke-History18Python {
    param([string[]]$Arguments)
    & $Python -B -X utf8 @Arguments
    if ($LASTEXITCODE -eq 3) {
        Write-Host ("Paused. Continue using -Action " + $Action + " with the same panel and output directory.")
        exit 3
    }
    if ($LASTEXITCODE -ne 0) { throw "Python exited with code $LASTEXITCODE" }
}
if ($Action -eq 'Verify') {
    Invoke-History18Python @((Join-Path $PSScriptRoot 'verify.py'))
    return
}
if ($Action -eq 'Build') {
    Invoke-History18Python @((Join-Path $code 'build18.py'),'--project',$project,'--dir',$buildName)
    return
}
if ($Action -eq 'Check') {
    Invoke-History18Python @($driver,'check','--out',$outDir)
    return
}
if (Test-Path -LiteralPath $lockFile) {
    $locked = Get-Content -LiteralPath $lockFile -Encoding UTF8 -Raw | ConvertFrom-Json
    if ($Action -eq 'Smoke') {
        if ($locked.mode -ne 'smoke') { throw 'Smoke cannot resume a performance evaluation.' }
    } elseif ($locked.mode -eq 'smoke') {
        throw 'Use Smoke to continue a smoke panel, not Run.'
    } else {
        $expected = @{GH='external';XTW='external';Solomon='reexposed';Development='dev'}[$Panel]
        if ($locked.mode -ne $expected) { throw 'Wrong panel for this output directory.' }
        if ($Panel -eq 'GH' -and $locked.cases[0].parent -notlike 'hg_*') { throw 'Expected GH panel' }
        if ($Panel -eq 'XTW' -and $locked.cases[0].parent -notlike 'xtw_*') { throw 'Expected XTW panel' }
    }
    if ($Action -in 'Freeze','Prepare') {
        Invoke-History18Python @($driver,'validate','--out',$outDir)
        return
    }
} else {
    $selection = @('--mode','smoke')
    if ($Action -ne 'Smoke') {
        if ($Panel -eq 'GH' -or $Panel -eq 'XTW') {
            $dataset = if ($Panel -eq 'GH') {'gh-reserve'} else {'xtw100'}
            $generator = if ($Panel -eq 'GH') {'reserve18.py'} else {'prepare18.py'}
            $folder = Join-Path $project ('build/hp18/' + $dataset)
            Invoke-History18Python @((Join-Path $code $generator),'--project',$project,'--out',$folder)
            $selection = @('--mode','external','--manifest',(Join-Path $folder 'reserve.csv'),'--declare-unseen')
        } elseif ($Panel -eq 'Solomon') {
            $selection = @('--mode','reexposed','--replicate','11')
        } else {
            $selection = @('--mode','dev','--replicate','4')
        }
    }
    if ($Action -eq 'Prepare') { return }
    if (-not (Test-Path -LiteralPath $solver)) { throw 'Build the isolated solver with -Action Build first.' }
    $freeze = @($driver,'freeze','--out',$outDir,'--project',$project,'--config',$specification)+$selection
    Invoke-History18Python $freeze
}
Write-Host ("Output " + $outDir)
if ($Action -eq 'Freeze') { return }
if ($Action -eq 'Smoke' -and $MaxJobs -eq 0) { $MaxJobs = 11 }
$start = @($driver,'run','--out',$outDir)
if ($MaxJobs -gt 0) { $start += @('--max-jobs', [string]$MaxJobs) }
Invoke-History18Python $start
Invoke-History18Python @($driver,'check','--out',$outDir)

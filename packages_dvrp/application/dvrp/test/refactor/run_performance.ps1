param(
    [string]$Families = 'c101,r101,rc101,c201,r201,rc201',
    [string]$Sizes = '10,20',
    [string]$Modes = 'rf-plain,rf-bucket,arc-plain,arc-bucket',
    [double]$Seconds = 30,
    [string]$Tag = 'screen30',
    [Parameter(Mandatory=$true)][string]$Executable
)
$ErrorActionPreference = 'Stop'
$inv = [Globalization.CultureInfo]::InvariantCulture
[Threading.Thread]::CurrentThread.CurrentCulture = $inv
$root = (Get-Location).Path
$outDir = Join-Path $root 'build/refactor-20261110/performance'
$exe = (Resolve-Path -LiteralPath $Executable).Path
$sourceDir = Join-Path $root 'reference/instance/solomon-100/In'
$fixtureDir = Join-Path $outDir 'fixtures'
$logDir = Join-Path $outDir $Tag
[IO.Directory]::CreateDirectory($fixtureDir) | Out-Null
[IO.Directory]::CreateDirectory($logDir) | Out-Null
$utf8 = New-Object Text.UTF8Encoding($false)
$results = Join-Path $logDir 'results.jsonl'
if (Test-Path -LiteralPath $results) { throw "Use a new Tag; results already exist: $results" }

function Fields([string]$line) {
    $values = @{}
    foreach ($m in [regex]::Matches($line, '(\w+)=("(?:\\.|[^"\\])*"|\S+)')) {
        $values[$m.Groups[1].Value] = $m.Groups[2].Value
    }
    return $values
}
function Distance($a, $b) {
    $dx = $a[1] - $b[1]; $dy = $a[2] - $b[2]
    $sq = [single]($dx*$dx + $dy*$dy)
    $euclidean = [single][math]::Sqrt([double]$sq)
    return [math]::Floor(10.0 * ([double]$euclidean + 1e-6)) / 10.0
}
function ValidateRoutes([string]$output, $rows, [int]$n, [double]$capacity, $solve) {
    $routes = [regex]::Matches($output, '(?m)^ROUTE .*$')
    if ($routes.Count -eq 0) { return $null }
    $seen = @{}; $cost = 0.0
    foreach ($route in $routes) {
        $f = Fields $route.Value
        if ($f.start -ne '0') { throw 'Unexpected external route in a static case' }
        $seq = $f.customers.Trim('[',']').Split(',')
        if ($seq.Count -eq 0 -or $seq[0] -eq '') { throw 'Empty origin route' }
        $prev = $rows[0]; $t = 0.0; $load = 0.0
        foreach ($sid in $seq) {
            $id = [int]$sid
            if ($id -lt 1 -or $id -gt $n -or $seen.ContainsKey($id)) { throw 'Invalid customer coverage' }
            $seen[$id] = $true; $v = $rows[$id]
            $d = Distance $prev $v; $cost += $d; $load += $v[3]
            $t = [math]::Max($t + $d, $v[4])
            if ($load -gt $capacity + 1e-6 -or $t -gt $v[5] + 1e-6) { throw 'Invalid load/time window' }
            $t += $v[6]; $prev = $v
        }
        $d = Distance $prev $rows[0]; $cost += $d
        if ($t + $d -gt $rows[0][5] + 1e-6) { throw 'Late return' }
    }
    if ($seen.Count -ne $n) { throw 'Missing customers' }
    if ([math]::Abs($cost - [double]$solve.ub) -gt 1e-5*[math]::Max(1,$cost)) { throw 'Reported UB/cost mismatch' }
    return $cost
}

$meta = [ordered]@{ date = [DateTime]::Now.ToString('o'); families=$Families; sizes=$Sizes; modes=$Modes;
    stageSeconds=$Seconds; subset='original IDs 1..n, original seven columns, disclosure=0';
    model='static VRPTW, unlimited origin fleet, distance objective'; sequential=$true;
    executable=$exe; executableSHA256=(Get-FileHash -Algorithm SHA256 -LiteralPath $exe).Hash;
    cpu=$env:PROCESSOR_IDENTIFIER; logicalProcessors=[Environment]::ProcessorCount; ramBytes=$null;
    powerScheme=(powercfg /getactivescheme | Out-String).Trim(); sourceHashes=@{} }
foreach ($family in $Families.Split(',')) {
    $src = Join-Path $sourceDir ($family + '.txt')
    $meta.sourceHashes[$family] = (Get-FileHash -Algorithm SHA256 -LiteralPath $src).Hash
}
[IO.File]::WriteAllText((Join-Path $logDir 'metadata.json'), ($meta | ConvertTo-Json -Depth 5), $utf8)
$caseNo = 0
foreach ($family in $Families.Split(',')) {
    $lines = [IO.File]::ReadAllLines((Join-Path $sourceDir ($family+'.txt')))
    $rowLines = @(); $rows = @(); $firstRow = -1; $capacity = 0.0
    for ($i=0; $i -lt $lines.Length; ++$i) {
        $parts = @($lines[$i].Trim() -split '\s+')
        if ($parts.Count -eq 7 -and $parts[0] -match '^\d+$') {
            if ($firstRow -lt 0) { $firstRow=$i }
            $rowLines += $lines[$i].Trim()
            $rows += ,@($parts | ForEach-Object { [double]::Parse($_,$inv) })
        } elseif ($parts.Count -eq 2 -and $parts[0] -match '^\d+$' -and $firstRow -lt 0) {
            $capacity = [double]::Parse($parts[1],$inv)
        }
    }
    if ($rows.Count -ne 101 -or $capacity -le 0) { throw 'Unexpected source layout' }
    foreach ($sizeText in $Sizes.Split(',')) {
        $n = [int]$sizeText
        if ($n -lt 1 -or $n -gt 100) { throw 'Invalid explicit subset size' }
        $name = '{0}-prefix-{1:D3}-static' -f $family,$n
        $fixture = Join-Path $fixtureDir ($name+'.txt')
        $text = @($lines[0..($firstRow-1)])
        for($i=0;$i -lt $text.Count;++$i) { if($text[$i] -match 'CUST\s+NO') { $text[$i] += ' DISCLOSURE_TIME' } }
        for($i=0;$i -le $n;++$i) { $text += ($rowLines[$i] + ' 0') }
        [IO.File]::WriteAllLines($fixture,$text,$utf8)
        $referenceOptimum = $null
        foreach ($mode in $Modes.Split(',')) {
            ++$caseNo; $split = $mode.Split('-'); $branch=$split[0]; $pricing=$split[1]
            $prefix = Join-Path $logDir ($name+'-'+$mode)
            $pi = New-Object Diagnostics.ProcessStartInfo
            $pi.FileName=$exe
            $pi.Arguments='performance "'+$fixture+'" '+$Seconds.ToString($inv)+' '+$branch+' '+$pricing
            $pi.UseShellExecute=$false; $pi.CreateNoWindow=$true
            $pi.RedirectStandardOutput=$true; $pi.RedirectStandardError=$true
            $process = New-Object Diagnostics.Process; $process.StartInfo=$pi
            Write-Output "START $caseNo $name $mode budget=$Seconds"
            $clock=[Diagnostics.Stopwatch]::StartNew(); [void]$process.Start()
            $stdout=$process.StandardOutput.ReadToEndAsync(); $stderr=$process.StandardError.ReadToEndAsync()
            $peak=0L; $killed=$false
            while(!$process.WaitForExit(100)) {
                $process.Refresh(); $peak=[math]::Max($peak,$process.PeakWorkingSet64)
                if($clock.Elapsed.TotalSeconds -gt $Seconds+20 -or $process.PrivateMemorySize64 -gt 6GB) {
                    $killed=$true; $process.Kill(); $process.WaitForExit(); break
                }
            }
            $process.WaitForExit(); $clock.Stop()
            $output=$stdout.Result; $errorText=$stderr.Result; $exitCode=$process.ExitCode
            try { $peak=[math]::Max($peak,$process.PeakWorkingSet64) } catch {}
            [IO.File]::WriteAllText(($prefix+'.log'),$output,$utf8)
            [IO.File]::WriteAllText(($prefix+'.err'),$errorText,$utf8)
            $solveLine=[regex]::Match($output,'(?m)^SOLVE .*$').Value; $solve=Fields $solveLine
            $summary=Fields ([regex]::Match($output,'(?m)^SUMMARY .*$').Value)
            $r=[ordered]@{ family=$family; n=$n; mode=$mode; budget=$Seconds; exitCode=$exitCode;
                status=$solve.status; seconds=$solve.seconds; wallSeconds=$clock.Elapsed.TotalSeconds;
                lb=$solve.lb; ub=$solve.ub; gap=$solve.abs_gap; nodes=$solve.nodes_solved; splits=$solve.nodes_split;
                remaining=$solve.remaining_nodes; pricingCalls=$solve.pricing_calls; labels=$solve.labels;
                graphBuilds=$solve.graph_builds; cacheHits=$solve.cache_hits; inheritedColumns=$solve.inherited_columns;
                graphSeconds=$solve.graph_seconds; searchSeconds=$solve.search_seconds; dominance=$solve.dominance_checks;
                lpSeconds=$solve.lp_seconds; cgIterations=$solve.cg_iterations; addedColumns=$solve.added_columns;
                peakWorkingSetMiB=[math]::Round($peak/1MB,1); externallyKilled=$killed;
                independentlyValidatedCost=$null; message=$solve.message; log=($prefix+'.log') }
            if($killed) { $r.status='ExternalHarnessLimit' }
            elseif(!$solve.status) { throw "No SOLVE result; exit $exitCode : $errorText" }
            else {
                $stage=Fields ([regex]::Match($output,'(?m)^STAGE .*$').Value)
                if($stage.time -ne '0' -or $stage.external_starts -ne '0' -or $summary.solve_calls -ne '1') { throw 'Not a static single stage' }
                $r.independentlyValidatedCost=ValidateRoutes $output $rows $n $capacity $solve
                if($solve.status -eq 'Optimal') {
                    if($exitCode -ne 0 -or $summary.complete -ne 'true' -or $null -eq $r.independentlyValidatedCost) { throw 'Invalid completion' }
                    if($null -ne $referenceOptimum -and [math]::Abs([double]$solve.ub-$referenceOptimum) -gt 1e-4) { throw 'Optimal objectives disagree' }
                    $referenceOptimum=[double]$solve.ub
                } elseif($exitCode -notin @(1,3,4,5)) { throw 'Unexpected failure exit' }
            }
            [IO.File]::AppendAllText($results, (($r | ConvertTo-Json -Compress -Depth 5)+[Environment]::NewLine),$utf8)
            Write-Output ("DONE {0} {1} {2} status={3} seconds={4} nodes={5} splits={6} UB={7} MB={8}" -f $caseNo,$name,$mode,$r.status,$r.seconds,$r.nodes,$r.splits,$r.ub,$r.peakWorkingSetMiB)
            $process.Dispose()
        }
    }
}

param(
    [string]$Output = 'build/scale-comparison-20261110',
    [double]$Seconds = 300,
    [string]$Families = 'r101,rc101,c101,c201,r201,rc201',
    [string]$Sizes = '10,15,20,30,50,75,100',
    [string]$Modes = 'rf-plain,rf-bucket,arc-plain,arc-bucket',
    [int]$LabelLimit = 200000,
    [switch]$FixedSubset,
    [string]$DvrpExe = 'build/dvrp-refactor/Release/dvrp_refactor_test.exe',
    [string]$OriginalExe = 'packages/application/cvrp/bin/Release/cvrp.exe'
)
# Experiment only: no production options/sources or original instances are edited.
# A failed prefix is a measured point, NOT a proof that all larger prefixes fail.
$ErrorActionPreference='Stop'
$inv=[Globalization.CultureInfo]::InvariantCulture
[Threading.Thread]::CurrentThread.CurrentCulture=$inv
$root=(Get-Location).Path
$base=[IO.Path]::GetFullPath((Join-Path $root $Output))
if(!$base.StartsWith((Join-Path $root 'build')+[IO.Path]::DirectorySeparatorChar)) {throw 'Output must be under workspace build/'}
if(Test-Path -LiteralPath $base) {throw 'Use a fresh output directory; existing evidence is not overwritten'}
if($Seconds -lt 2 -or $Seconds -gt 300) {throw 'Wall limit must be between 2 and 300 seconds'}
if($LabelLimit -lt 1 -or $LabelLimit -gt 1000000) {throw 'Label limit must be between 1 and 1000000'}
$utf8=New-Object Text.UTF8Encoding($false)
[IO.Directory]::CreateDirectory($base) | Out-Null
foreach($sub in @('fixtures','logs','original-runtime','original-runtime/model')) {[IO.Directory]::CreateDirectory((Join-Path $base $sub)) | Out-Null}
$dvrp=(Resolve-Path -LiteralPath $DvrpExe).Path
$originalSource=(Resolve-Path -LiteralPath $OriginalExe).Path
$runtime=Join-Path $base 'original-runtime'
Copy-Item -LiteralPath $originalSource -Destination (Join-Path $runtime 'cvrp.exe')
Get-ChildItem -LiteralPath (Split-Path $originalSource) -Filter '*.dll' | ForEach-Object {Copy-Item -LiteralPath $_.FullName -Destination $runtime}
Get-ChildItem -LiteralPath (Join-Path $root 'packages/application/cvrp/model') -File | ForEach-Object {Copy-Item -LiteralPath $_.FullName -Destination (Join-Path $runtime 'model')}
$original=Join-Path $runtime 'cvrp.exe'
$results=Join-Path $base 'results.jsonl'
$events=Join-Path $base 'progress.log'
$cache=@{}; $optima=@{}; $count=0
function SaveJson($path,$value) {[IO.File]::WriteAllText($path,($value | ConvertTo-Json -Depth 8),$utf8)}
function Progress([string]$message) {
    $line=[DateTime]::Now.ToString('o')+' '+$message
    [IO.File]::AppendAllText($events,$line+[Environment]::NewLine,$utf8);Write-Output $line
}
function Fields([string]$s) {
    $f=@{};foreach($m in [regex]::Matches($s,'(\w+)=("(?:\\.|[^"\\])*"|\S+)')) {$f[$m.Groups[1].Value]=$m.Groups[2].Value};return $f
}
function Distance($a,$b) {
    $dx=$a[1]-$b[1];$dy=$a[2]-$b[2]
    $sq=[single]($dx*$dx+$dy*$dy);$e=[single][math]::Sqrt([double]$sq)
    return [math]::Floor(10.0*([double]$e+1e-6))/10.0
}
function CheckRoutes($routes,$rows,[int]$n,[double]$cap,[double]$ub) {
    if($routes.Count -eq 0) {return $null}
    $seen=@{};$cost=0.0
    foreach($seq in $routes) {
        if($seq.Count -eq 0) {throw 'Empty origin route'}
        $prev=$rows[0];$t=0.0;$load=0.0
        foreach($id in $seq) {
            if($id -lt 1 -or $id -gt $n -or $seen.ContainsKey($id)) {throw "Invalid coverage ID=$id"}
            $seen[$id]=$true;$v=$rows[$id];$d=Distance $prev $v
            $cost+=$d;$load+=$v[3];$t=[math]::Max($t+$d,$v[4])
            if($load -gt $cap+1e-6 -or $t -gt $v[5]+1e-6) {throw 'Capacity/time window violation'}
            $t+=$v[6];$prev=$v
        }
        $d=Distance $prev $rows[0];$cost+=$d
        if($t+$d -gt $rows[0][5]+1e-6) {throw 'Late return'}
    }
    if($seen.Count -ne $n) {throw 'Incomplete customer coverage'}
    if([math]::Abs($cost-$ub) -gt 1e-5) {throw "Cost mismatch $cost != $ub"}
    return $cost
}
function Fixture([string]$family,[int]$n) {
    $source=Join-Path $root ('reference/instance/solomon-100/In/'+$family+'.txt')
    $lines=[IO.File]::ReadAllLines($source);$rows=@();$rowText=@();$first=-1;$cap=0.0
    for($i=0;$i -lt $lines.Length;++$i) {
        $p=@($lines[$i].Trim() -split '\s+')
        if($p.Count -eq 7 -and $p[0] -match '^\d+$') {
            if($first -lt 0) {$first=$i};$rowText+=$lines[$i].Trim();$rows+=,@($p | ForEach-Object {[double]::Parse($_,$inv)})
        } elseif($first -lt 0 -and $p.Count -eq 2 -and $p[0] -match '^\d+$') {$cap=[double]$p[1]}
    }
    if($rows.Count -ne 101 -or $n -lt 1 -or $n -gt 100 -or $cap -le 0) {throw 'Invalid source/subset'}
    for($i=0;$i -le $n;++$i) {if($rows[$i][0] -ne $i) {throw 'Unexpected ID order'}}
    $seven=Join-Path $base ('fixtures/'+$family+'-'+$n+'-7.txt');$eight=Join-Path $base ('fixtures/'+$family+'-'+$n+'-8.txt')
    if(!(Test-Path -LiteralPath $seven)) {
        $text=@($lines[0..($first-1)]);$text+=$rowText[0..$n];[IO.File]::WriteAllLines($seven,$text,$utf8)
        $text=@($lines[0..($first-1)])
        for($i=0;$i -lt $text.Count;++$i) {if($text[$i] -match 'CUST\s+NO') {$text[$i]+=' DISCLOSURE_TIME'}}
        for($i=0;$i -le $n;++$i) {$text+=($rowText[$i]+' 0')}
        [IO.File]::WriteAllLines($eight,$text,$utf8)
    }
    return @{seven=$seven;eight=$eight;rows=$rows;capacity=$cap}
}
function RunCase([string]$family,[int]$n,[string]$mode) {
    $key="$family/$n/$mode";if($cache.ContainsKey($key)) {return $cache[$key]}
    $script:count++;$fixture=Fixture $family $n
    $pi=New-Object Diagnostics.ProcessStartInfo
    if($mode -eq 'routeopt') {
        $pi.FileName=$original;$pi.Arguments='"'+$fixture.seven+'"';$pi.WorkingDirectory=$runtime
    } else {
        $parts=$mode.Split('-');$pi.FileName=$dvrp
        # Leave one second for final result serialization before the strict wall watchdog.
        $pi.Arguments='performance-scale "'+$fixture.eight+'" '+($Seconds-1).ToString($inv)+' '+$parts[0]+' '+$parts[1]
        if($LabelLimit -ne 200000) {$pi.Arguments+=' '+$LabelLimit.ToString($inv)}
        $pi.WorkingDirectory=$base
    }
    $pi.UseShellExecute=$false;$pi.CreateNoWindow=$true;$pi.RedirectStandardOutput=$true;$pi.RedirectStandardError=$true
    $p=New-Object Diagnostics.Process;$p.StartInfo=$pi
    Progress "START #$script:count $key wall_limit=$Seconds" | Out-Host
    $clock=[Diagnostics.Stopwatch]::StartNew();[void]$p.Start()
    SaveJson (Join-Path $base 'active.json') @{case=$key;pid=$p.Id;started=[DateTime]::Now.ToString('o');wallLimit=$Seconds}
    $stdout=$p.StandardOutput.ReadToEndAsync();$stderr=$p.StandardError.ReadToEndAsync()
    $reason=$null;$peak=0L
    try {
        while(!$p.WaitForExit(50)) {
            $p.Refresh();$peak=[math]::Max($peak,$p.PeakWorkingSet64)
            if($clock.Elapsed.TotalSeconds -ge $Seconds -or $p.PrivateMemorySize64 -gt 6GB) {
                $reason=if($p.PrivateMemorySize64 -gt 6GB){'MemoryProtection'}else{'ExternalTimeLimit'}
                $p.Kill();$p.WaitForExit();break
            }
        }
        $p.WaitForExit();$clock.Stop();try{$peak=[math]::Max($peak,$p.PeakWorkingSet64)}catch{}
        $out=$stdout.Result;$err=$stderr.Result;$exit=$p.ExitCode
    } finally {if(!$p.HasExited) {$p.Kill();$p.WaitForExit()};$p.Dispose()}
    $prefix=Join-Path $base ('logs/'+$family+'-'+$n+'-'+$mode)
    [IO.File]::WriteAllText(($prefix+'.log'),$out,$utf8);[IO.File]::WriteAllText(($prefix+'.err'),$err,$utf8)
    $clean=[regex]::Replace($out,'\x1b\[[0-9;]*m','')
    $r=[ordered]@{family=$family;n=$n;mode=$mode;budget=$Seconds;status='Unknown';exitCode=$exit;
        wallSeconds=$clock.Elapsed.TotalSeconds;seconds=$null;ub=$null;lb=$null;nodes=$null;pricingCalls=$null;
        labels=$null;dominance=$null;cgIterations=$null;graphBuilds=$null;cacheHits=$null;inheritedColumns=$null;
        graphSeconds=$null;searchSeconds=$null;lpSeconds=$null;peakWorkingSetMiB=[math]::Round($peak/1MB,1);
        validatedCost=$null;validatedRoutes=0;message=$null;externallyStopped=($null -ne $reason);log=($prefix+'.log')}
    $routes=New-Object 'System.Collections.Generic.List[object]'
    if($mode -ne 'routeopt') {
        $s=Fields ([regex]::Match($clean,'(?m)^SOLVE .*$').Value)
        $r.status=$s.status;$r.message=$s.message
        foreach($pair in @(@('seconds','seconds'),@('ub','ub'),@('lb','lb'),@('nodes','nodes_solved'),@('pricingCalls','pricing_calls'),@('labels','labels'),@('dominance','dominance_checks'),@('cgIterations','cg_iterations'),@('graphBuilds','graph_builds'),@('cacheHits','cache_hits'),@('inheritedColumns','inherited_columns'),@('graphSeconds','graph_seconds'),@('searchSeconds','search_seconds'),@('lpSeconds','lp_seconds'))) {
            if($s[$pair[1]] -and $s[$pair[1]] -ne 'null') {$r[$pair[0]]=[double]$s[$pair[1]]}
        }
        foreach($m in [regex]::Matches($clean,'(?m)^ROUTE .*$')) {
            $f=Fields $m.Value;if($f.start -ne '0') {throw 'Unexpected external start'}
            $routes.Add(@($f.customers.Trim('[',']').Split(',') | ForEach-Object {[int]$_}))
        }
    } else {
        foreach($pair in @(@('ub','UB'),@('lb','LB'),@('seconds','Elapsed Time'),@('nodes','Nodes Explored'))) {
            $m=[regex]::Match($clean,('<'+$pair[1]+'=\s*([^>]+)>'));if($m.Success) {$r[$pair[0]]=[double]$m.Groups[1].Value.Trim()}
        }
        $body=[regex]::Match($clean,'(?s)<Solution>\s*(.*?)<UB=').Groups[1].Value
        foreach($line in ($body -split '\r?\n')) {if($line.Trim() -match '^\d+(?:-\d+)*$') {$routes.Add(@($line.Trim().Split('-') | ForEach-Object {[int]$_}))}}
        if($null -ne $r.ub -and $null -ne $r.lb) {$r.status=if([math]::Abs($r.ub-$r.lb) -lt 1e-5){'Optimal'}else{'Incomplete'}}
    }
    if($reason) {$r.status=$reason}
    elseif(!$r.status -or $r.status -eq 'Unknown') {$r.status=if($exit -ne 0){'ProcessError'}else{'Unclassified'}}
    try {
        if($routes.Count -gt 0) {$r.validatedCost=CheckRoutes $routes $fixture.rows $n $fixture.capacity $r.ub;$r.validatedRoutes=$routes.Count}
        $case="$family/$n"
        if($r.status -eq 'Optimal') {
            if($exit -ne 0 -or $null -eq $r.validatedCost) {throw 'Invalid claimed optimum'}
            if($optima.ContainsKey($case) -and [math]::Abs($r.ub-$optima[$case]) -gt 1e-5) {throw 'Optimal objective disagreement'}
            $optima[$case]=$r.ub
        }
        if($optima.ContainsKey($case)) {
            if($null -ne $r.lb -and $r.lb -gt $optima[$case]+1e-5) {throw 'Lower bound exceeds known optimum'}
            if($null -ne $r.validatedCost -and $r.validatedCost -lt $optima[$case]-1e-5) {throw 'Witness beats claimed optimum'}
        }
    } catch {
        $r.status='ValidationError';$r.message=$_.Exception.Message
        [IO.File]::AppendAllText($results,(($r | ConvertTo-Json -Compress)+[Environment]::NewLine),$utf8);throw
    }
    [IO.File]::AppendAllText($results,(($r | ConvertTo-Json -Compress)+[Environment]::NewLine),$utf8)
    Progress "DONE $key $($r.status) wall=$($r.wallSeconds) UB=$($r.ub) LB=$($r.lb) nodes=$($r.nodes)" | Out-Host
    $cache[$key]=$r;return $r
}
$git=@('-c',('safe.directory='+$root.Replace('\','/')))
$protected=@(& git @git ls-files -- packages reference/dvrp reference/instance packages_dvrp/application/dvrp/instance)
$before=@{};foreach($path in $protected) {if(Test-Path -LiteralPath $path -PathType Leaf) {$before[$path]=(Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash}}
SaveJson (Join-Path $base 'protected-before.json') $before
$metadata=[ordered]@{started=[DateTime]::Now.ToString('o');head=(& git @git rev-parse HEAD);branch=(& git @git branch --show-current);
    wallLimit=$Seconds;bpNodePricingLpLimit=($Seconds-1);memoryWatchdogGiB=6;labelLimit=$LabelLimit;fixedSubset=[bool]$FixedSubset;families=$Families;sizes=$Sizes;modes=$Modes;
    sequential=$true;knownUpperBoundUsed=$false;subset='original IDs 1..n; disclosure=0; seven columns identical';
    policy=$(if($FixedSubset){'Only the specified sizes/modes plus matching original subsets; no full100 or adaptive refinement.'}else{'Each mode climbs ladder until first unfinished case; refine bracket to <=5 customers. This is adaptive screening, not a monotonicity claim. Original also runs full100.'});
    dvrpExe=$dvrp;dvrpHash=(Get-FileHash -LiteralPath $dvrp).Hash;originalExe=$originalSource;originalHash=(Get-FileHash -LiteralPath $originalSource).Hash;
    originalProfile='Unmodified built VRPTW, SINGLE_RESOURCE, ng, heuristic pricing, cuts, enumeration, L2B; HGS off; LABEL_ASSIGN=320000';
    dvrpProfile="R0-R3 BP, elementary forward labels, batch16, inherited columns, cached topology; maxLabels$LabelLimit, catalog100000, nodes10000, CG10000";
    powerScheme=(powercfg /getactivescheme | Out-String).Trim();cpu=$env:PROCESSOR_IDENTIFIER}
SaveJson (Join-Path $base 'metadata.json') $metadata
$completed=$false
try {
    # Full-size mature solver reference comes first; includes historical regression examples.
    if(!$FixedSubset) {foreach($family in @($Families.Split(','))+@('c204','r204')) {[void](RunCase $family 100 'routeopt')}}
    foreach($family in $Families.Split(',')) {
        if($FixedSubset) {
            foreach($size in $Sizes.Split(',')) {
                [void](RunCase $family ([int]$size) 'routeopt')
                foreach($mode in $Modes.Split(',')) {[void](RunCase $family ([int]$size) $mode)}
            }
            continue
        }
        $active=@($Modes.Split(','));$last=@{};$failure=@{}
        foreach($mode in $active) {$last[$mode]=0}
        foreach($size in $Sizes.Split(',')) {
            $n=[int]$size;if($active.Count -eq 0) {break}
            [void](RunCase $family $n 'routeopt')
            $next=@()
            foreach($mode in $active) {
                $r=RunCase $family $n $mode
                if($r.status -eq 'Optimal') {$last[$mode]=$n;$next+=$mode}
                else {$failure[$mode]=$n}
            }
            $active=$next
        }
        foreach($mode in $Modes.Split(',')) {
            if(!$failure.ContainsKey($mode)) {continue}
            $lo=$last[$mode];$hi=$failure[$mode]
            while($hi-$lo -gt 5) {
                $mid=[int]([math]::Floor(($lo+$hi)/10)*5);if($mid -le $lo) {$mid=$lo+5}
                [void](RunCase $family $mid 'routeopt');$r=RunCase $family $mid $mode
                if($r.status -eq 'Optimal') {$lo=$mid}else{$hi=$mid}
            }
            Progress "BRACKET $family $mode largest_completed_tested=$lo first_unfinished_tested=$hi (not a universal limit)" | Out-Host
        }
    }
    $completed=$true
} finally {
    $changed=@();foreach($path in $before.Keys) {if(!(Test-Path -LiteralPath $path) -or (Get-FileHash -LiteralPath $path).Hash -ne $before[$path]) {$changed+=$path}}
    SaveJson (Join-Path $base 'integrity.json') @{checked=$before.Count;changed=$changed;completed=$completed;finished=[DateTime]::Now.ToString('o')}
    SaveJson (Join-Path $base 'active.json') @{active=$false;completed=$completed}
    Progress "FINISHED completed=$completed runs=$script:count protected_changed=$($changed.Count)" | Out-Host
    if($changed.Count) {throw 'Protected source/input changes detected'}
}

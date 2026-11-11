param(
    [string]$Output='build/dvrp-layered/performance',
    [string]$Cases='c101:15,c101:20,r101:20,r101:50,rc101:20,c201:15',
    [int]$Repeats=3,
    [double]$Seconds=30,
    [string]$Modes='rf-plain,rf-bucket,arc-plain,arc-bucket',
    [string]$Exe='build/dvrp-refactor/Release/dvrp_refactor_test.exe',
    [switch]$FrozenCheck
)
# Serial OFF/ON experiment. All generated files are under build; no production input is edited.
$ErrorActionPreference='Stop'
$root=(Get-Location).Path;$inv=[Globalization.CultureInfo]::InvariantCulture
[Threading.Thread]::CurrentThread.CurrentCulture=$inv
$utf8=New-Object Text.UTF8Encoding($false)
$out=[IO.Path]::GetFullPath((Join-Path $root $Output))
if(!$out.StartsWith((Join-Path $root 'build')+[IO.Path]::DirectorySeparatorChar)) {throw 'Output must be below build/'}
if(Test-Path -LiteralPath $out) {throw 'Use a new output directory; evidence is never overwritten'}
if($Seconds -lt 2 -or $Seconds -gt 300 -or $Repeats -lt 1) {throw 'Invalid budget/repeats'}
[IO.Directory]::CreateDirectory($out)|Out-Null
$exePath=(Resolve-Path -LiteralPath $Exe).Path
$frozen=(Join-Path $root 'build/dvrp-layered/baseline/dvrp_refactor_test.exe')
$git=@('-c',('safe.directory='+$root.Replace('\','/')),'-c','core.autocrlf=false')
function Json($path,$object){[IO.File]::WriteAllText($path,($object|ConvertTo-Json -Depth 8),$utf8)}
function Fields($line){$f=@{};foreach($m in [regex]::Matches($line,'(\w+)=("(?:\\.|[^"\\])*"|\S+)')){$f[$m.Groups[1].Value]=$m.Groups[2].Value};return $f}
function Distance($a,$b){$x=$a[1]-$b[1];$y=$a[2]-$b[2];$r=[single][Math]::Sqrt([double][single]($x*$x+$y*$y));return [Math]::Floor(10*([double]$r+1e-6))/10}
$before=@{};foreach($path in (& git @git ls-files -- packages reference/dvrp reference/instance packages_dvrp/application/dvrp/instance)){
    if(Test-Path -LiteralPath $path -PathType Leaf){$before[$path]=(Get-FileHash -LiteralPath $path).Hash}}
Json (Join-Path $out 'protected-before.json') $before
Json (Join-Path $out 'metadata.json') @{head=(& git @git rev-parse HEAD);diff=(& git @git diff --stat|Out-String);cases=$Cases;modes=$Modes;repeats=$Repeats;
    wallLimit=$Seconds;internalLimit=$Seconds-1;exe=$exePath;exeHash=(Get-FileHash -LiteralPath $exePath).Hash;sequential=$true;knownUpperBound=$false;
    lightSeconds=.25;heavySeconds=1;lightLabels=5000;heavyLabels=20000;hardLabels=200000;batch=16;cpu=$env:PROCESSOR_IDENTIFIER;power=(powercfg /getactivescheme|Out-String)}
$all=New-Object 'System.Collections.Generic.List[object]'
try {
foreach($case in $Cases.Split(',')){
    $parts=$case.Split(':');$family=$parts[0];$n=[int]$parts[1]
    $external=$family -eq 'external20'
    if($external){if($n -ne 20){throw 'external20 has exactly 20 customers'};$fixture='external20'}else{
    $source=Join-Path $root ('reference/instance/solomon-100/In/'+$family+'.txt')
    $lines=[IO.File]::ReadAllLines($source);$rows=@();$rowText=@();$first=-1;$cap=0.0
    for($i=0;$i -lt $lines.Length;++$i){$p=@($lines[$i].Trim() -split '\s+');if($p.Count -eq 7 -and $p[0] -match '^\d+$'){
        if($first -lt 0){$first=$i};$rowText+=$lines[$i].Trim();$rows+=,@($p|ForEach-Object {[double]::Parse($_,$inv)})
    }elseif($first -lt 0 -and $p.Count -eq 2 -and $p[0] -match '^\d+$'){$cap=[double]$p[1]}}
    if($rows.Count -ne 101 -or $n -lt 1 -or $n -gt 100 -or $cap -le 0){throw 'Invalid fixture'}
    $fixture=Join-Path $out ($family+'-'+$n+'.txt');$text=@($lines[0..($first-1)])
    for($i=0;$i -lt $text.Count;++$i){if($text[$i] -match 'CUST\s+NO'){$text[$i]+=' DISCLOSURE_TIME'}}
    for($i=0;$i -le $n;++$i){if($rows[$i][0] -ne $i){throw 'Unexpected customer IDs'};$text+=($rowText[$i]+' 0')}
    [IO.File]::WriteAllLines($fixture,$text,$utf8)
    }
    foreach($mode in $Modes.Split(',')){for($repeat=1;$repeat -le $Repeats;++$repeat){
        $profiles=if($repeat%2){@('off','on')}else{@('on','off')};if($FrozenCheck -and $repeat -eq 1){$profiles=@('frozen')+$profiles}
        foreach($profile in $profiles){
            $key="$family-$n-$mode-$profile-$repeat";$m=$mode.Split('-');$pi=New-Object Diagnostics.ProcessStartInfo
            $pi.FileName=if($profile -eq 'frozen'){$frozen}else{$exePath}
            $verb=if($profile -eq 'frozen'){'performance-scale'}else{'performance-layered'}
            $pi.Arguments=$verb+' "'+$fixture+'" '+($Seconds-1).ToString($inv)+' '+$m[0]+' '+$m[1]
            if($profile -ne 'frozen'){$pi.Arguments+=' '+$profile}
            $pi.WorkingDirectory=$out;$pi.UseShellExecute=$false;$pi.CreateNoWindow=$true;$pi.RedirectStandardOutput=$true;$pi.RedirectStandardError=$true
            $p=New-Object Diagnostics.Process;$p.StartInfo=$pi;$clock=[Diagnostics.Stopwatch]::StartNew();[void]$p.Start()
            Json (Join-Path $out 'active.json') @{case=$key;pid=$p.Id;started=[DateTime]::Now.ToString('o')}
            $stdout=$p.StandardOutput.ReadToEndAsync();$stderr=$p.StandardError.ReadToEndAsync();$reason=$null;$peak=0L
            try{while(!$p.WaitForExit(50)){$p.Refresh();$peak=[Math]::Max($peak,$p.PeakWorkingSet64);if($clock.Elapsed.TotalSeconds -ge $Seconds -or $p.PrivateMemorySize64 -gt 6GB){$reason='ExternalLimit';$p.Kill();$p.WaitForExit();break}}
                $p.WaitForExit();$clock.Stop();$log=$stdout.Result;$err=$stderr.Result;$exit=$p.ExitCode
            }finally{if(!$p.HasExited){$p.Kill();$p.WaitForExit()};$p.Dispose()}
            [IO.File]::WriteAllText((Join-Path $out ($key+'.log')),$log,$utf8);[IO.File]::WriteAllText((Join-Path $out ($key+'.err')),$err,$utf8)
            $s=Fields ([regex]::Match($log,'(?m)^SOLVE .*$').Value)
            $r=[ordered]@{family=$family;n=$n;mode=$mode;profile=$profile;repeat=$repeat;status=$s.status;exitCode=$exit;wallSeconds=$clock.Elapsed.TotalSeconds;peakMiB=$peak/1MB;validated=$false}
            foreach($field in @('seconds','ub','lb','nodes_solved','pricing_calls','labels','dominance_checks','cg_iterations','added_columns','graph_seconds','search_seconds','lp_seconds','light_calls','heavy_calls','exact_calls','light_seconds','heavy_seconds','exact_seconds')){
                $r[$field]=if($s.ContainsKey($field) -and $s[$field] -ne 'null'){[double]::Parse($s[$field],$inv)}else{$null}}
            if($reason){$r.status=$reason}
            $routeLines=[regex]::Matches($log,'(?m)^ROUTE .*$');$seen=@{};$cost=0.0
            if($external -and $routeLines.Count -gt 0){
                $starts=@{};foreach($line in $routeLines){$f=Fields $line.Value;$seq=$f.customers.Trim('[',']');$k=[int]$f.start
                    if($k -ne 0){if($k -lt 200 -or $k -gt 205 -or $starts.ContainsKey($k) -or $seq){throw 'Invalid external return'};$starts[$k]=$true;continue}
                    if($seq -notmatch '^\d+$'){throw 'Origin route must serve one customer (Q=1)'};$id=[int]$seq
                    if($id -lt 100 -or $id -gt 138 -or $id%2 -ne 0 -or $seen.ContainsKey($id)){throw 'Invalid external20 coverage'};$seen[$id]=$true;$cost+=2
                }
                if($seen.Count -ne 20 -or $starts.Count -ne 6 -or $null -eq $r.ub -or [Math]::Abs($cost-$r.ub) -gt 1e-5){throw 'external20 coverage/cost mismatch'};$r.validated=$true
            }elseif($routeLines.Count -gt 0){foreach($line in $routeLines){$f=Fields $line.Value;if($f.start -ne '0'){throw 'Unexpected external start'}
                $ids=@($f.customers.Trim('[',']').Split(',')|ForEach-Object {[int]$_});$prev=$rows[0];$time=0.0;$load=0.0
                foreach($id in $ids){if($id -lt 1 -or $id -gt $n -or $seen.ContainsKey($id)){throw 'Invalid coverage'};$seen[$id]=$true;$c=$rows[$id];$d=Distance $prev $c;$cost+=$d;$load+=$c[3];$time=[Math]::Max($time+$d,$c[4]);
                    if($load -gt $cap+1e-6 -or $time -gt $c[5]+1e-6){throw 'Capacity/time violation'};$time+=$c[6];$prev=$c}
                $d=Distance $prev $rows[0];$cost+=$d;if($time+$d -gt $rows[0][5]+1e-6){throw 'Late return'}}
                if($seen.Count -ne $n -or $null -eq $r.ub -or [Math]::Abs($cost-$r.ub) -gt 1e-5){throw 'Coverage/cost mismatch'};$r.validated=$true}
            if($r.status -eq 'Optimal' -and (!$r.validated -or $exit -ne 0)){throw 'Invalid optimal status'}
            if(!$r.status -or $r.status -eq 'Error'){throw "Process failure $key $err"}
            # Group-Object does not adapt OrderedDictionary keys as properties.
            # Store objects, otherwise different input cases collapse into one group.
            $all.Add([pscustomobject]$r);[IO.File]::AppendAllText((Join-Path $out 'results.jsonl'),(($r|ConvertTo-Json -Compress)+[Environment]::NewLine),$utf8)
            Write-Output "$key $($r.status) seconds=$($r.seconds) UB=$($r.ub) exact=$($r.exact_calls)"
        }
    }}
}
foreach($group in ($all|Group-Object family,n)){
    $optimal=@($group.Group|Where-Object status -eq 'Optimal');if($optimal.Count){$best=$optimal[0].ub
        foreach($r in $group.Group){if(($r.status -eq 'Optimal' -and [Math]::Abs($r.ub-$best) -gt 1e-5) -or ($null -ne $r.lb -and $r.lb -gt $best+1e-5) -or ($r.validated -and $r.ub -lt $best-1e-5)){throw 'Objective/bound disagreement'}}}}
Json (Join-Path $out 'summary.json') @{runs=$all.Count;validated=@($all|Where-Object validated).Count;completed=$true}
} finally {
    $changed=@();foreach($path in $before.Keys){if(!(Test-Path -LiteralPath $path) -or (Get-FileHash -LiteralPath $path).Hash -ne $before[$path]){$changed+=$path}}
    Json (Join-Path $out 'protected-check.json') @{files=$before.Count;changed=$changed}
    if($changed.Count){throw 'Protected sources/inputs changed'}
}

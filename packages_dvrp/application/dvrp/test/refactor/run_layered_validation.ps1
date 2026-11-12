param(
    [string]$Output='build/dvrp-layered/final-validation',
    [string]$AsanRuntime='C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Tools/MSVC/14.44.35207/bin/Hostx64/x64'
)
# Rebuild the documented, already-configured matrix. Run AFTER serial benchmarks.
$ErrorActionPreference='Stop'
$root=(Get-Location).Path;$out=[IO.Path]::GetFullPath((Join-Path $root $Output))
if(!$out.StartsWith((Join-Path $root 'build')+[IO.Path]::DirectorySeparatorChar)){throw 'Output must be under build/'}
if(Test-Path -LiteralPath $out){throw 'Use a fresh output directory'}
[IO.Directory]::CreateDirectory($out)|Out-Null
foreach($entry in @(@('dvrp-refactor','Release'),@('dvrp-refactor','Debug'),@('dvrp-refactor-default','Release'),@('dvrp-refactor-nosolver','Release'),@('dvrp-refactor-asan','Release'),@('dvrp-refactor-standalone','Release'))){
    $name=$entry[0];$config=$entry[1];$dir=Join-Path $root ('build/'+$name);$key=$name+'-'+$config
    if(!(Test-Path (Join-Path $dir 'CMakeCache.txt'))){throw 'Configure the documented build matrix first'}
    Copy-Item -LiteralPath (Join-Path $dir 'CMakeCache.txt') -Destination (Join-Path $out ($key+'-cache.txt'))
    & cmake --build $dir --config $config --parallel 6 > (Join-Path $out ($key+'-build.log')) 2>&1
    if($LASTEXITCODE -ne 0){throw "Build failed: $key"}
    if($name -eq 'dvrp-refactor-standalone'){continue}
    $oldPath=$env:PATH
    try{
        if($name -eq 'dvrp-refactor-asan'){
            if(!(Test-Path -LiteralPath (Join-Path $AsanRuntime 'clang_rt.asan_dynamic-x86_64.dll'))){throw 'MSVC ASAN runtime missing'}
            $env:PATH=$AsanRuntime+';'+$env:PATH
        }
        & ctest --test-dir $dir -C $config --output-on-failure --timeout 300 > (Join-Path $out ($key+'-ctest.log')) 2>&1
        if($LASTEXITCODE -ne 0){throw "CTest failed: $key"}
        Get-Content (Join-Path $out ($key+'-ctest.log')) -Tail 4
    }finally{$env:PATH=$oldPath}
}
$exe=Join-Path $root 'build/dvrp-refactor-standalone/Release/dvrp_solve.exe'
$fixture=Join-Path $root 'packages_dvrp/application/dvrp/test/simulation/fixtures/three_events.txt'
foreach($strategy in @('rf','arc','arc-undirected','arc-aggregate','arc-undirected-aggregate')){foreach($backend in @('plain','bucket')){
    $log=Join-Path $out ('standalone-'+$strategy+'-'+$backend+'.log')
    & $exe $fixture --branching $strategy --pricing $backend --stage-seconds 10 > $log 2>&1
    if($LASTEXITCODE -ne 0){throw 'Standalone CLI failed'}
    $summary=Select-String -Path $log -Pattern '^SUMMARY status=Completed.*actual_distance=28(?:\s|$)'
    if(!$summary){throw 'Standalone dynamic distance/status mismatch'}
    Write-Output $summary.Line
}}
& (Join-Path $root 'build/dvrp-refactor/Release/dvrp_layered_cg_test.exe') dynamic > (Join-Path $out 'dynamic-performance.log') 2>&1
if($LASTEXITCODE -ne 0){throw 'Dynamic on/off comparison failed'}
Write-Output 'Validation matrix and 24 dynamic comparisons completed.'

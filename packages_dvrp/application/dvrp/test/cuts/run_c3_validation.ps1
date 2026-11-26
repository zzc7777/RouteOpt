param([ValidateSet('full','default','nosolver','asan','solver-asan','production')][string]$Mode='full',
 [string]$Output='build/cuts-c3-20261118', [string]$BuildRoot='build/cuts-c2-20261118')
$ErrorActionPreference='Stop'
$root=(Resolve-Path (Join-Path $PSScriptRoot '../../../../..')).Path
if(-not(Test-Path -LiteralPath (Join-Path $root 'AGENTS.md'))){throw 'Not the repository root'}
Set-Location -LiteralPath $root
$out=Join-Path $root $Output
New-Item -ItemType Directory -Path $out -Force | Out-Null
# Reuse compiled C2 dependency objects; CMake regenerates and rebuilds changed sources.
$path="$BuildRoot/$Mode"
$args=@('-S','packages_dvrp/application/dvrp','-B',$path,'-G','Visual Studio 17 2022','-A','x64')
if($Mode -eq 'full'){foreach($x in @('REFERENCE_SOLVER','RMP_TESTS','PRICING_TESTS','ROOT_CG_TESTS','BRANCHING_TESTS','BRANCHING_CG_TESTS','BP_TESTS','BP_SOLVER_TESTS','SOLVER','SIMULATION_TESTS')){$args+="-DDVRP_BUILD_$x=ON"}}
if($Mode -in @('nosolver','asan')){foreach($x in @('PRICING_TESTS','BRANCHING_TESTS','BP_TESTS')){$args+="-DDVRP_BUILD_$x=ON"}}
if($Mode -eq 'solver-asan'){$args+='-DDVRP_BUILD_ROOT_CG_TESTS=ON';$args+='-DDVRP_BUILD_BP_SOLVER_TESTS=ON'}
if($Mode -eq 'production'){$args+='-DBUILD_TESTING=OFF';$args+='-DDVRP_BUILD_SOLVER=ON'}
if($Mode -in @('full','solver-asan','production')){$args+='-DCPLEX_ROOT=D:/Applications/Development Tools/CPLEX_Studio221/cplex'}
if($Mode -in @('asan','solver-asan')){
 $env:PATH='C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC\14.44.35207\bin\Hostx64\x64;'+$env:PATH
 $args+='-DCMAKE_CXX_FLAGS=/DWIN32 /D_WINDOWS /GR /EHsc /fsanitize=address /Zi /MP2';$args+='-DCMAKE_EXE_LINKER_FLAGS=/DEBUG'
}else{$args+='-DCMAKE_CXX_FLAGS=/DWIN32 /D_WINDOWS /GR /EHsc /MP2'}
& cmake @args 2>&1 | Tee-Object -FilePath "$out/$Mode-configure.log"
if($LASTEXITCODE){exit $LASTEXITCODE}
$configs=@('Release');if($Mode -eq 'full'){$configs+='Debug'}
foreach($config in $configs){
 $build=@('--build',$path,'--config',$config,'-j','4');if($Mode -eq 'solver-asan'){$build+=@('--target','dvrp_cut_cg_test','dvrp_cut_bp_test')}
 & cmake @build 2>&1 | Tee-Object -FilePath "$out/$Mode-$config-build.log"
 if($LASTEXITCODE){exit $LASTEXITCODE};if($Mode -eq 'production'){continue}
 $test=@('--test-dir',$path,'-C',$config,'--output-on-failure','--output-log',"$out/$Mode-$config-tests.log",'-j','2')
 if($Mode -eq 'solver-asan'){$test+=@('-R','^dvrp_cut_(cg|bp)_')}
 & ctest @test
 if($LASTEXITCODE){exit $LASTEXITCODE}
}
if($Mode -eq 'production'){
 $program=(Resolve-Path "$path/Release/dvrp_solve.exe").Path
 $fixtures=(Resolve-Path packages_dvrp/application/dvrp/test/simulation/fixtures).Path
 $reader=(Resolve-Path packages_dvrp/application/dvrp/test/fixtures).Path
 foreach($case in @('success','help','arguments','input','infeasible','limits')){
  & cmake "-DPROGRAM=$program" "-DFIXTURES=$fixtures" "-DREADER_FIXTURES=$reader" "-DCASE=$case" -P packages_dvrp/application/dvrp/test/simulation/check_cli.cmake
  if($LASTEXITCODE){exit $LASTEXITCODE}
  "PASS production CLI $case" | Tee-Object -FilePath "$out/production-cli.log" -Append
 }
}

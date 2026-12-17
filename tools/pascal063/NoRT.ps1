param([Parameter(Mandatory)]$Pack,[Parameter(Mandatory)]$Dxc,[switch]$IncludeIrradiance)
$ErrorActionPreference='Stop'
function Flags($file){
 $b=[IO.File]::ReadAllBytes($file)
 for($i=0;$i -lt [BitConverter]::ToUInt32($b,28);$i++){
  $off=[BitConverter]::ToUInt32($b,32+4*$i)
  if([Text.Encoding]::ASCII.GetString($b,$off,4) -eq 'SFI0'){return [BitConverter]::ToUInt64($b,$off+8)}
 }
 return 0
}
$names=Get-Content "$PSScriptRoot/pascal49.txt"|ForEach-Object {Split-Path $_ -Leaf}
if($IncludeIrradiance){$names+="f607780aa8e502d0.compute.dxil"}
$jobs=foreach($name in $names){
 $source="$Pack-src/"+[IO.Path]::ChangeExtension($name,'hlsl')
 $s=[IO.File]::ReadAllText($source)
 $s=$s -replace 'RayQuery<[^>;]+>', 'NoRayQuery'
 $s=$s -replace '(?:uniform\s+)?RaytracingAccelerationStructure\s+(\w+)\s*:\s*register\([^)]+\);','static const uint $1 = 0u;'
 $temp="$source.nr.hlsl"
 [IO.File]::WriteAllText($temp,('#include "no_ray_query.hlsli"'+[Environment]::NewLine+$s))
 foreach($dir in '','heap-2097152'){
  $base="$Pack/$dir/$name"
  if(!(Test-Path $base)){continue}
  $to="$Pack/$dir/no-rt/$name"
  if((Flags $base) -band 0x100000 -and !(Test-Path $to)){
   [pscustomobject]@{src=$temp;out=$to;wide=[bool]$dir}
  }
 }
}
$jobs|ForEach-Object -Parallel {
 $d=$using:Dxc
 $to=$_.out
 $heap=if($_.wide){2097152}else{1000000}
 & $d -T cs_6_6 -E main -HV 2021 -O3 -Qstrip_reflect -Qstrip_debug -DLARP_NO_RT_SHADOWS=1 "-DLARP_VIEW_HEAP_SIZE=$($heap)u" $_.src -Fo "$to.part" > "$to.log" 2>&1
 if($LASTEXITCODE){throw "DXC error $to"}
 [IO.File]::Move("$to.part",$to)
 if(!(Get-Item "$to.log").Length){Remove-Item -LiteralPath "$to.log"}
} -ThrottleLimit 4
foreach($j in $jobs){if(!(Test-Path $j.out)){throw "missing $($j.out)"}}
foreach($name in $names){
 foreach($dir in '','heap-2097152'){
  $p="$Pack/$dir/$name"
  if(!(Test-Path $p)){if(!$dir){throw "missing $name"};continue}
  if(Test-Path "$Pack/$dir/no-rt/$name"){$p="$Pack/$dir/no-rt/$name"}
  if((Flags $p) -band 0x140000){throw "incompatible $p"}
 }
}
"Added $($jobs.Count) non-DXR variants; checked $($names.Count) keys"

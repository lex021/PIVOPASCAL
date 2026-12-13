param([Parameter(Mandatory)]$BasePack,[Parameter(Mandatory)]$Out,[Parameter(Mandatory)]$Dxc)
$ErrorActionPreference='Stop'
$root=Split-Path (Split-Path $PSScriptRoot)
$src=Join-Path $root 'shaders/replace'
if(Test-Path $Out){throw 'Use a fresh output directory'}
Copy-Item -LiteralPath $BasePack -Destination $Out -Recurse
$tmp="$Out-src"
Copy-Item -LiteralPath $src -Destination $tmp -Recurse
$ids=Get-Content "$PSScriptRoot/pascal49.txt"
foreach($rel in $ids){
 $f=Join-Path $tmp ([IO.Path]::ChangeExtension((Split-Path $rel -Leaf),'hlsl'))
 $s=[IO.File]::ReadAllText($f)
 # Preserve binary16 storage bits. Conversion rounds directly from the original FP32 expression.
 $s=$s.Replace('asuint16(float16_t(', 'uint(f32tof16(')
 [IO.File]::WriteAllText($f,$s)
}
foreach($f in Get-ChildItem "$PSScriptRoot/vodka/*.hlsl"){
 Copy-Item $f.FullName $tmp
 $ids+=[IO.Path]::ChangeExtension($f.Name,'dxil')
}
$jobs=foreach($file in $ids){
 $name=Split-Path $file -Leaf
 foreach($dir in '','no-rt','heap-2097152','heap-2097152/no-rt','rt-counts','rt-counts/heap-2097152'){
  $target=Join-Path "$Out/$dir" $name
  if((Test-Path -LiteralPath $target) -or ($file -eq $name -and (!$dir -or ($dir -eq "heap-2097152" -and (Test-Path "$PSScriptRoot/vodka/$([IO.Path]::ChangeExtension($name,'hlsl'))"))))){
   [pscustomobject]@{destination=$target;dir=$dir;name=$name}
  }
 }
}
$jobs|ForEach-Object -Parallel {
 $d=$using:Dxc
 $file=Join-Path $using:tmp ([IO.Path]::ChangeExtension($_.name,'hlsl'))
 $flags=@('-T','cs_6_6','-E','main','-HV','2021','-O3','-Qstrip_reflect','-Qstrip_debug')
 if($_.dir -like '*no-rt*'){$flags+='-DLARP_NO_RT_SHADOWS=1'}
 if($_.dir -like '*rt-counts*'){$flags+='-DLARP_RT_COUNTS=1'}
 if($_.dir -like '*2097152*'){$flags+='-DLARP_VIEW_HEAP_SIZE=2097152u'}else{$flags+='-DLARP_VIEW_HEAP_SIZE=1000000u'}
 $to=$_.destination
 & $d @flags $file -Fo "$to.part" > "$to.log" 2>&1
 if($LASTEXITCODE){throw "DXC error $to"}
 $bytes=[IO.File]::ReadAllBytes("$to.part")

 for($i=0;$i -lt [BitConverter]::ToUInt32($bytes,28);$i++){
  $off=[BitConverter]::ToUInt32($bytes,32+4*$i)
  if([Text.Encoding]::ASCII.GetString($bytes,$off,4) -eq 'SFI0' -and ([BitConverter]::ToUInt64($bytes,$off+8) -band 0x40000)){throw "native16 $to"}
 }
 [IO.File]::Move("$to.part",$to,$true)
 if((Get-Item "$to.log").Length -eq 0){Remove-Item -LiteralPath "$to.log"}
} -ThrottleLimit 5
if(Get-ChildItem $Out -Recurse -Filter '*.part'){throw 'Incomplete pack'}
"Compiled $($jobs.Count) variants for $($ids.Count) entries"

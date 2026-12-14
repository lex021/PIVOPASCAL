param([Parameter(Mandatory=$true)][string]$Log)
$ErrorActionPreference='Stop'
$groups=@{}
$bad=0
foreach($line in [IO.File]::ReadLines((Resolve-Path -LiteralPath $Log).Path)){
 if(!$line.Contains('visibility sample')){continue}
 $item=@{}
 foreach($m in [regex]::Matches(($line -replace '\x1b\[[0-9;]*m',''), '(\w+)="?([\w.-]+)')){
  $item[$m.Groups[1].Value]=$m.Groups[2].Value
 }
 if(@('path','targets','shader','primitives','clip_in','clip_out','vs','ps','cs','counted').Where({!$item.ContainsKey($_)}).Count){$bad++;continue}
 $key="$($item.path)/$($item.targets)/$($item.shader)/$($item.counted)"
 if(!$groups.ContainsKey($key)){
  $groups[$key]=[pscustomobject]@{Path=$item.path;Targets=[int]$item.targets;Stage=$item.shader;Counted=$item.counted;Samples=0;Empty=0;ClippedToZero=0;Primitives=0L;ClipIn=0L;ClipOut=0L;VS=0L;PS=0L;CS=0L}
 }
 $g=$groups[$key]
 $g.Samples++
 if([long]$item.primitives -eq 0){$g.Empty++}
 if([long]$item.clip_in -gt 0 -and [long]$item.clip_out -eq 0){$g.ClippedToZero++}
 $g.Primitives+=[long]$item.primitives
 $g.ClipIn+=[long]$item.clip_in
 $g.ClipOut+=[long]$item.clip_out
 $g.VS+=[long]$item.vs
 $g.PS+=[long]$item.ps
 $g.CS+=[long]$item.cs
}
if($bad){Write-Warning "Malformed visibility samples $bad"}
if(!$groups.Count){Write-Warning 'No samples. Use -VisibilityDiag and allow at least 120 frames.'}
$groups.Values|Sort-Object VS -Descending

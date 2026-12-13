param([string]$Folder,[int]$Top=20,[int]$Windows=24,[string]$ToolRoot=$PSScriptRoot)
$ErrorActionPreference='Stop'
if(!$Folder){$Folder=(Get-ChildItem "$ToolRoot/runs" -Directory|Sort-Object Name -Descending|Select-Object -First 1).FullName}
if(!$Folder){throw "No profile sessions"}
$inv=[Globalization.CultureInfo]::InvariantCulture
$all=@{};$frames=@{};$busy=@{};$missed=0
$files=@(Get-ChildItem -LiteralPath $Folder -Filter '*-q0.csv'|Sort-Object Name -Descending)
if($Windows -gt 0){$files=@($files|Select-Object -First $Windows)}
if(!$files){throw 'No completed windows yet'}
foreach($file in $files){
 foreach($q in 0,1){
  $path=$file.FullName.Replace('-q0.csv',"-q$q.csv")
  if(!(Test-Path -LiteralPath $path)){continue}
  $first=$true
  foreach($row in (Import-Csv -LiteralPath $path)){
   if($first){if(!$q){$missed+=[long]$row.missed_marks_all_queues};$frames[$q]+=[long]$row.frames;$first=$false}
   $key="$q|$($row.kind)|$($row.group)|$($row.path)|$($row.phase)|$($row.program)"
   if(!$all.ContainsKey($key)){$all[$key]=[pscustomobject]@{Queue=$q;Kind=$row.kind;Group=$row.group;Route=$row.path;Phase=$row.phase;Program=$row.program;TotalMs=0.0;Spans=0L;Calls=0L;Indirect=0L;RecordLimit=0L;PeakMs=0.0;PeakWindowMs=0.0}}
   $s=$all[$key];$ms=[double]::Parse($row.ms_frame,$inv)
   $s.TotalMs+=$ms*[long]$row.frames;$s.Spans+=[long]$row.spans;$s.Calls+=[long]$row.calls;$s.Indirect+=[long]$row.indirect_calls;$s.RecordLimit+=[long]$row.max_records_sum
   $s.PeakMs=[Math]::Max($s.PeakMs,[double]::Parse($row.max_span_ms,$inv));$s.PeakWindowMs=[Math]::Max($s.PeakWindowMs,$ms)
   if($row.kind -eq 'pass'){$busy[$q]+=$ms*[long]$row.frames}
  }
 }
}
$rank=foreach($s in $all.Values){
 $q=$s.Queue;$n=$frames[$q]
 [pscustomobject]@{Queue=$q;Kind=$s.Kind;Group=$s.Group;Route=$s.Route;Phase=$s.Phase;Program=$s.Program;MsFrame=[math]::Round($s.TotalMs/$n,6);BusyPct=if($s.Kind -ne 'gap' -and $busy[$q]){[math]::Round(100*$s.TotalMs/$busy[$q],4)};MeanSpanMs=[math]::Round($s.TotalMs/[Math]::Max(1L,$s.Spans),7);MaxSpanMs=$s.PeakMs;MaxWindowMsFrame=$s.PeakWindowMs;Calls=$s.Calls;CallsFrame=[math]::Round($s.Calls/$n,3);Spans=$s.Spans;IndirectCalls=$s.Indirect;MaxRecordsSum=$s.RecordLimit;Frames=$n}
}
$rank=@($rank|Sort-Object MsFrame -Descending)
$rank|Export-Csv "$Folder/ranking.csv" -NoTypeInformation -Encoding UTF8
"Windows $($files.Count), graphics frames $($frames[0]), missed marks $missed"
$rank|Where-Object Kind -eq 'group'|Select-Object -First 12 Queue,Group,MsFrame,BusyPct,CallsFrame|Format-Table
if($Top -le 0){return}
$ids=@($rank|Where-Object Kind -eq 'shader_inclusive'|Select-Object -First $Top)
if(!$ids){return}
$work=Join-Path $Folder 'analysis';New-Item -ItemType Directory -Force $work|Out-Null
$ids|ForEach-Object {$h=$_.Program.Split(' ')[-1];if($h -match '^[a-f0-9]{16}$'){"$h $h"}}|Set-Content "$work/pairs.txt" -Encoding ascii
$dxc=(Get-ChildItem 'C:/Program Files (x86)/Windows Kits/10/bin/*/x64/dxc.exe'|Sort-Object FullName|Select-Object -Last 1).FullName
$env:LARP_CORNER_PIXEL='1';$env:LARP_HOST_FLOAT='1'
Push-Location $work
try {
 $map=@{}
 & "$ToolRoot/corner-prep.exe" "$work/dxil" |ForEach-Object {if($_ -match '^([0-9a-f]{16}) \w+ ([0-9a-f]{32})_'){$map[$Matches[1]]=$Matches[2]}}
 if($LASTEXITCODE){throw "extractor failed $LASTEXITCODE"}
 $analysis=foreach($s in $ids){
   $h=$s.Program.Split(' ')[-1];$src="dxil/$($map[$h]).ps.dxil";$mode='offline translation'
   $replacement="$ToolRoot/bin/shader-replace/$h.compute.dxil"
   if(Test-Path "$ToolRoot/bin/shader-replace/no-rt/$h.compute.dxil"){$replacement="$ToolRoot/bin/shader-replace/no-rt/$h.compute.dxil"}
   if(Test-Path $replacement){$src=$replacement;$mode='replacement candidate'}
   if(!(Test-Path $src)){[pscustomobject]@{Program=$s.Program;MsFrame=$s.MsFrame;Source='missing';Loads=$null;Samples=$null;Barriers=$null;Wave=$null;Branches=$null;Discard=$null;DuplicateLoads=$null;GroupShared=$null;Candidates=''};continue}
   $ll=@(& $dxc -dumpbin $src)
   if($LASTEXITCODE){throw "DXC rejected $h"}
   $loads=@($ll -match 'call .*@dx.op.(rawBufferLoad|bufferLoad|textureLoad|cbufferLoad)')
   $dup=@($loads|ForEach-Object {$_ -replace '^.*? = ',''}|Sort-Object -Unique)
   $sample=@($ll -match 'call .*@dx.op.(sample|textureGather)').Count
   $bar=@($ll -match 'call .*@dx.op.barrier').Count;$wave=@($ll -match 'call .*@dx.op.wave').Count
   $hints=@();if($loads.Count -gt $dup.Count){$hints+='review repeated load operands and intervening writes'};if($sample -ge 10){$hints+='texture sampling'};if($bar){$hints+='check barrier dependencies'};if($wave){$hints+='wave operations'}
   [pscustomobject]@{Program=$s.Program;MsFrame=$s.MsFrame;Source=$mode;Loads=$loads.Count;Samples=$sample;Barriers=$bar;Wave=$wave;Branches=@($ll -match '^\s*br i1').Count;Discard=@($ll -match 'call .*@dx.op.discard').Count;DuplicateLoads=($loads.Count-$dup.Count);GroupShared=[bool]($ll -match 'addrspace\(3\)');Candidates=$hints -join ', '}
 }
 $analysis|Export-Csv "$Folder/dxil.csv" -NoTypeInformation -Encoding UTF8
 $analysis|Select-Object -First 8 Program,MsFrame,Loads,Samples,Barriers,Wave|Format-Table
}finally{Pop-Location}

param([string]$Source,[string]$Dest)
$ErrorActionPreference='Stop'
$tool="$Source/conv/target/debug/meshemu-conv.exe"
$pairs=Get-Content "$Source/graphics.txt"
$ready=foreach($f in Get-ChildItem "$Source/out/*.cv11.ll"){
 $id=$f.Name.Split('.')[0]
 $s=[IO.File]::ReadAllText($f.FullName).Replace("`r","")
 $mid=$s.IndexOf("emu.mid:")
 if($mid -lt 0 -or $s -match 'call .*@dx.op.(wave|quad|atomic|barrier|textureStore|rawBufferStore|bufferStore)|\bvolatile\b'){continue}
 $pre=$s.Substring(0,$mid)
 $stores=[regex]::Matches($pre,'(?m)^  store i32 ([^,]+), i32\* %emu\.pnp, align 4$')
 if($stores.Count -ne 2 -or $stores[0].Groups[1].Value -ne '0' -or !$s.Contains('br i1 %emu.live, label %emu.sel, label %emu.cull')){continue}
 $m=$stores[1];$n=$m.Groups[1].Value
 $before=$pre.Substring(0,$m.Index+$m.Length)
 $labels=[regex]::Matches($before,'(?m)^(a\.[\w.$-]+):')
 if(!$labels.Count){continue}
 $block=$labels[-1].Groups[1].Value
 $tail=$s.Substring($before.Length)
 # No backedge to any earlier block, so np cannot change on this path.
 $seen=@{};foreach($label in $labels){$seen[$label.Groups[1].Value]=$true}
 $loop=$false
 foreach($jump in [regex]::Matches($tail,'label %(a\.[\w.$-]+)')){if($seen.ContainsKey($jump.Groups[1].Value)){$loop=$true;break}}
 if($loop){continue}
 $pattern='(?m)(?<=, )%'+[regex]::Escape($block)+'(?=\s*\])'
 $tail=[regex]::Replace($tail,$pattern,'%emu.inrange')
 $text=$before+"`n  %emu.within = icmp ult i32 %emu.p, $n`n  br i1 %emu.within, label %emu.inrange, label %emu.cull`nemu.inrange:"+$tail
 $out="$Dest/out/$id.cv11"
 [IO.File]::WriteAllText("$out.ll",$text)
 & $tool asm "$out.ll" "$out.dxil" |Out-Null
 if($LASTEXITCODE){throw "assembly $id"}
 $row=@($pairs|Where-Object {$_.Contains("$id.cv11.dxil")})
 if($row.Count -ne 1){throw $id}
 "$out.dxil|"+$row[0].Split('|')[1]
}
$ready|Set-Content "$Dest/guard.txt" -Encoding ascii
$ready.Count
if($ready.Count){& "$Source/../pair.exe" "$Dest/guard.txt" > "$Dest/guard.log";Get-Content "$Dest/guard.log" -Tail 1}
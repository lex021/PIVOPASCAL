param([string]$Reference,[string]$Hybrid)
$ErrorActionPreference='Stop'
function VertexStores($file,$unit,$stride){
    $offsets=@{};$mul=@{};$seen=0
    foreach($line in [IO.File]::ReadLines($file)){
        if($line -match '^  (%emu\.t\d+) = mul i32 ([^,]+), (\d+)$'){$mul[$Matches[1]]=@($Matches[2],[int]$Matches[3])}
        elseif($line -match '^  (%emu\.t\d+) = add i32 %emu.vb, (%emu\.t\d+)$'){
            $v,$pitch=$mul[$Matches[2]]
            if($pitch -ne $unit){throw "bad vertex pitch $pitch vs $unit in $file"}
            $offsets[$Matches[1]]=@($v,0)
        }elseif($line -match '^  (%emu\.t\d+) = add i32 (%emu\.t\d+), (\d+)$' -and $offsets.ContainsKey($Matches[2])){
            $offsets[$Matches[1]]=@($offsets[$Matches[2]][0],[int]$Matches[3])
        }elseif($line -match 'rawBufferStore\.(\w+)\(i32 140, %dx.types.Handle %emu.uav, i32 (%emu\.t\d+), i32 undef, (.+), i8 (\d+), i32 \d+\)' -and $offsets.ContainsKey($Matches[2])){
            $v,$off=$offsets[$Matches[2]];$values=$Matches[3].Split(',');$mask=[int]$Matches[4]
            for($i=0;$i -lt 4;$i++){if($mask -band (1 -shl $i)){
                $physical=$off+4*$i
                if($physical -ge $stride*128 -or ($off%$unit+4*$i) -ge $unit){throw "out of plane"}
                $logical=if($unit -eq $stride){$physical}else{[int][Math]::Floor($physical/($unit*128))*$unit+($physical%$unit)}
                if($unit -ne $stride -and ($physical%($unit*128)) -ge $unit){throw "bad lane"}
                "$v $logical $($values[$i].Trim())";$seen++
            }}
        }
    }
    if(!$seen){throw "no stores $file"}
}
foreach($meta in Get-ChildItem "$Hybrid/*.meta10"){
    $id=$meta.BaseName
    $v,$p,$stride,$groups,$base=(Get-Content $meta.FullName -First 1).Split(' ')|ForEach-Object {[int]$_}
    if(!$stride){continue}
    if($v -ne 128){throw "unknown mesh"}
    $unit=if($stride%16){8}else{16}
    $before=@(VertexStores "$Reference/$id.cs10.ll" $stride $stride)
    $after=@(VertexStores "$Hybrid/$id.cs10.ll" $unit $stride)
    if(($before -join '|') -ne ($after -join '|')){throw "Store mismatch $id"}
    $vs=Get-Content "$Hybrid/$id.vs10.hlsl" -Raw
    if(!$vs.Contains("uint vb = $($base/$unit) + (vid & 127u) + (vid >> 7) * $(128*$stride/$unit);")){throw "bad VS"}
    $loads=[regex]::Matches($vs,'r(\d+) = Emu\[vb \+ (\d+)\]')
    if(!$loads.Count){throw "No VS loads"}
    foreach($load in $loads){if([int]$load.Groups[2].Value -ne 128*[int]$load.Groups[1].Value){throw "bad VS row"}}
    "$id $($after.Count) stores, $($loads.Count) rows matched"
}

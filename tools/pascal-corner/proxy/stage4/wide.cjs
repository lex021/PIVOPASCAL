// Read-only without an assembler argument. Never rewrite a shipped capture.
'use strict';
const fs=require('node:fs'),path=require('node:path'),cp=require('node:child_process');
const files=fs.readFileSync(path.join(__dirname,'pairs.h'),'utf8').match(/[a-f0-9]{32}_[a-f0-9]{32}/g);
function compact(cap,cs,replay){
    const inputs=(s,tag,base)=>[...s.matchAll(new RegExp('^  %'+tag+'(\\d+) = add i32 %'+base+', (\\d+)','gm'))];
    const stores=inputs(cap,'inptr','ptr'),loads=inputs(cs,'ip','q23');
    if(!stores.length||stores.length>32||stores.length!==loads.length)return null;
    if(![stores,loads].every(rows=>rows.every((m,i)=>+m[1]===i && +m[2]===4*i)))return null;
    if(!cap.includes('%base0 = shl i32 %index, 9') || !cap.includes('%base = add i32 %base0, 8388608') ||
        !cs.includes('%q17 = add i32 %q16, 8388608') || !cs.includes('%q16 = shl i32 %q10, 9') ||
        !replay.includes('%pixel = and i32 %valM, 16777088'))return null;
    const offsets=inputs(cs,'op','q23');
    if(!offsets.length||offsets.some(m=>+m[2]>124))return null;
    const limit='%fits = icmp ult i32 %index, 8192';
    if(cap.split(limit).length!==2)return null;
    return cap.replace(limit,'%fits = icmp ult i32 %index, 16384');
}
function inspect(dir,assembler,out){
    if(assembler)fs.mkdirSync(out,{recursive:true});
    const dump=f=>cp.execFileSync(process.env.DXC||'dxc.exe',['-dumpbin',f],{encoding:'utf8',maxBuffer:8000000}).replaceAll('\r','');
    const hash=f=>fs.readFileSync(f).subarray(4,20).toString('hex');
    let wide=0,checked=0;
    for(const key of files){
        const base=path.join(dir,key),cap=base+'.capture.dxil',cs=base+'.cs.dxil',replay=base+'.replay.dxil';
        if(![cap,cs,replay].every(f=>fs.existsSync(f)))continue;
        checked++;
        const ir=compact(dump(cap),dump(cs),dump(replay));
        if(!ir)continue;
        ++wide;
        if(!assembler)continue;
        const name=path.join(out,key)+'.wide.'+hash(cap)+'.'+hash(cs);
        if(fs.existsSync(name+'.dxil'))continue;
        const tmp=fs.mkdtempSync(path.join(require('node:os').tmpdir(),'pascal-material-'));
        const stub=path.join(tmp,'capture');
        fs.writeFileSync(stub+'.ll',ir);
        cp.execFileSync(assembler,[stub],{stdio:'inherit'});
        const bytes=fs.readFileSync(stub+'.dxil');
        if(bytes.toString('ascii',0,4)!=='DXBC'||bytes.length!==bytes.readUInt32LE(24))throw Error(key);
        fs.writeFileSync(name+'.dxil',bytes,{flag:'wx'});
        fs.unlinkSync(stub+'.dxil');fs.unlinkSync(stub+'.ll');fs.rmdirSync(tmp);
    }
    console.log({checked,wide,sourceOnly:!assembler});
}
if(require.main===module)inspect(process.argv[2],process.argv[3],process.argv[4]);
module.exports={compact};

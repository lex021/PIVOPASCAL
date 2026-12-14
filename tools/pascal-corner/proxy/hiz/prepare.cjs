// Optimize the title's own reverse-Z pyramid reads. Keep projection, mip,
// valid sample masks, frame data, count writes and barriers unchanged.
'use strict';
const fs=require('node:fs'),path=require('node:path'),crypto=require('node:crypto');
const {execFileSync}=require('node:child_process');
const hashes=['3b471c122be79b3e','fc5e66f8f873d3bb'];
const sha='ce4607ff2ac3d177ff8dbf07c1c1298883bc439d96259ee9e88a8481b2acf481';
function check(ok,msg){if(!ok)throw new Error('Unsupported Hi-Z program: '+msg);}
function transform(input){
    const lines=input.replaceAll('\r','').split('\n');
    const indices=lines.flatMap((l,i)=>l.includes('@dx.op.textureLoad.f32(i32 66')?[i]:[]);
    check(indices.length===64,'expected four 4x4 queries');
    let removed=0;
    for(let i=0;i<lines.length;i++){
        const match=lines[i].match(/^  %early(\d+)Skip = or i1 %early\1Base, %hidden\1$/);
        if(!match)continue;
        // An occluded prefix never proves the remaining texels occluded.
        const k=match[1];
        check(+k%3===2 && lines[i-1].includes('%hidden'+k+' =') &&
              lines[i-5].startsWith('  %early'+k+'Base = or i1 '),'unsafe shortcut');
        lines[i]=lines[i-5].replace('Base =','Skip =');
        lines.fill('',i-5,i);
        ++removed;
    }
    check(removed===4,'bias guards');
    // The existing first quadrant already probes its mandatory corner.
    // In each of the other three quadrants probe the unconditional sample
    // first. A visible result remains visible under every subsequent FMin.
    for(let k=11;k>=0;k--){
        const start=indices[16*Math.floor(k/3)+4*(1+k%3)];
        const label=lines.slice(0,start).reverse().find(l=>/^\w+:/.test(l)).split(':')[0];
        const z=lines.slice(0,start).reverse().find(l=>l.startsWith('  %early'+k+'Visible = fcmp oge float ')).split('float ')[1].split(',')[0];
        const last=lines[start+7].trim().split(' ')[0];
        let end=start+8;
        while(end<lines.length&&!lines[end].startsWith('  br label '))end++;
        const tail=lines.slice(start+8,end).join('\n');
        check(end<start+50 && lines[start+7].includes('extractvalue') &&
              tail.split('\n').some(l=>l.includes('@dx.op.binary.f32(i32 36')&&l.includes('float '+last+')')) &&
              !/atomic|bufferStore|textureStore|barrier/i.test(tail),'mandatory minimum');
        const result=lines[end-1].trim().split(' ')[0];
        check(lines[end-1].includes('bitcast float'),'result');
        const use=lines.findIndex((l,i)=>i>end&&l.includes('[ '+result+', %'+label+' ]'));
        check(use>0 && use<end+12 && lines[use].includes(' = phi i32 '),'merge');
        const name='exactHiZ'+k;
        lines[use]=lines[use].replace('[ '+result+', %'+label+' ]','[ %'+name+'Value, %'+name+'End ]');
        lines.splice(start,end-start,...lines.slice(start+6,start+8),
            '  %'+name+'Hit = fcmp oge float '+z+', '+last,
            '  %'+name+'Bits = bitcast float '+last+' to i32',
            '  br i1 %'+name+'Hit, label %'+name+'End, label %'+name+'Rest',
            name+'Rest:',...lines.slice(start,start+6),tail,
            '  br label %'+name+'End',name+'End:',
            '  %'+name+'Value = phi i32 [ %'+name+'Bits, %'+label+' ], [ '+result+', %'+name+'Rest ]');
    }
    return lines.join('\n');
}
function prepare(pack,dxc){
    return hashes.map(key=>{
        const file=path.join(pack,key+'.compute.dxil');
        check(crypto.createHash('sha256').update(fs.readFileSync(file)).digest('hex')===sha,key);
        const ir=execFileSync(dxc,['-dumpbin',file],{encoding:'utf8',maxBuffer:8000000});
        return {key,ir:transform(ir)};
    });
}
if(require.main===module){
    const [pack,out,assembler]=process.argv.slice(2);
    const shaders=prepare(pack,process.env.DXC||'dxc.exe');
    if(out){
        check(assembler,'assembler required');
        if(fs.existsSync(out)){
            const prev=JSON.parse(fs.readFileSync(out+'.json'));
            check(prev.sha===sha && JSON.stringify(prev.hashes)===JSON.stringify(hashes),'output belongs to a different pack');

        }
        const dst=path.resolve(out),src=fs.realpathSync(pack);
        check(dst.toLowerCase()!==src.toLowerCase() && !dst.toLowerCase().startsWith(src.toLowerCase()+path.sep),'nested output');
        const temp=fs.mkdtempSync(dst+'.tmp-');
        const built=[];
        for(const {key,ir} of shaders){
            const base=path.join(temp,key+'.compute');
            fs.writeFileSync(base+'.ll',ir);
            execFileSync(assembler,[base],{stdio:'inherit'});
            check(fs.statSync(base+'.dxil').size>0,'empty DXIL');
            built.push(base+'.dxil');
        }
        const target=path.join(temp,'pack');
        fs.cpSync(src,target,{recursive:true,filter:f=>!fs.lstatSync(f).isSymbolicLink()});
        for(const f of built)fs.copyFileSync(f,path.join(target,path.basename(f)));
        // Bind the overlay to the inputs from which it was generated.
        fs.writeFileSync(path.join(temp,'source.json'),JSON.stringify({sha,hashes}));
        const backup=dst+'.previous-'+Date.now();
        if(fs.existsSync(dst))fs.renameSync(dst,backup);
        try {
            fs.renameSync(target,dst);
            fs.copyFileSync(path.join(temp,'source.json'),dst+'.json');
        }
        catch(error){
            if(fs.existsSync(backup)&&!fs.existsSync(dst))fs.renameSync(backup,dst);
            throw error;
        }
    }
    console.log('Hi-Z: '+shaders.length+' verified programs, 16 exact probes each. '+(out?'Prepared '+out:'Source check only.'));
}
module.exports={transform,prepare};

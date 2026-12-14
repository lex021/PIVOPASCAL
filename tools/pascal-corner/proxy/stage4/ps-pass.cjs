'use strict';
const fs=require('fs'),p=require('path'),cp=require('child_process');
const {simplify}=require('./pass-opt.cjs'),{schedule}=require('./registers.cjs');
const [early,legacy,dir,asm,limit]=process.argv.slice(2);
for(const [folder,kind] of [[legacy,'cutout'],[early,'early']]){
 const out=p.join(dir,kind);
 fs.mkdirSync(out,{recursive:true});
 let ok=0,bad=0,same=0,removed=0,moved=0;
 for(const f of fs.readdirSync(folder).filter(n=>kind==='early'?n.endsWith('.ll'):n.endsWith('.alpha.dxil'))){
  const src=p.join(folder,f),bin=kind==='early'?src.slice(0,-3)+'.dxil':src;
  const key=kind==='early'?f.slice(0,-3):fs.readFileSync(bin).subarray(4,20).toString('hex');
  const stub=p.join(out,key);
  const ir=(kind==='early'?fs.readFileSync(src,'utf8'):cp.execFileSync('dxc.exe',['-dumpbin',src],{encoding:'utf8',maxBuffer:24<<20})).replaceAll('\r','');
  let code=ir;
  if(!ir.includes('define void @main() {'))throw Error('entry');
  if(!ir.includes('\nv0:')&&!/%v\d+\b/.test(ir))code=ir.replace(/^; <label>:(\d+).*$/gm,'v$1:').replace(/%(\d+)\b/g,'%v$1').replace('define void @main() {','define void @main() {\nv0:');
  const simple=simplify(code),opt=schedule(simple.code,false);
  // Preserve all branches, discard, helper, derivative, sample and output calls.
  const calls=s=>Array.from(s.matchAll(/call .*?@dx\.op\.([\w.]+)\(/g),m=>m[1]).filter(x=>!x.startsWith('loadInput')&&x!=='binary.i32').join('|');
  if(calls(opt.ir)!==calls(code))throw Error('effect order');
  if(simple.count+opt.alu+opt.inputs){
   try{
    fs.writeFileSync(stub+'.ll',opt.ir);
    cp.execFileSync(asm,[stub],{stdio:'pipe'});ok++;removed+=simple.count;moved+=opt.alu+opt.inputs;
   }catch(e){if(++bad===1)console.log(String(e).slice(0,320));fs.copyFileSync(bin,stub+'.dxil');}
  }else{same++;fs.copyFileSync(bin,stub+'.dxil');}
  if(limit&&ok+same+bad>=+limit)break;
 }
 console.log({kind,ok,same,bad,removed,moved});
}

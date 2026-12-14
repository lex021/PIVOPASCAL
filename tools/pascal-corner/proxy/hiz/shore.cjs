'use strict';
// Preserve the game's view-local dispatch, plane constants, shadow views,
// mesh/LOD choice and counters. Never share visibility across cameras.
const fs=require('node:fs'), path=require('node:path'), cp=require('node:child_process');
const crypto=require('node:crypto'), assert=require('node:assert/strict');
// node shore.cjs wave32-hiz shore-fix path/to/assemble.exe
const inputs={...require('./camera-inputs.json'),
  d44aa899b31c6491:{name:'CS_CullWaterPatches',
    sha:'014c38605a182f6b4995a6b07f5f50754dc6dbe3d01c64b51eb47386ac904433',
    tests:['%hz1695 = fcmp oge float %hz991, %hz1694']},
  cbf9b65f2249ba96:{name:'CS_CullWaterPatchesUsingCalmingInfo',
    sha:'7723459f1bc6d4a2630019f43a13a31cef4a5acb600ebef3156f5ec9eba1dabc',
    tests:['%hz3004 = fcmp oge float %hz2297, %hz3003']}
};
function patch(text,{tests}) {
  // Reverse-Z clear depth. Preserve negative sentinels, unordered inputs,
  // pass masks (including inverse validation), frustum and LOD selection.
  for(const t of tests){
    const [,id,z]=t.match(/^(%\w+) = fcmp oge float (%\w+), %\w+$/);
    const line='  '+t+'\n';
    assert.equal(text.split(line).length,2,t);
    text=text.replace(line,'  '+id+' = fcmp oge float '+z+', 0.000000e+00\n');
  }
  return text;
}
function build(src,dst,asm){
  src=fs.realpathSync(src);dst=path.resolve(dst);
  assert(!fs.existsSync(dst)&&!dst.toLowerCase().startsWith(src.toLowerCase()+path.sep));
  const tmp=fs.mkdtempSync(dst+'.stage-'), pack=path.join(tmp,'pack');
  fs.cpSync(src,pack,{recursive:true,filter:f=>!fs.lstatSync(f).isSymbolicLink()});
  const run=(cmd,args)=>cp.execFileSync(cmd,args,{encoding:'utf8',maxBuffer:12<<20,windowsHide:true});
  const dump=f=>run(process.env.DXC||'dxc.exe',['-dumpbin',f]).replaceAll('\r','');
  const sha=f=>crypto.createHash('sha256').update(fs.readFileSync(f)).digest('hex');
  const report={};
  for(const [key,meta] of Object.entries(inputs)){
    const base=path.join(tmp,key),file=path.join(pack,key+'.compute.dxil');
    assert.equal(sha(file),meta.sha,key);
    const before=dump(file);
    fs.writeFileSync(base+'.ll',patch(before,meta));
    run(asm,[base]);
    const after=dump(base+'.dxil');
    for(const test of meta.tests){
      const expected=test.replace(/, %\w+$/,', 0.000000e+00');
      assert(after.includes('  '+expected+'\n')&&!after.includes('  '+test+'\n'));
    }
    const io=t=>t.split('\n').filter(l=>/@dx\.op\.(?:textureLoad|rawBuffer|atomic|barrier|bufferStore)/.test(l));
    assert.deepEqual(io(after),io(before));
    fs.copyFileSync(base+'.dxil',file);
    report[key]={name:meta.name,tests:meta.tests.length,sha:sha(file)};
  }
  fs.writeFileSync(dst+'.json',JSON.stringify(report,null,2));
  fs.renameSync(pack,dst);
  console.log(Object.keys(report).length+' validated shaders, '+Object.values(report).reduce((n,r)=>n+r.tests,0)+' reverse-Z bypasses');
}
if(require.main===module)build(...process.argv.slice(2));
module.exports={patch};


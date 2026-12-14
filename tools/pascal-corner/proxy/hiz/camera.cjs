'use strict';
// Preserve the game's view-local dispatch, plane constants, shadow views,
// mesh/LOD choice and counters. Never share visibility across cameras.
const fs=require('node:fs'), path=require('node:path'), cp=require('node:child_process');
const crypto=require('node:crypto'), assert=require('node:assert/strict');
const inputs=require('./camera-inputs.json');
function patch(text,{name,tests}) {
  assert(!text.includes('%camera'), 'already patched');
  const mesh=name.startsWith('CS_BatchCullMeshlets_');
  if(mesh){
    // The four inward plane distances use a common negative sphere radius.
    // Only expand the side-plane test. Changing the original radius would
    // also affect the cone test and the projected depth of the meshlet.
    const radius='  %v1980 = fsub float -0.000000e+00, %v1661';
    assert(text.includes(radius));
    assert.equal(text.match(/%v1980\b/g)?.length,5);
    text=text.replace(radius,'  %v1980 = fmul float %v1661, -1.062500e+00');
    for(const [id,d] of [[1981,1979],[2013,2012],[2045,2044],[2077,2076]]){
      const line=id===1981?'%v1981 = fcmp oge float %v1979, %v1980':
        '%v'+id+' = fcmp ole float %v1980, %v'+d;
      assert(text.includes(line));
      // Unordered is not a proof of being outside.
      text=text.replace(line,line.replace('fcmp o','fcmp u'));
    }
  }
  // Apply the guard only at the final reverse-Z comparison. Earlier visible
  // shortcuts, raw depth values used elsewhere and LOD thresholds stay intact.
  for(const [i,t] of tests.entries()){
    const [,id,z,min]=t.match(/^(%\w+) = fcmp oge float (%\w+), (%\w+)$/);
    const line='  '+t+'\n';
    assert.equal(text.split(line).length,2,t);
    const tag='%camera'+i;
    // Allow 1/64 depth tolerance for object bounds, 1/256 for meshlets.
    // Negative or zero sentinels must not move toward the near plane.
    text=text.replace(line,[
      '  '+tag+'pad = fmul float '+z+', '+(mesh?'1.00390625':'1.015625'),
      '  '+tag+'near = call float @dx.op.binary.f32(i32 35, float '+z+', float '+tag+'pad)',
      '  '+id+' = fcmp uge float '+tag+'near, '+min+'\n'
    ].join('\n'));
  }
  return text;
}
function build(src,dst,asm){
  src=fs.realpathSync(src);dst=path.resolve(dst);
  assert(!fs.existsSync(dst+'.json')&&!fs.existsSync(dst)&&!dst.toLowerCase().startsWith(src.toLowerCase()+path.sep));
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
    assert.equal(after.match(/fcmp uge float %camera/g)?.length,meta.tests.length);
    const io=t=>t.split('\n').filter(l=>/@dx\.op\.(?:textureLoad|rawBuffer|atomic|barrier|bufferStore)/.test(l));
    assert.deepEqual(io(after),io(before));
    fs.copyFileSync(base+'.dxil',file);
    report[key]={name:meta.name,tests:meta.tests.length,sha:sha(file)};
  }
  fs.writeFileSync(dst+'.json',JSON.stringify(report,null,2));
  fs.renameSync(pack,dst);
  console.log(Object.keys(report).length+' validated shaders, '+Object.values(report).reduce((n,r)=>n+r.tests,0)+' depth guards');
}
if(require.main===module)build(...process.argv.slice(2));
module.exports={patch};


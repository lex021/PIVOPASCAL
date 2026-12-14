'use strict';
// A single altered category per test; omission selects ordinary game translation.
const fs=require('node:fs'),path=require('node:path'),crypto=require('node:crypto'),assert=require('node:assert/strict');
const camera=require('./camera-inputs.json');
const sets={
 Prop:/^CS_Prop_BatchCull_(?!ImposterOnly)/,
 Tree:/^CS_Tree_BatchCull_(?!ImposterOnly)/,
 Imposter:/_BatchCull_ImposterOnly_/,
 MeshHiZ:/^CS_BatchCullMeshlets_(?:Prev_)?445ed429$/,
 Object:/^CS_(?:Tree|Grass|Prop|Slod|Simple)_BatchCull_/,
 Native:/^CS_/
};
const expected={Prop:3,Tree:3,Imposter:5,MeshHiZ:2,Object:20,Native:22};
const [input,out]=process.argv.slice(2);
const sha=f=>crypto.createHash('sha256').update(fs.readFileSync(f)).digest('hex');
const src=fs.realpathSync(input),manifest=JSON.parse(fs.readFileSync(input+'.json'));
assert(!path.resolve(out).toLowerCase().startsWith(src.toLowerCase()+path.sep));
const all=fs.readdirSync(src,{recursive:true}).filter(file=>fs.statSync(path.join(src,file)).isFile());
const hashes=new Map(all.map(file=>[file,sha(path.join(src,file))]));
for(const [k,v] of Object.entries(camera)){
 assert.equal(manifest[k].name,v.name);
 assert.equal(hashes.get(k+'.compute.dxil'),manifest[k].sha);
}
for(const [mode,pattern] of Object.entries(sets)){
 const omit=Object.keys(camera).filter(k=>pattern.test(camera[k].name));
 assert.equal(omit.length,expected[mode]);
 const dest=path.join(out,mode);
 if(!fs.existsSync(dest)){
  fs.mkdirSync(out,{recursive:true});
  const tmp=fs.mkdtempSync(path.join(out,'.build-'));
  for(const file of all){
   if(omit.includes(file.split('.')[0]))continue;
   const f=path.join(tmp,file);fs.mkdirSync(path.dirname(f),{recursive:true});
   fs.copyFileSync(path.join(src,file),f);
  }
  fs.renameSync(tmp,dest);
 }
 for(const [file,hash] of hashes){
  const f=path.join(dest,file);
  if(omit.includes(file.split('.')[0]))assert(!fs.existsSync(f));
  else assert.equal(sha(f),hash,file);
 }
 console.log(mode,omit.length,'native, others byte-identical');
}

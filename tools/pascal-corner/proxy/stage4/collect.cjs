// Make an offline IR set with the exact identities of the cached shaders.
// Reads existing files only. No compiler calls or writes to the runtime.
'use strict';
const fs=require('fs'),path=require('path');
const [world,out,...sets]=process.argv.slice(2);
const pairs=fs.readFileSync(path.join(__dirname,'pairs.h'),'utf8').match(/[a-f0-9]{32}_[a-f0-9]{32}/g);
const index={};
fs.mkdirSync(out,{recursive:true});
for(const dir of sets){
 for(const k of fs.readFileSync(path.join(dir,'ready.txt'),'utf8').trim().split(/\s+/)){
  if(!pairs.includes(k)||index[k])throw Error('unknown or duplicate '+k);
  const ids={};
  for(const kind of ['cs','replay']){
   const base=path.join(dir,k+'.'+kind);
   const cached=fs.readFileSync(path.join(world,k+'.'+kind+'.dxil'));
   if(!['.vec.dxil','.dxil'].some(ext=>fs.existsSync(base+ext)&&cached.equals(fs.readFileSync(base+ext))))throw Error('stale IR '+base);
   ids[kind]=cached.subarray(4,20).toString('hex');
   fs.copyFileSync(base+'.ll',path.join(out,k+'.'+kind+'.ll'));
  }
  index[k]=ids;
 }
}
if(pairs.some(k=>!index[k]))throw Error('incomplete manifest');
fs.writeFileSync(path.join(out,'sources.json'),JSON.stringify(index));
fs.writeFileSync(path.join(out,'ready.txt'),pairs.join('\n'));
console.log('Verified source pairs',pairs.length);

const fs=require('fs'), root=process.argv[2]+'/';
const id=p=>fs.readFileSync(p).subarray(4,20).toString('hex');
const rows=new Map();
for(const f of fs.readdirSync('.').filter(f=>/^passed\d+\.json$/.test(f))){
 for(const {ps,key,targets,samples} of JSON.parse(fs.readFileSync(f))){
  if(!/^[a-f0-9]{32}_[a-f0-9]{32}$/.test(key)||key.slice(33)!==ps||![3,6].includes(targets)||ps.startsWith('e4d672e3'))continue;
  const p=[root+'cache/lower16/'+ps+'.dxil',root+'dump/'+ps+'.ps.dxil'].find(f=>fs.existsSync(f));
  const vs=id(root+'cache/'+key+'.cv11.dxil');
  for(const kind of ['vs','resolve','ids'])if(!fs.existsSync('out/'+key+'.'+kind+'.dxil'))throw Error(key);
  rows.set(key,'{"'+key+'","'+vs+'","'+id(p)+'",'+targets+','+samples+'},');
 }
}
fs.writeFileSync('world.h',[...rows.values()].sort().join('\n')+'\n');
console.log(rows.size);
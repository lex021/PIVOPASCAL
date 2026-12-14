// Derive CBV usage from the final validated DXIL, never from a sibling PS.
const fs=require('fs'),cp=require('child_process'),path=require('path');
const [world,extra]=process.argv.slice(2);
const keys=fs.readFileSync(extra+'/ready.txt','utf8').trim().split(/\s+/).sort();
fs.writeFileSync('stage4/extra.h',keys.map(k=>'"'+k+'",').join('\n')+'\n');
const old=fs.readFileSync('stage4/pairs.h','utf8').match(/[a-f0-9]{32}_[a-f0-9]{32}/g);
const files=keys.map(k=>extra+'/'+k+'.cs.dxil').concat(old.map(k=>world+'/material/'+k+'.cs.dxil'));
const dense=world+'/../material-dense';
for(const f of fs.readdirSync(dense))if(f.endsWith('.cs.dxil'))files.push(dense+'/'+f);
const masks=new Map();
for(const f of files){
 const id=fs.readFileSync(f).subarray(4,20).toString('hex');
 if(masks.has(id))continue;
 const t=cp.execFileSync('dxc.exe',['-dumpbin',f],{encoding:'utf8',maxBuffer:12<<20});
 if(/@dx\.op\.createHandle\b|@dx\.op\.createHandleForLib/.test(t))continue;
 let mask=0n,ok=true;
 for(const l of t.split('\n'))if(l.includes('call ')&&l.includes('@dx.op.createHandleFromBinding')){
  const m=l.match(/ResBind \{ i32 (\d+), i32 (-?\d+), i32 (\d+), i8 (\d+) \}/);
  if(!m){ok=false;break}
  if(m[4]!=='2'||m[3]!=='0')continue;
  for(let i=+m[1];i<64 && (+m[2]<0||i<=+m[2]);i++)mask|=1n<<BigInt(i);
 }
 if(ok)masks.set(id,mask);
}
fs.writeFileSync('stage4/cbv.h',[...masks.keys()].sort().map(k=>'{"'+k+'",0x'+masks.get(k).toString(16)+'ull},').join('\n')+'\n');
console.log(keys.length,masks.size);

const fs=require('node:fs'),path=require('node:path'),assert=require('node:assert/strict');
const input=fs.realpathSync(process.argv[2]),dest=process.argv[3];
const omit=new Set([...Object.keys(require('./camera-inputs.json')),
 'd44aa899b31c6491','cbf9b65f2249ba96',
 '0452fc2d2e2fc4c3','87bf9e3f2bf2f052','9f017d9011377efa','c00c13b91c2a72c5',
 'e8dae012dd07a9ba','4fb416369fc50b6e','104640cfaf62c06c','764ca63daec9c616']);
const skip=f=>omit.has(path.basename(f).split('.')[0]);
assert.equal(omit.size,32);
for(const k of omit)assert(fs.existsSync(path.join(input,k+'.compute.dxil')),k);
assert(!path.resolve(dest).toLowerCase().startsWith(fs.realpathSync(input).toLowerCase()+path.sep));
if(!fs.existsSync(dest)){
 const tmp=fs.mkdtempSync(dest+'.stage-');
 fs.cpSync(input,tmp,{recursive:true,filter:f=>!skip(f)&&!fs.lstatSync(f).isSymbolicLink()});
 fs.renameSync(tmp,dest);
}
for(const f of fs.readdirSync(input,{recursive:true})){
 const a=path.join(input,f),b=path.join(dest,f);
 if(skip(f))assert(!fs.existsSync(b),f);
 else if(fs.statSync(a).isFile())assert(fs.readFileSync(a).equals(fs.readFileSync(b)),f);
}
assert(!fs.readdirSync(dest,{recursive:true}).some(skip));
console.log('32 native cull shaders, other replacements verified');

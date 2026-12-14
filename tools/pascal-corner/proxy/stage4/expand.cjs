const fs=require('fs'),cp=require('child_process');
const read=f=>fs.readFileSync(f,'utf8').replaceAll('\r','');
const keys=fs.readdirSync('ir').filter(f=>f.endsWith('.ll')).map(f=>f.slice(0,65));
const ref=read('stage4/cs.ll');
const hdr='define void @main() {\n';
function compile(s,path){
 let funcs=new Set([...s.matchAll(/call [\w%.]+ @([\w.]+)/g)].map(m=>m[1]));
 let ds=read('stage4/ps.ll')+ref+read('stage4/get.ll')+'\ndeclare i1 @dx.op.waveAllTrue(i32, i1)\n';
 let extra='';
 for(let m of ds.matchAll(/^declare [\w%.]+ @([\w.]+)\([^\n)]*\)/gm)){
 if(!funcs.has(m[1])||extra.includes(m[0])||s.includes(m[0]))continue;
 extra+=m[0]+' '+(/rawBufferStore|atomicBinOp|quadRead|isHelper|waveAll/.test(m[1])?'#2':/rawBufferLoad/.test(m[1])?'#1':'#0')+'\n';
 }
 s=s.replace(/^declare [\w%.]+ @([\w.]+).*$/gm,(l,k)=>funcs.has(k)?l:'');s=s.replace('attributes #0',extra+'attributes #0');
 if(!s.includes('%dx.types.ResRet.i32 ='))s=s.replace(hdr,'%dx.types.ResRet.i32 = type { i32, i32, i32, i32, i32 }\n'+hdr);
 s=s.replace(/; <label>:(\d+).*/g,'v$1:').replace(/%(\d+)\b/g,'%v$1').replace(hdr,hdr+'v0:\n');
 fs.writeFileSync(path+'.ll',s);
 cp.execFileSync(process.env.ASSEMBLE,[path],{stdio:['ignore','pipe','pipe']});
}
function gen(key){
 let s=read('ir/'+key+'.ll'),f='stage4/'+key;
 const a=s.indexOf(hdr)+hdr.length,b=s.indexOf('\n}',a),body=s.slice(a,b);
 let ps=body.slice(body.indexOf('visShade:'));
if(/call .*@dx.op.(wave|eval|attributeAtVertex|sampleIndex)/.test(ps)||!s.includes('!"ps", i32 6, i32 6')||!s.includes('!0 = !{!1, null,')||!s.includes('%struct.ByteAddressBuffer =')||!s.includes('!1 = !{!2')||!s.includes('i32 0, i64 ')||!s.includes('attributes #2 = { nounwind }'))return;
 const prefix=body.slice(0,body.indexOf('  %visActive'));
 const inputs=[...ps.matchAll(/^  (%\d+) = (call (float|i32) @dx.op.loadInput\.\w+\([^)]+\)).*$/gm)];
 const outputs=[...ps.matchAll(/^  call void @dx.op.storeOutput.f32\(i32 5, i32 (\d+), i32 0, i8 (\d+), float ([^)]+)\).*$/gm)];
if(!inputs.length||inputs.length>64||outputs.length<6||outputs.length>24||outputs.length!==(ps.match(/call void @dx.op.storeOutput/g)||[]).length||inputs.length!==(ps.match(/call .*@dx.op.loadInput/g)||[]).length||!ps.includes('i1 %visMiss)')||ps.includes('phi ')&&ps.includes(', %0 ]'))return;
 if(!prefix.includes('%visMatch =')||/call .*@dx.op.(atomic|bufferStore|rawBufferStore|textureStore|barrier)/.test(ps))return;
 if(ps.lastIndexOf('call i1 @dx.op.isHelperLane')>ps.indexOf('call void @dx.op.discard'))return;
 if(outputs.some(m=>+m[1]>=6)||new Set(outputs.map(m=>m[1]+':'+m[2])).size!==outputs.length)return;
 if(ps.slice(ps.indexOf('call void @dx.op.storeOutput')).includes('br '))return;
 if(!ps.trim().endsWith('ret void'))return;
 let u=s.replace(hdr,'%struct.RWByteAddressBuffer = type { i32 }\n'+hdr).replace('!0 = !{!1, null,','!0 = !{!1, !96000,')+'\n!96000 = !{!96001}\n!96001 = !{i32 0, %struct.RWByteAddressBuffer* undef, !"", i32 999, i32 0, i32 1, i32 11, i1 false, i1 false, i1 false, null}\n';
 function handle(rw){return '  %raw = call %dx.types.Handle @dx.op.createHandleFromBinding(i32 217, %dx.types.ResBind { i32 0, i32 0, i32 999, i8 '+(rw?1:0)+' }, i32 0, i1 false)\n  %buf = call %dx.types.Handle @dx.op.annotateHandle(i32 216, %dx.types.Handle %raw, %dx.types.ResourceProperties { i32 '+(rw?4107:11)+', i32 0 })\n'}
 const store=(addr,val,h='%buf')=>'  call void @dx.op.rawBufferStore.i32(i32 140, %dx.types.Handle '+h+', i32 '+addr+', i32 undef, i32 '+val+', i32 undef, i32 undef, i32 undef, i8 1, i32 4)\n';
 const load=(addr,n,h='%buf')=>'  %load'+n+' = call %dx.types.ResRet.i32 @dx.op.rawBufferLoad.i32(i32 139, %dx.types.Handle '+h+', i32 '+addr+', i32 undef, i8 1, i32 4)\n  %val'+n+' = extractvalue %dx.types.ResRet.i32 %load'+n+', 0\n';
 let compute=ref.slice(ref.indexOf('  %1 = call'),ref.indexOf('  %24 = or')).replace(/; <label>:(\d+).*/g,'q$1:').replace(/%(\d+)\b/g,'%q$1').replace('label %q27','label %done');
 let capture=prefix+handle(true);
 const loc='  %row = mul i32 %visYi, 1920\n  %xy = add i32 %row, %visXi\n  %word = shl i32 %xy, 2\n  %map = add i32 %word, 16\n';
 capture+=loc+'  %helper = call i1 @dx.op.isHelperLane.i1(i32 221)\n  %real = xor i1 %helper, true\n  %active = and i1 %real, %visMatch\n  %bit = zext i1 %active to i32\n';
 for(let i=0;i<4;i++)capture+='  %lane'+i+' = call i32 @dx.op.quadReadLaneAt.i32(i32 122, i32 %bit, i32 '+i+')\n';
 capture+=['%ab = and i32 %lane0, %lane1','%cd = and i32 %lane2, %lane3','%all = and i32 %ab, %cd','%full = icmp eq i32 %all, 1','%or = or i32 %visXi, %visYi','%lsb = and i32 %or, 1','%leader = icmp eq i32 %lsb, 0','%add = and i1 %full, %leader','br i1 %add, label %alloc, label %join','alloc:','%ix = call i32 @dx.op.atomicBinOp.i32(i32 78, %dx.types.Handle %buf, i32 0, i32 0, i32 undef, i32 undef, i32 1)','br label %join','join:','%ix0 = phi i32 [ 0, %v0 ], [ %ix, %alloc ]','%index = call i32 @dx.op.quadReadLaneAt.i32(i32 122, i32 %ix0, i32 0)','%fits = icmp ult i32 %index, 8192','%use = and i1 %fits, %full','br i1 %active, label %write, label %end','write:','%x0 = and i32 %visXi, 1','%y0 = and i32 %visYi, 1','%x1 = shl i32 %x0, 7','%y1 = shl i32 %y0, 8','%off = or i32 %x1, %y1','%base0 = shl i32 %index, 9','%base = add i32 %base0, 8388608','%ptr = or i32 %off, %base','%dest = select i1 %use, i32 %ptr, i32 0',store('%map','%dest'),'br i1 %use, label %emit, label %end','emit:'].map(x=>'  '+x+'\n').join('');
 inputs.forEach(([line,name,op,ty],i)=>{
 capture+='  %input'+i+' = '+op+'\n  %inptr'+i+' = add i32 %ptr, '+(i<32?4*i:4194304+4*(i-32))+'\n';
 if(ty=='float')capture+='  %as'+i+' = bitcast float %input'+i+' to i32\n';
 capture+=store('%inptr'+i,(ty=='float'?'%as':'%input')+i);
 compute+='  %ip'+i+' = add i32 %q23, '+(i<32?4*i:4194304+4*(i-32))+'\n'+load('%ip'+i,i,'%q11');
 ps=ps.replace(line,'  '+name+' = '+(ty=='float'?'bitcast i32 %val'+i+' to float':'add i32 %val'+i+', 0'));
 });
 capture+='  br label %end\nend:\n  ret void';
 let hit='cached:\n  call void @dx.op.discard(i32 82, i1 %visMiss)\n';
 outputs.forEach(([line,rt,col,val],i)=>{
 let off=16*rt+4*col;
 ps=ps.replace(line,'  %op'+i+' = add i32 %q23, '+off+'\n  %bits'+i+' = bitcast float '+val+' to i32\n'+store('%op'+i,'%bits'+i,'%q11'));
 hit+='  %op'+i+' = add i32 %pixel, '+off+'\n'+load('%op'+i,i)+'  %rgba'+i+' = bitcast i32 %val'+i+' to float\n'+line.replace('float '+val+')','float %rgba'+i+')')+'\n';
 });

 // Only full winning quads enter compute. Fall back inside replay for
 // discarded lanes and early returns. The lane's final word is unused.
 let idx=0;
 ps=ps.replace(/call i1 @dx.op.isHelperLane.i1\(i32 221\)/g,'icmp eq i32 0, 1')
 .replace(/^  call void @dx.op.discard\(i32 82, i1 ([^)]+)\).*$/gm,(_,cond)=>{
 if(cond==='%visMiss')return '';
 let i=idx++;
 return '  %old'+i+' = load i32, i32* %ok, align 4\n  %new'+i+' = select i1 '+cond+', i32 0, i32 %old'+i+'\n  store i32 %new'+i+', i32* %ok, align 4';
 });
 if(ps.includes('@dx.op.discard')||ps.includes('@dx.op.isHelperLane'))return;
 let end=ps.lastIndexOf('ret void');
 ps=ps.replace(/ret void/g,(_,at)=>at===end?'%resultOK = load i32, i32* %ok, align 4\n'+store('%flag','%resultOK','%q11')+'  ret void':store('%flag','0','%q11')+'  ret void');
 compute='  %ok = alloca i32, align 4\n  store i32 1, i32* %ok, align 4\n'+compute+'  %flag = add i32 %q23, 124\n  br label %visShade\ndone:\n  ret void\n'+ps;

 let cs=u.replace(body,()=>compute).replace('!"ps",','!"cs",').replace(/^!dx.viewIdState.*$/m,'').replace(/!\{void \(\)\* @main, !"main", !\d+, !0, !\d+\}/,'!{void ()* @main, !"main", null, !0, !96002}');
 let flags=Number(s.match(/!\{i32 0, i64 (\d+)/)[1]);
 cs+='\n!96002 = !{i32 0, i64 '+((flags)>>>0)+', i32 4, !96003}\n!96003 = !{i32 8, i32 4, i32 1}\n';
 cs=cs.replace(/^declare .*@dx.op.(loadInput|storeOutput|discard|waveAnyTrue).*$/gm,'');
 cs=cs.replace(/^!dx.valver.*$/m,"!dx.valver = !{!96004}")+"\n!96004 = !{i32 1, i32 8}\n";compile(cs,f+'.cs');
 let cap=u.replace(body,()=>capture).replace(/^!dx.viewIdState.*$/m,'').replace(/(!\d+ = !\{!\d+, )!\d+, null\}/,'$1null, null}').replace(/^declare .*@dx.op.(storeOutput|discard|waveAnyTrue).*$/gm,'');
 cap=cap.replace(/i32 0, i64 \d+/,"i32 0, i64 1074266128");compile(cap,f+'.capture');
 let srv=s.match(/^!1 = !\{(.+)\}/m)[1];
 let replay=s.replace('!1 = !{'+srv+'}','!1 = !{'+srv+', !96000}')+'\n!96000 = !{i32 '+srv.split(',').length+', %struct.ByteAddressBuffer* undef, !"", i32 999, i32 0, i32 1, i32 11, i32 0, null}\n';
 let lookup=handle(false)+loc+'  %valid = icmp ult i32 %map, 8294416\n  %safe = select i1 %valid, i32 %map, i32 16\n'+load('%safe','M')+'  %pixel = and i32 %valM, 16777088\n  %located = icmp uge i32 %pixel, 8388608\n  %flag = add i32 %pixel, 124\n'+load('%flag','OK')+'  %usable = icmp eq i32 %valOK, 1\n  %found = and i1 %located, %usable\n  %ignore = or i1 %visMiss, %found\n  %cachedAll = call i1 @dx.op.waveAllTrue(i32 114, i1 %ignore)\n  br i1 %cachedAll, label %cached, label %original\n'+hit+'  ret void\noriginal:\n';
 replay=replay.replace('  %visActive =',()=>lookup+'  %visActive =');
// Match the derivative footprint. A miss anywhere in a 2x2 quad runs the
// existing PS for that quad only. No second draw and no queue readback.
const quad=['%hitBit = zext i1 %ignore to i32',
 ...[0,1,2,3].map(i=>'%hit'+i+' = call i32 @dx.op.quadReadLaneAt.i32(i32 122, i32 %hitBit, i32 '+i+')'),
 '%hit01 = and i32 %hit0, %hit1','%hit23 = and i32 %hit2, %hit3',
 '%hitQuad = and i32 %hit01, %hit23','%cachedAll = icmp eq i32 %hitQuad, 1'].join('\n  ');
 replay=replay.replace('%cachedAll = call i1 @dx.op.waveAllTrue(i32 114, i1 %ignore)',quad);
 if(!replay.includes('%hitQuad ='))throw Error('missing fallback');
 compile(replay,f+'.replay');return true;
}
let ready=[],fail=0;for(let key of keys){
 if(process.argv[2]&& !key.startsWith(process.argv[2]))continue;
 try{if(gen(key))ready.push(key)}catch(e){if(++fail<=3)console.error(key,String(e.stderr||e).slice(0,550));}
}
console.log('ready',ready.length,'failed',fail);fs.writeFileSync('stage4/ready.txt',ready.join('\n'));








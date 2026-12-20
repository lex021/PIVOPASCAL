use larp_shader::emit::*;
fn main(){
set_host_nvidia(true);set_host_mesh_shaders(false);set_host_barycentrics(false);set_host_max_wave(32);
let b=std::fs::read(std::env::args().nth(1).unwrap()).unwrap();
let mut at=8;
let mut shaders=vec![];
while at+4<=b.len(){
let n=u32::from_le_bytes(b[at..at+4].try_into().unwrap()) as usize;at+=4;
let Some(c)=b.get(at..at+n) else {break};at+=n;
if let Some(k)=c.windows(4).position(|x|x==b"DXIL") && c.get(k+10)==Some(&13) {shaders.push(c);}
}
let limit=std::env::args().nth(2).unwrap().parse::<usize>().unwrap();
std::thread::scope(|s| {
for part in shaders[..limit.min(shaders.len())].chunks(limit.div_ceil(5)){
s.spawn(move||{
for c in part {
let hash=blake3::hash(c).to_hex();
if let Ok((cs,vs))=hybrid_mesh_indices(c,true){
let layout=cs.mesh_out.unwrap();
if let Some(v)=corner_vertex(c){
if std::env::var_os("LARP_CORNER_VALIDATE").is_some(){
thread_local!{static DEVICE:host::Host=host::Host::new().unwrap();}
DEVICE.with(|d|{if let Err(err)=d.pipeline(&v,&host::stub_ps()){eprintln!("driver: {err}");}});
}
println!("{} {} {} {} {}",&hash[..16],layout.max_primitives,layout.max_vertices,vs.dxil.len(),v.dxil.len());
}else{println!("{} hybrid",&hash[..16]);}
}else{println!("{} full",&hash[..16]);}
}
});
}
});
}

//! Indirect argument packing adapted from CheatoOfficial/pascalvodka v0.9.5
//! meshemu.rs (AMRIATO, GPL-3.0). The native vertex program consumes a
//! flattened vertex ID. It needs no external proxy or mesh conversion cache.
use std::sync::OnceLock;
use windows::Win32::Graphics::Direct3D::Fxc::D3DCompile;
use windows::Win32::Graphics::Direct3D::ID3DBlob;
use windows::Win32::Graphics::Direct3D12::*;
use windows::core::s;
use crate::host::{HostList,host};

pub(crate) fn enabled() -> bool {
    static ENABLE: OnceLock<bool> = OnceLock::new();
    *ENABLE.get_or_init(|| std::env::var("LARP_NATIVE_CORNER").as_deref()==Ok("1"))
}

// Static cost proxy, not a GPU timing. Expensive vertices benefit more
// from index reuse. For borderline programs only try small direct draws.
pub(crate) fn route(slots:u32, unique:u32, base:usize, code:usize)->Option<u32> {
    if slots==0 || unique==0 || base==0 || code>base.saturating_mul(2) {return None;}
    let ratio=slots.div_ceil(unique);
    if ratio>6 || (ratio>=3 && base>24576) {return None;}
    Some(if ratio<=3 && code<=16384 {65535} else if code<=24576 {32} else {4})
}

const JOBS:u32=256;
const SOURCE:&str=r#"
StructuredBuffer<uint> src : register(t0);
StructuredBuffer<uint> jobs : register(t1);
RWStructuredBuffer<uint> dst : register(u0);
[numthreads(64,1,1)]
void main(uint i:SV_DispatchThreadID) {
    if (i>=jobs[0]) return;
    uint a=jobs[1+2*i], v=jobs[2+2*i];
    uint x=src[a], y=src[a+1], z=src[a+2];
    dst[4*i]=(x<=65535 && y!=0 && z!=0) ? x*v : 0;
    dst[4*i+1]=1;
    dst[4*i+2]=0;
    dst[4*i+3]=0;
}
"#;
struct Pass {
    root: ID3D12RootSignature,
    pso: ID3D12PipelineState,
}

// SAFETY: D3D12 objects are free-threaded.
unsafe impl Send for Pass {}
// SAFETY: as above.
unsafe impl Sync for Pass {}

fn pass() -> Option<&'static Pass> {
    static PASS: OnceLock<Option<Pass>> = OnceLock::new();
    PASS.get_or_init(|| match make() {
        Ok(p) => Some(p),
        Err(e) => {
            tracing::warn!(error = %e, "corner draws: the conversion pass is not made; indirect mesh draws go the three-step way");
            None
        }
    })
    .as_ref()
}

fn make() -> windows::core::Result<Pass> {
    let device = &host().ok_or_else(windows::core::Error::empty)?.device;
    let mut code: Option<ID3DBlob> = None;
    let mut errors: Option<ID3DBlob> = None;
    // SAFETY: the source and names live through the call; out pointers ours.
    let compiled = unsafe {
        D3DCompile(
            SOURCE.as_ptr().cast(),
            SOURCE.len(),
            s!("corner"),
            None,
            None,
            s!("main"),
            s!("cs_5_1"),
            0,
            0,
            &mut code,
            Some(&mut errors),
        )
    };
    if let Err(e) = compiled {
        if let Some(errors) = errors {
            // SAFETY: the blob's own bytes.
            let text = unsafe {
                std::slice::from_raw_parts(errors.GetBufferPointer().cast::<u8>(), errors.GetBufferSize())
            };
            tracing::warn!("corner draws: the pass did not compile: {}", String::from_utf8_lossy(text));
        }
        return Err(e);
    }
    let code = code.ok_or_else(windows::core::Error::empty)?;
    let srv = |register| crate::host::root_param_descriptor(D3D12_ROOT_PARAMETER_TYPE_SRV, register);
    let root = crate::host::root_signature_from_params(
        device,
        &[srv(0), srv(1), crate::host::root_param_descriptor(D3D12_ROOT_PARAMETER_TYPE_UAV, 0)],
    )?;
    // SAFETY: the blob's own bytes.
    unsafe {
        let bytes = std::slice::from_raw_parts(code.GetBufferPointer().cast::<u8>(), code.GetBufferSize());
        let pso = device.CreateComputePipelineState(&D3D12_COMPUTE_PIPELINE_STATE_DESC {
            pRootSignature: std::mem::transmute_copy(&root),
            CS: D3D12_SHADER_BYTECODE { pShaderBytecode: bytes.as_ptr().cast(), BytecodeLength: bytes.len() },
            ..Default::default()
        })?;
        Ok(Pass { root, pso })
    }
}


pub(crate) struct Batch {
    list:u64, epoch:u64, source:u64, table:usize, used:u32,
    scratch:ID3D12Resource, base:u64,
}

impl Batch {
    pub(crate) fn place(slot:&mut Option<Self>, list:&HostList, source:&ID3D12Resource,
                        offset:u64, vertices:u32, records:u32, stride:u32)->Option<(ID3D12Resource,u64,bool)> {
        if offset%4!=0 || vertices==0 || vertices>768 {return None;}
        let word=u32::try_from(offset/4).ok()?;
        if !(1..=JOBS).contains(&records) || stride<12 || stride%4!=0 {return None;}
        let step=stride/4;
        word.checked_add((records-1).checked_mul(step)?)?.checked_add(2)?;
        // SAFETY: the source belongs to the currently recorded indirect draw.
        let address=unsafe{source.GetGPUVirtualAddress()};
        if address==0 || address%4!=0 {return None;}
        let epoch=list.indirect_epoch();
        let open=slot.as_ref().is_none_or(|b| b.list!=list.id() || b.epoch!=epoch
            || b.source!=address || b.used+records>JOBS);
        if open {
            let p=pass()?;
            let (gpu,jobs)=list.scratch(4+8*u64::from(JOBS))?;
            let (scratch,base)=list.indirect_slot(16*u64::from(JOBS))?;
            // SAFETY: unique upload and output sections live to the list fence.
            // Jobs are appended only while recording and only for this source
            // and epoch. All its reads precede any subsequent title writer.
            unsafe {
                jobs.cast::<u32>().write_volatile(0);
                let l=&list.list;
                l.SetComputeRootSignature(&p.root);
                l.SetPipelineState(&p.pso);
                l.SetComputeRootShaderResourceView(0,address);
                l.SetComputeRootShaderResourceView(1,gpu);
                l.SetComputeRootUnorderedAccessView(2,scratch.GetGPUVirtualAddress()+base);
                l.Dispatch(JOBS/64,1,1);
            }
            crate::barriers::clamp_after(list,&scratch);
            *slot=Some(Self{list:list.id(),epoch,source:address,table:jobs as usize,used:0,scratch,base});
        }
        let b=slot.as_mut()?;
        let i=b.used;
        // SAFETY: i < JOBS. CPU only writes this mapping before submission.
        unsafe {
            let t=b.table as *mut u32;
            for j in 0..records {
                let at=2*(i+j) as usize;
                t.add(1+at).write_volatile(word+j*step);
                t.add(2+at).write_volatile(vertices);
            }
            t.write_volatile(i+records);
        }
        b.used+=records;
        Some((b.scratch.clone(),b.base+16*u64::from(i),open))
    }
}
#[cfg(test)]
#[test]
fn route_retains_index_reuse_for_heavy_vertices() {
    assert_eq!(route(384,128,8000,9600),Some(65535));
    assert_eq!(route(384,128,18000,21000),Some(32));
    assert_eq!(route(384,128,30000,31000),None);
    assert_eq!(route(384,0,8000,9600),None);
}

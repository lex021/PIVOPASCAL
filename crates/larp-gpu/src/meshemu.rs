//! Meshemu indirect corner batching, adapted from cicicitroen/pascal-gtx10 v1.2 (GPL-3.0).
//! The external v1.2 proxy handles direct mesh draws and supplies the corner vertex pipeline.

use std::sync::OnceLock;
use std::sync::atomic::{AtomicU64, Ordering};

use windows::Win32::Graphics::Direct3D::Fxc::D3DCompile;
use windows::Win32::Graphics::Direct3D::ID3DBlob;
use windows::Win32::Graphics::Direct3D12::*;
use windows::core::{Interface, s};

use crate::host::{HostList, host};

/// The patch's module: the `d3d12.dll` beside the exe, by its full path
/// (the patch loads Windows' own `d3d12.dll` too, under the same name).
/// Asked once the device is made, long after the patch is loaded.
fn export(name: &std::ffi::CStr) -> Option<usize> {
    use std::os::windows::ffi::OsStrExt;
    use windows_sys::Win32::System::LibraryLoader::{GetModuleHandleW, GetProcAddress};
    let beside = std::env::current_exe().ok()?.with_file_name("d3d12.dll");
    let wide: Vec<u16> = beside.as_os_str().encode_wide().chain([0]).collect();
    // SAFETY: a module of this process by its full path (no reference
    // taken); a plain export lookup.
    unsafe {
        let module = GetModuleHandleW(wide.as_ptr());
        if module.is_null() {
            return None;
        }
        GetProcAddress(module, name.as_ptr().cast()).map(|f| f as usize)
    }
}

/// Whether the loaded `d3d12.dll` is the mesh shader patch (it exports
/// `MeshemuSkips`). Asked once the device is made.
pub(crate) fn patch() -> bool {
    static PATCH: OnceLock<bool> = OnceLock::new();
    *PATCH.get_or_init(|| {
        let found = export(c"MeshemuSkips").is_some();
        tracing::info!(
            patch = found,
            "mesh shaders: the mesh shader patch's d3d12.dll (cards without mesh shaders) is {}",
            if found { "loaded: mesh draws are emulated" } else { "not loaded" }
        );
        found
    })
}

pub(crate) fn enabled() -> bool {
    static ENABLED: OnceLock<bool> = OnceLock::new();
    *ENABLED.get_or_init(|| {
        if !std::env::var_os("LARP_MESH_CORNER").is_some_and(|v| v == "1") {
            return false;
        }
        let ready = patch() && export(c"MeshemuCorner").is_some();
        if !ready {
            tracing::warn!("Pascal corner requested, but the compatible Meshemu proxy is not loaded");
        }
        ready
    })
}

type Ask = unsafe extern "C" fn(*mut std::ffi::c_void) -> u32;

/// The patch's `MeshemuCorner`, once its module is loaded; none without the
/// patch, with an older one, or with `LARP_MESH_CORNER=0`.
fn ask() -> Option<Ask> {
    static FOUND: OnceLock<usize> = OnceLock::new();
    let found = *FOUND.get_or_init(|| {
        if !enabled() {
            return 0;
        }
        let f = export(c"MeshemuCorner").unwrap_or(0);
        tracing::info!(
            found = f != 0,
            "indirect mesh draws in one step where the mesh shader patch has a corner conversion (its \
             meshemu\\corner.txt)"
        );
        f
    });
    // SAFETY: the address of the export, of that type.
    (found != 0).then(|| unsafe { std::mem::transmute::<usize, Ask>(found) })
}

/// The vertices a group of `pso`'s corner draw, 0 if the patch draws it the
/// three-step way (no patch, no conversion yet, or switched off).
pub(crate) fn corner(pso: &ID3D12PipelineState) -> u32 {
    match ask() {
        // SAFETY: the patch's function, with a pipeline it made.
        Some(f) => unsafe { f(pso.as_raw()) },
        None => 0,
    }
}

/// Indirect mesh executions recorded as corner draws, and passes that
/// converted their records, since the start.
pub(crate) static DRAWN: AtomicU64 = AtomicU64::new(0);
pub(crate) static PASSES: AtomicU64 = AtomicU64::new(0);
pub(crate) static FALLBACKS: AtomicU64 = AtomicU64::new(0);

/// Command recording counts (including recording workers), not GPU completions.
struct ScaleSample {
    frame: u64,
    draws: u64,
    fallbacks: u64,
    upscaler: &'static str,
    scale: f32,
}

static SCALE_SAMPLE: std::sync::Mutex<Option<ScaleSample>> = std::sync::Mutex::new(None);
static SCALE_SAMPLE_PENDING: std::sync::atomic::AtomicBool =
    std::sync::atomic::AtomicBool::new(false);

pub(crate) fn scale_changed(upscaler: &'static str, scale: f32) {
    if !enabled() {
        return;
    }
    let mut sample = SCALE_SAMPLE.lock().unwrap_or_else(|e| e.into_inner());
    *sample = Some(ScaleSample {
        frame: crate::frame::current(),
        draws: DRAWN.load(Ordering::Relaxed),
        fallbacks: FALLBACKS.load(Ordering::Relaxed),
        upscaler,
        scale,
    });
    SCALE_SAMPLE_PENDING.store(true, Ordering::Release);
}

pub(crate) fn report_scale_sample() {
    if !SCALE_SAMPLE_PENDING.load(Ordering::Acquire) {
        return;
    }
    let mut slot = SCALE_SAMPLE.lock().unwrap_or_else(|e| e.into_inner());
    let Some(sample) = slot.as_ref() else { return };
    let frames = crate::frame::current().saturating_sub(sample.frame);
    if frames < 60 {
        return;
    }
    let sample = slot.take().expect("sample checked while locked");
    SCALE_SAMPLE_PENDING.store(false, Ordering::Release);
    drop(slot);
    tracing::info!(
        upscaler = sample.upscaler,
        scale = sample.scale,
        frames,
        corner = DRAWN.load(Ordering::Relaxed).saturating_sub(sample.draws),
        fallback = FALLBACKS.load(Ordering::Relaxed).saturating_sub(sample.fallbacks),
        "Pascal mesh: recorded indirect draws after the upscaler reset"
    );
}

/// The jobs of one pass.
pub(crate) const JOBS: u32 = 512;
/// The bytes of its table in upload memory: the count, the indirect
/// dispatch arguments, then two words per ordinary job.
const TABLE: u64 = 16 + 8 * JOBS as u64;
const COUNT_TABLE: u64 = 16 + 16 * JOBS as u64;
/// The bytes of a converted record's place: one draw record.
pub(crate) const SLOT: u32 = 16;
/// The host copies one pass can read.
const SOURCES: usize = 4;
/// A half-full open-addressed table keeps `place` allocation-free.
const HASH_SLOTS: usize = JOBS as usize * 2;

#[derive(Clone, Copy, Default, PartialEq, Eq)]
struct Job {
    packed: u32,
    word: u32,
}

impl Job {
    fn new(source: u32, word: u32, vertices: u32) -> Self {
        debug_assert!(source < 4 && vertices <= u32::MAX >> 2);
        Self { packed: vertices << 2 | source, word }
    }
}

fn job_hash(job: Job) -> usize {
    let mut hash = job.word.wrapping_mul(0x9e37_79b1)
        ^ job.packed.wrapping_mul(0x85eb_ca6b);
    hash ^= hash >> 16;
    hash as usize & (HASH_SLOTS - 1)
}

/// Two low bits select the source, the rest encode the vertex count.
/// Counted records also hold a count-buffer index and their ordinal.
/// A record over the most a dispatch runs is a slot the title has not
/// filled (it leaves all ones there): it draws nothing, as the argument
/// clamp makes it (`crate::indirect`). Mesh dispatches of the console's are
/// one-dimensional. Written for both compilers `D3DCompile` may be (no
/// byte-address methods, no embedded root signature).
const SOURCE: &str = r#"
ByteAddressBuffer src0 : register(t0);
ByteAddressBuffer src1 : register(t1);
ByteAddressBuffer src2 : register(t2);
ByteAddressBuffer src3 : register(t3);
StructuredBuffer<uint> jobs : register(t4);
#ifdef COUNTED
StructuredBuffer<uint> counts : register(t5);
#endif
RWStructuredBuffer<uint4> dst : register(u0);
uint3 load_args(uint source, uint at) {
    if (source == 0) return src0.Load3(at);
    if (source == 1) return src1.Load3(at);
    if (source == 2) return src2.Load3(at);
    return src3.Load3(at);
}
[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    uint count = jobs[0];
    if (id.x >= count) {
        return;
    }
#ifdef COUNTED
    uint base = 4u + id.x * 4u;
    uint4 record = uint4(jobs[base], jobs[base+1], jobs[base+2], jobs[base+3]);
    [branch] if (record.w >= counts[record.z]) return;
#else
    uint2 record = uint2(jobs[4+2*id.x],jobs[5+2*id.x]);
#endif
    uint source = record.x & 3u;
    uint vertices = record.x >> 2u;
    uint word = record.y;
    uint3 dispatch = load_args(source, word * 4u);
    uint groups = dispatch.x <= 65535u && dispatch.y != 0 && dispatch.z != 0 ? dispatch.x : 0;
    dst[id.x] = uint4(groups == 0 ? 0 : vertices, groups, 0, 0);
}
"#;

struct Pass {
    root: ID3D12RootSignature,
    pso: ID3D12PipelineState,
    dispatch: ID3D12CommandSignature,
}

// SAFETY: D3D12 objects are free-threaded.
unsafe impl Send for Pass {}
// SAFETY: as above.
unsafe impl Sync for Pass {}

fn pass(counted: bool) -> Option<&'static Pass> {
    static PASSES: [OnceLock<Option<Pass>>; 2] = [const { OnceLock::new() }; 2];
    PASSES[counted as usize].get_or_init(|| match make(counted) {
        Ok(p) => Some(p),
        Err(e) => {
            tracing::warn!(error = %e, "corner draws: the conversion pass is not made; indirect mesh draws go the three-step way");
            None
        }
    })
    .as_ref()
}

fn compile_source(source: &str) -> windows::core::Result<ID3DBlob> {
    let mut code: Option<ID3DBlob> = None;
    let mut errors: Option<ID3DBlob> = None;
    // SAFETY: the source and names live through the call; out pointers ours.
    let compiled = unsafe {
        D3DCompile(
            source.as_ptr().cast(),
            source.len(),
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
                std::slice::from_raw_parts(
                    errors.GetBufferPointer().cast::<u8>(),
                    errors.GetBufferSize(),
                )
            };
            tracing::warn!(
                "corner draws: the pass did not compile: {}",
                String::from_utf8_lossy(text)
            );
        }
        return Err(e);
    }
    code.ok_or_else(windows::core::Error::empty)
}

fn make(counted: bool) -> windows::core::Result<Pass> {
    let device = &host().ok_or_else(windows::core::Error::empty)?.device;
    let code = if counted { compile_source(&format!("#define COUNTED 1\n{SOURCE}"))? } else { compile_source(SOURCE)? };
    let srv =
        |register| crate::host::root_param_descriptor(D3D12_ROOT_PARAMETER_TYPE_SRV, register);
    let root = crate::host::root_signature_from_params(
        device,
        &[
            srv(0),
            srv(1),
            srv(2),
            srv(3),
            srv(4),
            crate::host::root_param_descriptor(D3D12_ROOT_PARAMETER_TYPE_UAV, 0),
            srv(5),
        ],
    )?;
    // SAFETY: the blob's own bytes.
    unsafe {
        let bytes =
            std::slice::from_raw_parts(code.GetBufferPointer().cast::<u8>(), code.GetBufferSize());
        let pso = device.CreateComputePipelineState(&D3D12_COMPUTE_PIPELINE_STATE_DESC {
            pRootSignature: std::mem::transmute_copy(&root),
            CS: D3D12_SHADER_BYTECODE {
                pShaderBytecode: bytes.as_ptr().cast(),
                BytecodeLength: bytes.len(),
            },
            ..Default::default()
        })?;
        let arguments = [D3D12_INDIRECT_ARGUMENT_DESC {
            Type: D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH,
            ..Default::default()
        }];
        let signature_desc = D3D12_COMMAND_SIGNATURE_DESC {
            ByteStride: std::mem::size_of::<[u32; 3]>() as u32,
            NumArgumentDescs: arguments.len() as u32,
            pArgumentDescs: arguments.as_ptr(),
            NodeMask: 0,
        };
        let mut dispatch = None;
        device.CreateCommandSignature(
            &signature_desc,
            None::<&ID3D12RootSignature>,
            &mut dispatch,
        )?;
        let dispatch = dispatch.ok_or_else(windows::core::Error::empty)?;
        Ok(Pass {
            root,
            pso,
            dispatch,
        })
    }
}

/// Cap the scratch reservation for a single conversion at 64 KiB.
pub(crate) const DIRECT_MAX: u32 = 4096;
const CORNER_ARGUMENTS: &str = "layer: Pascal Corner argument conversion";

#[derive(Clone, Copy, Debug)]
pub(crate) enum Conversion {
    CountBatch,
    Counted,
    Direct,
    PixelStores,
    NoProxyPipeline,
    ShaderWrites,
    Range,
    Unavailable,
}

pub(crate) fn note(conversion: Conversion, max: u32) {
    static TOTALS: [AtomicU64; 8] = [const { AtomicU64::new(0) }; 8];
    let calls = TOTALS[conversion as usize].fetch_add(1, Ordering::Relaxed) + 1;
    if calls.is_power_of_two() {
        tracing::info!(?conversion, calls, max, "corner draws: indirect path");
    }
}

const DIRECT_SOURCE: &str = r#"
cbuffer Layout : register(b0) {
    uint first_word;
    uint stride_words;
    uint count_word;
    uint maximum;
    uint vertices;
    uint has_counter;
};
ByteAddressBuffer args : register(t0);
StructuredBuffer<uint> counter : register(t1);
RWStructuredBuffer<uint> output_args : register(u0);

[numthreads(64, 1, 1)]
void main(uint id : SV_DispatchThreadID) {
    uint active = maximum;
    [branch] if (has_counter != 0) {
        active = min(active, counter[count_word]);
    }
    if (id >= active) {
        return;
    }
    uint at = (first_word + id * stride_words) * 4u;
    uint3 dispatch = args.Load3(at);
    uint groups = dispatch.x <= 65535u && dispatch.y != 0 && dispatch.z != 0 ? dispatch.x : 0;
    uint out_word = id * 4u;
    output_args[out_word] = groups != 0 ? vertices : 0;
    output_args[out_word + 1u] = groups;
    output_args[out_word + 2u] = 0;
    output_args[out_word + 3u] = 0;
}
"#;

fn make_direct() -> windows::core::Result<(ID3D12RootSignature, ID3D12PipelineState)> {
    let device = &host().ok_or_else(windows::core::Error::empty)?.device;
    let code = compile_source(DIRECT_SOURCE)?;
    let root = crate::host::root_signature_from_params(
        device,
        &[
            crate::host::root_param_constants(0, 6),
            crate::host::root_param_descriptor(D3D12_ROOT_PARAMETER_TYPE_SRV, 0),
            crate::host::root_param_descriptor(D3D12_ROOT_PARAMETER_TYPE_SRV, 1),
            crate::host::root_param_descriptor(D3D12_ROOT_PARAMETER_TYPE_UAV, 0),
        ],
    )?;
    // SAFETY: both the blob and root signature outlive pipeline creation.
    let pso = unsafe {
        device.CreateComputePipelineState(&D3D12_COMPUTE_PIPELINE_STATE_DESC {
            pRootSignature: std::mem::transmute_copy(&root),
            CS: D3D12_SHADER_BYTECODE {
                pShaderBytecode: code.GetBufferPointer().cast(),
                BytecodeLength: code.GetBufferSize(),
            },
            ..Default::default()
        })?
    };
    Ok((root, pso))
}

fn direct_words(offset: u64, count_offset: Option<u64>, stride: u32, max: u32, vertices: u32) -> Option<[u32; 6]> {
    if max == 0 || max > DIRECT_MAX || stride < 12 || !stride.is_multiple_of(4)
        || !offset.is_multiple_of(4) || count_offset.is_some_and(|off| !off.is_multiple_of(4))
    {
        return None;
    }
    let first = u32::try_from(offset / 4).ok()?;
    let stride = stride / 4;
    first.checked_add((max - 1).checked_mul(stride)?)?.checked_add(2)?.checked_mul(4)?;
    Some([first, stride, u32::try_from(count_offset.unwrap_or(0) / 4).ok()?, max, vertices, u32::from(count_offset.is_some())])
}

/// Record conversion at the draw's own position in the list. The original
/// GPU count also bounds ExecuteIndirect, so the inactive tail stays untouched.
pub(crate) fn direct_arguments(
    list: &HostList,
    (args, offset): (&ID3D12Resource, u64),
    counter: Option<(&ID3D12Resource, u64)>,
    stride: u32,
    max: u32,
    vertices: u32,
) -> Option<(ID3D12Resource, u64)> {
    let constants = direct_words(offset, counter.map(|(_, at)| at), stride, max, vertices)?;
    static PASS: OnceLock<Option<(ID3D12RootSignature, ID3D12PipelineState)>> = OnceLock::new();
    let (root, pso) = PASS.get_or_init(|| {
        make_direct().inspect_err(|error| {
            tracing::warn!(%error, "corner draws: direct conversion unavailable");
        }).ok()
    }).as_ref()?;
    let (scratch, at) = list.indirect_slot(u64::from(max) * u64::from(SLOT))?;
    crate::cardzones::own(list, CORNER_ARGUMENTS);
    crate::cardzones::export::command(list, "corner-convert", None);
    // SAFETY: the surrounding draw holds both refreshed input buffers and
    // the list owns the scratch allocation. Indirect barriers include SRV reads.
    unsafe {
        let l = &list.list;
        l.SetComputeRootSignature(root);
        l.SetPipelineState(pso);
        l.SetComputeRoot32BitConstants(0, constants.len() as u32, constants.as_ptr().cast(), 0);
        l.SetComputeRootShaderResourceView(1, args.GetGPUVirtualAddress());
        l.SetComputeRootShaderResourceView(2, counter.map_or(args, |(buffer, _)| buffer).GetGPUVirtualAddress());
        l.SetComputeRootUnorderedAccessView(3, scratch.GetGPUVirtualAddress() + at);
        l.Dispatch(max.div_ceil(64), 1, 1);
    }
    crate::barriers::wait(list, crate::barriers::Wait::ClampAfter);
    Some((scratch, at))
}

// The host copies indirect records were read from last: what a pass opens
// with besides the one of the execution that opens it, as the executions
// after it may read theirs from another one.
thread_local! {
    static RECENT: std::cell::RefCell<Vec<std::sync::Weak<crate::shadow::Shadow>>> =
        const { std::cell::RefCell::new(Vec::new()) };
}

/// The live [`RECENT`] sources, `first` put in front of the list. The fixed
/// return array avoids a heap allocation for every conversion pass.
fn recent(
    first: &std::sync::Arc<crate::shadow::Shadow>,
) -> [Option<(u64, ID3D12Resource)>; SOURCES - 1] {
    RECENT.with_borrow_mut(|copies| {
        let mut live = std::array::from_fn(|_| None);
        let mut next = 0;
        let first_id = first.id();
        copies.retain(|weak| {
            let Some(copy) = weak.upgrade() else {
                return false;
            };
            if copy.id() == first_id || next == live.len() {
                return false;
            }
            live[next] = Some((copy.id(), copy.buffer.clone()));
            next += 1;
            true
        });
        copies.insert(0, std::sync::Arc::downgrade(first));
        copies.truncate(SOURCES);
        live
    })
}

/// The records converted by one pass: its upload table, filled while the
/// list is recorded, and where the converted records are written. The
/// indirect dispatch dimensions track the number of unique jobs in the table.
pub(crate) struct Batch {
    /// The table (CPU address, [`TABLE`] bytes, alive until the list's
    /// reset).
    table: usize,
    /// The buffer and the offset of the first converted record.
    pub(crate) scratch: ID3D12Resource,
    base: u64,
    refresh: (u64, u64),
    epoch: u64,
    /// The host copies the pass reads, by number (0: none).
    sources: [u64; SOURCES],
    counter: Option<usize>,
    /// Jobs and their lookup table are inline: no per-pass heap allocations.
    known: [Job; JOBS as usize],
    lookup: [u16; HASH_SLOTS],
    known_len: usize,
    last_counted: Option<([u32; 6], u64)>,
}

// SAFETY: the table is the list's own upload memory; D3D12 objects are
// free-threaded. A batch lives in the draw state of one list.
unsafe impl Send for Batch {}

fn range_start(known: &[Job], prior: Option<usize>, len: usize, key: impl Fn(u32) -> Job) -> Option<usize> {
    let start = prior.filter(|&start| {
        known[start..].iter().take(len).enumerate().all(|(i, job)| *job == key(i as u32))
    }).unwrap_or(known.len());
    (len <= JOBS as usize - start).then_some(start)
}

impl Batch {
    pub(crate) fn valid(&self, list: &HostList) -> bool {
        self.refresh == list.refresh_key() && self.epoch == list.indirect_epoch()
    }

    /// Opens a batch in `list`: records the pass, which converts the
    /// records of the executions recorded after it, of `first`'s host copy
    /// and of the recent ones. Replaces the list's compute root signature
    /// and pipeline (the caller binds its own after). `None` without the
    /// pass, or without room.
    pub(crate) fn open(
        list: &HostList,
        first: &std::sync::Arc<crate::shadow::Shadow>,
        counter: Option<&ID3D12Resource>,
    ) -> Option<Batch> {
        let p = pass(counter.is_some())?;
        let bytes = if counter.is_some() { COUNT_TABLE } else { TABLE };
        let (jobs_resource, jobs_offset, jobs_gpu, jobs) = list.scratch_view(bytes)?;
        let (scratch, raw) = list.indirect_slot(u64::from(JOBS) * u64::from(SLOT) + 16)?;
        // Other indirect signatures can leave the cursor on a 4-byte boundary.
        let base = raw.next_multiple_of(16);
        let gpu = |b: &ID3D12Resource| {
            // SAFETY: a live buffer.
            Some(unsafe { b.GetGPUVirtualAddress() }).filter(|at| at.is_multiple_of(4))
        };
        // A source there is none of is the first again, which no job names.
        let mut ids = [0u64; SOURCES];
        let mut sources = [gpu(&first.buffer)?; SOURCES];
        ids[0] = first.id();
        let inputs = recent(first);
        list.keep_mesh_inputs(&inputs, counter);
        for (i, entry) in inputs.into_iter().enumerate() {
            if let Some((id, buffer)) = entry
                && let Some(at) = gpu(&buffer)
            {
                // Read only if a job names it; kept alive for the list.
                (ids[i + 1], sources[i + 1]) = (id, at);
            }
        }
        // SAFETY: the list's own upload memory, written before it runs. The
        // remaining header words are a DispatchIndirect record, initialized
        // to one group for the empty-batch case.
        unsafe {
            let header = jobs.cast::<u32>();
            header.write_volatile(0);
            header.add(1).write_volatile(1);
            header.add(2).write_volatile(1);
            header.add(3).write_volatile(1);
        }
        let out = gpu(&scratch)? + base;
        let count_gpu = if let Some(buffer) = counter {
            gpu(buffer)?
        } else { sources[0] };
        // SAFETY: an open list; our root signature and pipeline; live
        // buffers. The sources are read in the common state, ordered after
        // their writers by the title's barrier to execute-indirect (widened
        // to compute reads, `crate::barriers`); the place is the list's
        // indirect scratch, which no earlier execution of the list fetches
        // (`HostList::indirect_slot`).
        crate::cardzones::own(list, CORNER_ARGUMENTS);
        crate::cardzones::export::command(list, "corner-convert", Some(1));
        unsafe {
            let l = &list.list;
            l.SetComputeRootSignature(&p.root);
            l.SetPipelineState(&p.pso);
            for (i, source) in sources.into_iter().enumerate() {
                l.SetComputeRootShaderResourceView(i as u32, source);
            }
            l.SetComputeRootShaderResourceView(4, jobs_gpu);
            l.SetComputeRootUnorderedAccessView(5, out);
            l.SetComputeRootShaderResourceView(6, count_gpu);
            // The CPU fills the dispatch dimensions in the upload header as
            // jobs are added. ExecuteIndirect reads them only when the list
            // runs, so workgroups scale with actual jobs instead of JOBS.
            l.ExecuteIndirect(&p.dispatch, 1, &*jobs_resource, jobs_offset + 4, None, 0);
        }
        crate::barriers::wait(list, crate::barriers::Wait::ClampAfter);
        let passes = PASSES.fetch_add(1, Ordering::Relaxed) + 1;
        if passes.is_power_of_two() || passes.is_multiple_of(50_000) {
            let drawn = DRAWN.load(Ordering::Relaxed);
            tracing::info!(
                passes,
                drawn,
                per_pass = %format!("{:.1}", drawn as f64 / passes as f64),
                "corner draws: indirect mesh records converted on the card, one wait a pass"
            );
        }
        Some(Batch {
            table: jobs as usize,
            scratch,
            base,
            refresh: list.refresh_key(),
            epoch: list.indirect_epoch(),
            sources: ids,
            counter: counter.map(|c| c.as_raw() as usize),
            known: [Job::default(); JOBS as usize],
            lookup: [0; HASH_SLOTS],
            known_len: 0,
            last_counted: None,
        })
    }

    /// Where, in [`Batch::scratch`], the draw record of the mesh record at
    /// `offset` of the host copy `id` is once the pass has run, drawn as
    /// `vertices` vertices an instance and an instance a group: a job is
    /// added if there is none. `None` if the pass cannot read that copy or
    /// has no room left.
    fn place(&mut self, id: u64, offset: u64, vertices: u32) -> Option<u64> {
        let source = self.sources.iter().position(|&s| s == id)? as u32;
        let word = u32::try_from(offset / 4)
            .ok()
            .filter(|_| offset.is_multiple_of(4))?;
        word.checked_add(2)?.checked_mul(4)?;
        let key = Job::new(source, word, vertices);
        if self.known_len != 0 && self.known[self.known_len - 1] == key {
            return Some(self.base + (self.known_len - 1) as u64 * u64::from(SLOT));
        }
        let (slot, existing) = self.probe(key);
        if let Some(i) = existing {
            return Some(self.base + i as u64 * u64::from(SLOT));
        }
        let start = self.known_len;
        if start == JOBS as usize { return None; }
        self.append(key, slot);
        self.publish(start);
        Some(self.base + start as u64 * u64::from(SLOT))
    }
    /// A counted range cannot share a job with a different GPU count or ordinal.
    /// Keep it contiguous and respect the original count at conversion and draw.
    pub(crate) fn place_range(
        &mut self,
        id: u64,
        offset: u64,
        stride: u32,
        records: u32,
        vertices: u32,
        counter: Option<(&ID3D12Resource, u64)>,
    ) -> Option<u64> {
        if vertices > (u32::MAX >> 2) || self.counter != counter.map(|(b, _)| b.as_raw() as usize) {
            return None;
        }
        if let Some((_, count_at)) = counter {
            let source = self.sources.iter().position(|&s| s == id)? as u32;
            let [first, step, count_word, _, _, _] = direct_words(offset, Some(count_at), stride, records, vertices)?;
            // The batch identity includes the count resource. valid() guards
            // against intervening writes and changes of command list.
            let key = [source, first, step, count_word, records, vertices];
            if let Some((previous, at)) = self.last_counted
                && previous == key
            {
                return Some(at);
            }
            let start = self.known_len;
            if records as usize > JOBS as usize - start { return None; }
            let table = self.table as *mut u32;
            for i in 0..records {
                // SAFETY: four words per entry in COUNT_TABLE, bounded above.
                unsafe {
                    table.add(4 + 4 * (start + i as usize)).cast::<[u32; 4]>()
                        .write_volatile([vertices << 2 | source, first + i * step, count_word, i]);
                }
            }
            self.last_counted = Some((key, self.base + start as u64 * u64::from(SLOT)));
            self.known_len += records as usize;
            self.publish(start);
            return Some(self.base + start as u64 * u64::from(SLOT));
        }
        if records == 1 {
            return self.place(id, offset, vertices);
        }
        if records == 0 || stride < 12 || !stride.is_multiple_of(4) || !offset.is_multiple_of(4) {
            return None;
        }
        let source = self.sources.iter().position(|&s| s == id)? as u32;
        let first = u32::try_from(offset / 4).ok()?;
        let stride = stride / 4;
        first.checked_add((records - 1).checked_mul(stride)?)?.checked_add(2)?.checked_mul(4)?;
        let key = |i| Job::new(source, first + i * stride, vertices);

        let before = self.known_len;
        let (slot, prior) = self.probe(key(0));
        let start = range_start(&self.known[..before], prior, records as usize, key)?;
        let end = start + records as usize;
        if end > before {
            // Keep the draw contiguous even when only a prefix was cached.
            // Repeated keys point at the newest equivalent output slot.
            for i in before..end {
                let job = key((i - start) as u32);
                let slot = if i == start { slot } else { self.probe(job).0 };
                self.append(job, slot);
            }
            self.publish(before);
        }
        Some(self.base + start as u64 * u64::from(SLOT))
    }

    /// Return the lookup location on both hits and misses. At most half full.
    fn probe(&self, key: Job) -> (usize, Option<usize>) {
        let mut slot = job_hash(key);
        loop {
            let entry = self.lookup[slot];
            if entry == 0 { return (slot, None); }
            let i = usize::from(entry - 1);
            if self.known[i] == key { return (slot, Some(i)); }
            slot = (slot + 1) & (HASH_SLOTS - 1);
        }
    }

    fn append(&mut self, key: Job, slot: usize) {
        let i = self.known_len;
        self.known[i] = key;
        self.lookup[slot] = (i + 1) as u16;
        self.known_len += 1;
        let table = self.table as *mut u32;
        // SAFETY: the caller checked the job is inside the table.
        unsafe {
            table.add(4 + 2 * i).cast::<[u32; 2]>()
                .write_volatile([key.packed, key.word]);
        }
    }

    fn publish(&self, before: usize) {
        let table = self.table as *mut u32;
        // SAFETY: both words are in the batch upload header, read only once
        // the command list executes. Publish a contiguous run only once.
        unsafe {
            table.write_volatile(self.known_len as u32);
            let groups = self.known_len.div_ceil(64);
            if groups != before.div_ceil(64).max(1) {
                table.add(1).write_volatile(groups as u32);
            }
        }
    }

}

#[cfg(test)]
mod tests {
    use super::{DIRECT_MAX, JOBS, SLOT, TABLE, direct_words};

    #[test]
    fn counted_ranges_keep_their_word_stride_and_reject_invalid_addresses() {
        assert_eq!(direct_words(20, Some(12), 16, 3, 42), Some([5, 4, 3, 3, 42, 1]));
        assert_eq!(direct_words(0, None, 12, 1, 42), Some([0, 3, 0, 1, 42, 0]));
        assert!(direct_words(0, None, 12, DIRECT_MAX, 42).is_some());
        assert!(direct_words(0, None, 12, DIRECT_MAX + 1, 42).is_none());
        assert!(direct_words(0, None, 12, 0, 42).is_none());
        assert!(direct_words(0, Some(2), 12, 1, 42).is_none());
        assert!(direct_words(0, None, 8, 1, 42).is_none());
        assert!(direct_words(u64::from(u32::MAX) * 4, None, 12, 2, 42).is_none());
    }

    #[test]
    fn overlapping_ranges_keep_output_order_and_capacity() {
        let job = |word| super::Job::new(2, word, 384);
        let known = [job(0), job(3), job(6)];
        assert_eq!(super::range_start(&known, Some(1), 2, |i| job(3 + 3*i)), Some(1));
        assert_eq!(super::range_start(&known, Some(1), 4, |i| job(3 + 3*i)), Some(1));
        assert_eq!(super::range_start(&known, Some(1), 2, |i| job(3 + 9*i)), Some(3));
        assert_eq!(super::range_start(&known, None, JOBS as usize, job), None);
    }

    #[test]
    fn compile_corner_kernels() {
        assert!(super::compile_source(super::SOURCE).is_ok());
        assert!(super::compile_source(&format!("#define COUNTED 1\n{}", super::SOURCE)).is_ok());
        assert!(super::compile_source(super::DIRECT_SOURCE).is_ok());
    }

    #[test]
    fn a_pass_covers_its_table() {
        assert_eq!(JOBS % 64, 0);
        assert_eq!(TABLE, 16 + 8 * u64::from(JOBS));
        assert_eq!(super::COUNT_TABLE, 16 + 16 * u64::from(JOBS));
        assert!(super::SOURCES <= 4);
        assert_eq!(SLOT, 16);
    }
}

/// The proxy holds its own reference to the heap on success.
pub(crate) fn register_visibility(heap: *mut std::ffi::c_void, index: u32) -> bool {
    let Some(address) = export(c"MeshemuVisibility") else { return false; };
    // SAFETY: private v1 export of the local proxy. Caller supplies a live
    // ID3D12DescriptorHeap and a permanently reserved descriptor.
    unsafe {
        let register: unsafe extern "system" fn(*mut std::ffi::c_void, u32) -> u32 =
            std::mem::transmute(address);
        register(heap, index) != 0
    }
}
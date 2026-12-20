//! The headers of a mesh batch's indirect runs (`crate::mesh_fallback`), written by one small dispatch.
//!
//! Each run's header is the arguments of its draw, empty until the run's groups add their count to it. Written
//! as immediate values in the command list, they go through the card's front end one dword after the other with
//! every unit waiting; one dispatch writes them all at once (several times faster for a batch's headers,
//! measured once on a GTX 1080).

use std::ops::Range;

use windows::Win32::Graphics::Direct3D12::*;

use crate::host::HostList;
use crate::mesh_fallback::{draw_header, header_len};

// (Structured views, as `crate::indirect` has them: Wine's compiler has no methods of raw ones.)
const SOURCE: &str = r#"
cbuffer Runs : register(b0) { uint runs; };
// A run's header: its place in `to` in dwords, its first two dwords, and how many it has (the rest are zeros).
StructuredBuffer<uint4> headers : register(t0);
RWStructuredBuffer<uint4> to : register(u0);
[numthreads(32, 1, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    if (id.x < runs) {
        uint4 h = headers[id.x];
        // Headers begin on a 256-byte boundary. Only the fifth dword
        // belongs to the indexed header, leave its padding untouched.
        uint slot = h.x >> 2u;
        to[slot] = uint4(h.y, h.z, 0u, 0u);
        if (h.w > 4u) {
            to[slot + 1u].x = 0u;
        }
    }
}
"#;

struct Writer {
    root: ID3D12RootSignature,
    pso: ID3D12PipelineState,
}

// Up to a warp of consecutive windows in one reserved resource. Two
// 16-bit codes per root constant: 0 unused, 1 indexed, otherwise the
// vertex count of a plain draw. No upload allocation or SRV fetch.
const WINDOW_SOURCE: &str = r#"
cbuffer Runs : register(b0) { uint4 a, b, c, d; };
RWStructuredBuffer<uint4> to : register(u0);
[numthreads(32, 1, 1)]
void main(uint lane : SV_GroupIndex) {
    uint4 lo = lane < 8u ? a : b;
    uint4 hi = lane < 24u ? c : d;
    uint4 words = lane < 16u ? lo : hi;
    uint code = (words[(lane >> 1u) & 3u] >> ((lane & 1u) * 16u)) & 65535u;
    if (code != 0u) {
        uint slot = lane * STRIDE_IN_UINT4;
        // All indexed draws use one R32 view starting after header zero.
        // Only StartIndexLocation changes. Vertex IDs remain run-local.
        if (code == 1u) {
            to[slot] = uint4(0u, 1u, slot * 4u, 0u);
            to[slot + 1u].x = 0u;
        } else {
            to[slot] = uint4(code, 0u, 0u, 0u);
        }
    }
}
"#;

const WINDOW_WORDS: usize = 16;
const WINDOW_LIMIT: usize = 2 * WINDOW_WORDS;
const _: () = assert!(crate::mesh_fallback::SLOT_BYTES * WINDOW_LIMIT as u64 <= 1 << 31);

fn pack_windows(headers: &[(u64, u32, bool)], stride: u64) -> Option<[u32; WINDOW_WORDS]> {
    let base = headers.first()?.0;
    if headers.len() > WINDOW_LIMIT || base & 15 != 0 {
        return None;
    }
    let mut words = [0; WINDOW_WORDS];
    for (i, &(va, primitives, indexed)) in headers.iter().enumerate() {
        if va.wrapping_sub(base) != i as u64 * stride {
            return None;
        }
        let code = if indexed { 1 } else { primitives.checked_mul(3)? };
        if code == 0 || code > u16::MAX as u32 {
            return None;
        }
        words[i / 2] |= code << (16 * (i & 1));
    }
    Some(words)
}

fn make_window_writer(device: &ID3D12Device, stride: u64) -> windows::core::Result<Writer> {
    let root = crate::host::root_signature_from_params(
        device,
        &[
            crate::host::root_param_constants(0, WINDOW_WORDS as u32),
            crate::host::root_param_descriptor(D3D12_ROOT_PARAMETER_TYPE_UAV, 0),
        ],
    )?;
    let source = WINDOW_SOURCE.replace("STRIDE_IN_UINT4", &format!("{}u", stride / 16));
    let pso = crate::indirect::compute(device, &root, &source)?;
    Ok(Writer { root, pso })
}

fn record_windows(list: &HostList, w: &Writer, base: u64, words: &[u32; WINDOW_WORDS]) {
    let l = &list.list;
    // SAFETY: the caller has transitioned the single output resource to UAV.
    // The full constant block is supplied, including zeroes for unused lanes.
    unsafe {
        l.SetComputeRootSignature(&w.root);
        l.SetPipelineState(&w.pso);
        l.SetComputeRoot32BitConstants(0, WINDOW_WORDS as u32, words.as_ptr().cast(), 0);
        l.SetComputeRootUnorderedAccessView(1, base);
        l.Dispatch(1, 1, 1);
    }
}

/// True only if a shared-index header was actually recorded. All failures
/// precede the transition so the original writer can run unmodified.
pub(crate) fn write_windows(list: &HostList, headers: &[(u64, u32, bool)], before: impl FnOnce()) -> bool {
    use crate::mesh_fallback::SLOT_BYTES;
    static WRITER: std::sync::OnceLock<Option<Writer>> = std::sync::OnceLock::new();
    let Some(words) = pack_windows(headers, SLOT_BYTES) else { return false };
    let Some(w) = WRITER.get_or_init(|| {
        let device = &crate::host::host()?.device;
        match make_window_writer(device, SLOT_BYTES) {
            Ok(w) => Some(w),
            Err(e) => {
                tracing::warn!(error = %e, "mesh fallback: using ordinary headers and per-run index views");
                None
            }
        }
    }) else { return false };
    before();
    record_windows(list, w, headers[0].0, &words);
    true
}

// SAFETY: D3D12 objects are free-threaded.
unsafe impl Send for Writer {}
// SAFETY: as above.
unsafe impl Sync for Writer {}

fn writer() -> Option<&'static Writer> {
    static WRITER: std::sync::OnceLock<Option<Writer>> = std::sync::OnceLock::new();
    WRITER
        .get_or_init(|| {
            let device = &crate::host::host()?.device;
            let root = crate::host::root_signature_from_params(
                device,
                &[
                    crate::host::root_param_constants(0, 1),
                    crate::host::root_param_descriptor(D3D12_ROOT_PARAMETER_TYPE_SRV, 0),
                    crate::host::root_param_descriptor(D3D12_ROOT_PARAMETER_TYPE_UAV, 0),
                ],
            );
            match root.and_then(|root| Ok(Writer { pso: crate::indirect::compute(device, &root, SOURCE)?, root })) {
                Ok(w) => Some(w),
                Err(e) => {
                    tracing::warn!(error = %e, "mesh fallback: no pipeline for the batches' headers, written as immediate values");
                    None
                }
            }
        })
        .as_ref()
}

/// The headers that go in one dispatch, as ranges of `headers` (address, primitives a group, indexed) in order: those
/// the program reaches from the address of the first (a view's offsets have 32 bits).
fn together(headers: &[(u64, u32, bool)]) -> smallvec::SmallVec<[Range<usize>; 2]> {
    const REACH: u64 = (1 << 32) - 64;
    let mut out = smallvec::SmallVec::<[Range<usize>; 2]>::new();
    for (k, &(va, ..)) in headers.iter().enumerate() {
        match out.last_mut() {
            Some(r) if va.wrapping_sub(headers[r.start].0) < REACH => r.end = k + 1,
            _ => out.push(k..k + 1),
        }
    }
    out
}

/// Records the writing of `headers` (each run's host address, `max_primitives` and whether its draw is indexed) into
/// `list`, behind what `before` records, which leaves what holds them in the unordered access state; the caller orders
/// the runs after. Replaces the list's compute root signature and pipeline. False with nothing recorded, by `before`
/// neither, if there is no pipeline for it or no scratch memory.
pub(crate) fn write(list: &HostList, headers: &[(u64, u32, bool)], before: impl FnOnce()) -> bool {
    const RECORD: u64 = 16;
    if headers.is_empty() || headers.iter().any(|&(va, ..)| va & 15 != 0) {
        return false;
    }
    let Some(w) = writer() else { return false };
    let Some((from, to)) = list.scratch(headers.len() as u64 * RECORD) else { return false };
    before();
    let l = &list.list;
    // SAFETY: an open list; our root signature and pipeline; the records are inside the scratch memory just handed
    // out, the headers in live buffers.
    unsafe {
        l.SetComputeRootSignature(&w.root);
        l.SetPipelineState(&w.pso);
        // The usual 24 windows share a single reserved resource. Keep
        // the general range splitter for nonmonotone/large GPU addresses.
        for range in together(headers) {
            let base = headers[range.start].0;
            for (k, &(va, max_primitives, indexed)) in headers.iter().enumerate().take(range.end).skip(range.start) {
                let words = draw_header(max_primitives, indexed);
                let record = [((va - base) / 4) as u32, words[0], words[1], header_len(indexed) as u32];
                to.cast::<[u32; 4]>().add(k).write_unaligned(record);
            }
            l.SetComputeRoot32BitConstant(0, range.len() as u32, 0);
            l.SetComputeRootShaderResourceView(1, from + range.start as u64 * RECORD);
            l.SetComputeRootUnorderedAccessView(2, base);
            l.Dispatch((range.len() as u32).div_ceil(32), 1, 1);
        }
    }
    true
}

#[cfg(test)]
mod tests {
    use super::*;

    const GIB: u64 = 1 << 30;

    #[test]
    fn packed_windows_match_draw_arguments_and_reject_irregular_runs() {
        let stride = crate::mesh_fallback::SLOT_BYTES;
        let mut h = (0..32).map(|k| (8 * GIB + k * stride, 256 - k as u32, k % 3 == 0)).collect::<Vec<_>>();
        for n in 1..=32 {
            let words = pack_windows(&h[..n], stride).unwrap();
            for i in 0..32 {
                let code = (words[i / 2] >> ((i % 2) * 16)) & 65535;
                let (va, primitives, indexed) = h[i];
                assert_eq!(code, if i >= n { 0 } else if indexed { 1 } else { primitives * 3 });
                let first = (i as u64 * stride / 4) as u32;
                assert_eq!(h[0].0 + 256 + u64::from(first) * 4, va + 256);
            }
        }
        assert!(pack_windows(&[], stride).is_none());
        h.push((h[0].0 + 32 * stride, 12, true));
        assert!(pack_windows(&h, stride).is_none());
        h[1].0 += 256;
        assert!(pack_windows(&h[..2], stride).is_none());
        assert!(pack_windows(&[(0, 0, false)], stride).is_none());
        assert!(pack_windows(&[(0, 21846, false)], stride).is_none());
    }

    #[test]
    fn headers_within_4_gib_go_in_one_dispatch_and_the_others_in_another() {
        let at = |va: u64| (va, 1, false);
        // Windows of one reserved buffer in a row, then those of another below it, then one too far from the first.
        let runs = [at(8 * GIB), at(8 * GIB + (64 << 20)), at(12 * GIB - (64 << 20)), at(2 * GIB), at(2 * GIB), at(6 * GIB)];
        assert_eq!(together(&runs).as_slice(), &[0..3, 3..5, 5..6]);
        assert!(together(&[]).is_empty());
    }
}

/// What the card wrote, read back from it.
#[cfg(test)]
mod device_tests {
    use crate::host::host;
    use crate::hostmem::Pool;
    use windows::Win32::Graphics::Direct3D12::*;

    #[test]
    #[ignore = "requires a hardware D3D12 adapter"]
    fn one_dispatch_writes_the_header_of_every_run_and_nothing_else() {
        check_headers(false);
    }

    #[test]
    #[ignore = "requires a hardware D3D12 adapter"]
    fn packed_windows_write_only_the_requested_headers_with_local_indices() {
        check_headers(true);
    }

    fn check_headers(packed: bool) {
        let host = host().expect("a D3D12 device");
        let list = host.new_list().unwrap();
        // More runs than one group of the program has threads, each in a room of its own, plain and indexed in turns.
        const RUNS: usize = 70;
        const ROOM: usize = 1024;
        let len = (RUNS * ROOM) as u64;
        let buffer = host.uav_buffer(Pool::Geometry, len).unwrap();
        let (dirty, to) = list.upload(host, len).unwrap();
        // SAFETY: `len` mapped bytes.
        unsafe { std::ptr::write_bytes(to, 0xa5, len as usize) };
        // SAFETY: a live buffer.
        let va = unsafe { buffer.GetGPUVirtualAddress() };
        let headers: Vec<(u64, u32, bool)> =
            (0..RUNS).map(|k| (va + (k * ROOM) as u64, 10 + k as u32, k % 2 == 1)).collect();
        let back = host.read_back_buffer(Pool::ReadBack, len).unwrap();
        let writer = packed.then(|| super::make_window_writer(&host.device, ROOM as u64).unwrap());
        let wait = D3D12_RESOURCE_BARRIER { Type: D3D12_RESOURCE_BARRIER_TYPE_UAV, ..Default::default() };
        let into = |before, after| [crate::host::transition(&buffer, before, after)];
        // SAFETY: an open list and live buffers.
        unsafe {
            list.list.CopyBufferRegion(&buffer, 0, &dirty, 0, len);
            list.list.ResourceBarrier(&into(D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS));
            if let Some(writer) = &writer {
                for chunk in headers.chunks(super::WINDOW_LIMIT) {
                    let words = super::pack_windows(chunk, ROOM as u64).unwrap();
                    super::record_windows(&list, writer, chunk[0].0, &words);
                }
            } else {
                assert!(super::write(&list, &headers, || ()), "not recorded");
            }
            list.list.ResourceBarrier(&[wait]);
            list.list.ResourceBarrier(&into(D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE));
            list.list.CopyBufferRegion(&back, 0, &buffer, 0, len);
        }
        list.note_gpu_work();
        list.close();
        host.execute(&[&list]);
        let mut data = std::ptr::null_mut();
        // SAFETY: a read-back buffer of `len` bytes that the card has finished with.
        let got = unsafe {
            back.Map(0, None, Some(&mut data)).unwrap();
            std::slice::from_raw_parts(data.cast::<u32>(), len as usize / 4).to_vec()
        };
        for (k, &(_, most, indexed)) in headers.iter().enumerate() {
            let mut args = super::draw_header(most, indexed);
            if packed && indexed {
                args[2] = ((k % super::WINDOW_LIMIT) * ROOM / 4) as u32;
            }
            let words = &args[..super::header_len(indexed)];
            let room = &got[k * ROOM / 4..][..ROOM / 4];
            assert_eq!(&room[..words.len()], words, "run {k}");
            assert!(room[words.len()..].iter().all(|&w| w == 0xa5a5_a5a5), "run {k}: written past its header");
        }
    }
}

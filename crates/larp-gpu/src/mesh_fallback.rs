//! The mesh fallback (a host without mesh shaders; after pull request 2581 by
//! qhukz13, see the README's credits) as it is recorded on a command list:
//! the mesh program as compute writing each group's outputs to the mesh
//! buffer (`larp_shader::emit::MESH_OUT_BYTES`),
//! then a triangle list drawn from them through the pass-through vertex shader
//! (`larp_shader::emit::mesh_vs`). The draw path binds the pipelines and their
//! root arguments, the mesh buffer's among them (`crate::draw`); what is
//! recorded between and after them is here.
//!
//! The buffer holds [`SLOTS`] slots (one when the card has no room for
//! them) of [`SLOT_BYTES`] each, the bytes the shaders expect the whole buffer to have (their root arguments
//! are bound at a run's address in it, and they address from there). Runs go
//! in batches (`crate::draw::State::flush_mesh_batch_for`): nothing of a run
//! is recorded at the title's dispatch; at the batch's flush the indirect
//! runs' headers are written in one go ([`batch_begin`]), the batch's mesh
//! programs are dispatched one after the other, each into its own part of the
//! buffer, then the buffer is made readable once and their draws follow one
//! after the other. A run by itself costs three barriers (four for an
//! indirect one) and a switch from compute to graphics and back; a batch
//! costs three barriers (four with indirect runs) and one switch. One batch in [`SAMPLE_EVERY`] with indirect runs copies their
//! group counts back ([`sampler`]): the frame line says what their groups
//! took, the measure for how much room an indirect run needs.
//!
//! A batched run takes only the bytes its groups write ([`footprint`]: the
//! header and a slot a group, rounded up to [`PACK_ALIGN`]), so a batch holds
//! as many runs as the buffer has room for; a run of unknown group count (an
//! indirect dispatch) takes a whole slot. With the [`windows`] (tiled resources tier 2,
//! unless `LARP_MESH_WINDOWS` is 0), a batched indirect run takes a window of
//! a reserved buffer instead, a slot's worth of address with half a slot of
//! memory behind it, so a batch holds as many of them as there are windows.
//!
//! The buffer starts and ends each list in COMMON. Consecutive batches
//! on one list may transition the windows directly from read to write.

use std::sync::atomic::{AtomicU64, Ordering};

use windows::Win32::Graphics::Direct3D::{D3D_PRIMITIVE_TOPOLOGY, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST};
use windows::Win32::Graphics::Direct3D12::{
    D3D12_HEAP_FLAG_NONE, D3D12_HEAP_PROPERTIES, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_BARRIER,
    D3D12_RESOURCE_BARRIER_TYPE_UAV, D3D12_RESOURCE_DESC,
    D3D12_RESOURCE_DIMENSION_BUFFER, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST,
    D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT,
    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATES,
    D3D12_TEXTURE_LAYOUT_ROW_MAJOR, D3D12_WRITEBUFFERIMMEDIATE_PARAMETER, ID3D12CommandSignature,
    ID3D12GraphicsCommandList,
    ID3D12GraphicsCommandList2, ID3D12GraphicsCommandList7, ID3D12Resource,
};
use windows::Win32::Graphics::Dxgi::Common::DXGI_SAMPLE_DESC;
use windows::core::Interface;

use crate::host::transition;

/// One-time placement hint for scratch space rewritten by every batch.
/// Only committed buffers and dedicated physical heaps are eligible.
/// No forced residency, per-frame calls, or change to the allocation budget.
fn prefer_local(obj: &impl Interface) {
    use windows::Win32::Graphics::Direct3D12::{
        D3D12_RESIDENCY_PRIORITY_HIGH, ID3D12Device1, ID3D12Pageable,
    };
    let Some(host) = crate::host::host() else { return };
    let (Ok(device), Ok(pageable)) = (host.device.cast::<ID3D12Device1>(), obj.cast::<ID3D12Pageable>()) else {
        return;
    };
    let objects = [Some(pageable)];
    let priorities = [D3D12_RESIDENCY_PRIORITY_HIGH];
    // SAFETY: one live pageable on this device and one corresponding priority.
    if let Err(error) = unsafe { device.SetResidencyPriority(1, objects.as_ptr(), priorities.as_ptr()) } {
        static WARNED: std::sync::Once = std::sync::Once::new();
        WARNED.call_once(|| tracing::warn!(%error, "mesh scratch priority unavailable; using driver default"));
    }
}

fn prefer_mesh_memory() -> bool {
    static ON: std::sync::OnceLock<bool> = std::sync::OnceLock::new();
    *ON.get_or_init(|| std::env::var("LARP_MESH_RESIDENCY").as_deref() == Ok("1"))
}

/// Tens of thousands of runs can be recorded per frame. Retain the fields and
/// the shared pipeline name, and format only when a failure needs the trail.
pub(crate) enum Trace {
    Direct { name: std::sync::Arc<str>, x: u32, max_primitives: u32, offset: u64 },
    Indirect { name: std::sync::Arc<str>, at: u64, stride: u32, counted: bool, max_primitives: u32, offset: u64 },
    Flush { why: u8, runs: usize, drawn: u64, used: u64, windowed: u32 },
    Single(String),
}

impl std::fmt::Display for Trace {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        match self {
            Self::Direct { name, x, max_primitives, offset } => {
                write!(f, "{name} direct x={x} max_primitives={max_primitives} at={offset:#x} (drawn at the batch's flush)")
            }
            Self::Indirect { name, at, stride, counted, max_primitives, offset } => write!(
                f,
                "{name} indirect at={at:#x} stride={stride} counted={counted} max_primitives={max_primitives} \
                 offset={offset:#x} (drawn at the batch's flush)"
            ),
            Self::Flush { why, runs, drawn, used, windowed } => write!(
                f,
                "flush for {}: {runs} runs, {drawn} drawn, {used} bytes, {windowed} windows",
                WHY[usize::from(*why)]
            ),
            Self::Single(text) => f.write_str(text),
        }
    }
}

static TRAIL: std::sync::Mutex<std::collections::VecDeque<Trace>> =
    std::sync::Mutex::new(std::collections::VecDeque::new());
const TRAIL_RUNS: usize = 24;

pub(crate) fn note(run: Trace) {
    let mut trail = TRAIL.lock().unwrap_or_else(|e| e.into_inner());
    if trail.len() == TRAIL_RUNS {
        trail.pop_front();
    }
    trail.push_back(run);
}

/// The last mesh runs as text to add to a failure report, oldest first.
pub(crate) fn trail() -> String {
    let trail = TRAIL.lock().unwrap_or_else(|e| e.into_inner());
    if trail.is_empty() {
        return String::new();
    }
    let runs: Vec<_> = trail.iter().map(ToString::to_string).collect();
    format!("; the last mesh runs as compute, oldest first: [{}]", runs.join(" | "))
}

/// Bytes of one slot of the mesh buffer: what the shaders take the buffer
/// for ([`larp_shader::emit::MESH_OUT_BYTES`]).
pub(crate) const SLOT_BYTES: u64 = larp_shader::emit::MESH_OUT_BYTES as u64;

/// The slots the buffer gets: two, or one when the card has no room for them.
pub(crate) const SLOTS: u32 = 2;

/// A packed run's bytes are rounded up to this: the header's size, so every
/// run's root views are bound at an address aligned as the buffer's own.
pub(crate) const PACK_ALIGN: u64 = larp_shader::emit::MESH_OUT_HEADER as u64;

/// The device-local buffer mesh programs run as compute write to, made
/// once: [`SLOTS`] slots of [`SLOT_BYTES`], or one. It starts and ends
/// each use in the common state.
pub(crate) struct MeshBuffer {
    pub(crate) resource: ID3D12Resource,
    /// The buffer's host address (its first byte's).
    pub(crate) va: u64,
    /// Its bytes: its slots' (two, or one when the card had no room for them) of [`SLOT_BYTES`].
    pub(crate) bytes: u64,
}

impl MeshBuffer {
    /// The host address `offset` bytes into the buffer: where the mesh
    /// program's root UAV and the vertex shader's root SRV are bound for a
    /// run there.
    pub(crate) fn va_at(&self, offset: u64) -> u64 {
        self.va + offset
    }
}

/// Whether the variable `name` is set to `0`, `off`, `false` or `no` (any
/// case).
fn turned_off(name: &str) -> bool {
    std::env::var(name).is_ok_and(|v| matches!(v.trim().to_ascii_lowercase().as_str(), "0" | "off" | "false" | "no"))
}

/// `LARP_MESH_BATCH`: off at `0`, `off`, `false` or `no` (any case); on
/// otherwise.
fn batch_asked() -> bool {
    !turned_off("LARP_MESH_BATCH")
}

/// The bytes of the buffer a run of `groups` groups of a mesh program with
/// `layout` takes from where its root views are bound: the header, then a
/// slot a group (groups from the cap on share the sink slot after the last:
/// `MeshOut::groups_cap`), rounded up to [`PACK_ALIGN`]; a whole slot for a
/// run of unknown group count (an indirect dispatch), or when runs are not
/// batched. Never more than a slot: the program addresses within one.
pub(crate) fn footprint(layout: &larp_shader::emit::MeshOut, groups: Option<u32>) -> u64 {
    let Some(groups) = groups.filter(|_| batching()) else {
        return SLOT_BYTES;
    };
    let slots = u64::from(groups.min(layout.groups_cap().saturating_add(1)));
    let bytes = u64::from(larp_shader::emit::MESH_OUT_HEADER) + slots * u64::from(layout.group_bytes());
    bytes.div_ceil(PACK_ALIGN).saturating_mul(PACK_ALIGN).min(SLOT_BYTES)
}

/// The mesh buffer, made at the first ask ([`MeshBuffer`]); `None` without a
/// host or room for one slot.
pub(crate) fn buffer() -> Option<&'static MeshBuffer> {
    static BUFFER: std::sync::OnceLock<Option<MeshBuffer>> = std::sync::OnceLock::new();
    BUFFER
        .get_or_init(|| {
            let host = crate::host::host()?;
            let mut slots = SLOTS;
            let b = loop {
                let size = u64::from(slots) * SLOT_BYTES;
                if let Some(b) = host.uav_buffer(crate::hostmem::Pool::Geometry, size) {
                    break b;
                }
                if slots == 1 {
                    return None;
                }
                tracing::warn!(
                    slots,
                    mib = size >> 20,
                    "mesh fallback: the card has no room for the mesh buffer's slots; one slot"
                );
                slots = 1;
            };
            if prefer_mesh_memory() {
                prefer_local(&b);
            }
            let bytes = u64::from(slots) * SLOT_BYTES;
            let batched = batch_asked();
            tracing::info!(
                slots,
                mib = bytes >> 20,
                batched,
                "mesh fallback: the mesh buffer (mesh programs run as compute)"
            );
            // SAFETY: a live buffer.
            let va = unsafe { b.GetGPUVirtualAddress() };
            Some(MeshBuffer { resource: b, va, bytes })
        })
        .as_ref()
}

/// Room for batched indirect runs ([`windows`]): a reserved buffer of
/// [`Windows::count`] windows of [`SLOT_BYTES`] of address each (what the
/// shaders may address from where their views are bound), the first
/// [`Windows::backed`] bytes of each with card memory behind them and the
/// rest unmapped. An indirect run's group count is on the card only; in a
/// window its groups write where they would in a slot of the buffer, and
/// those past the memory ([`window_mib_asked`]) are
/// dropped, as writes to unmapped tiles are from tiled resources tier 2
/// (reads of them give zeros: a dropped group draws nothing). So a batch
/// holds as many indirect runs as windows, for half the memory each
/// instead of a whole slot of the buffer. Starts and ends each batch in the
/// common state, as the buffer does.
///
/// The windows lie in reserved buffers of at most [`WINDOWS_A_PART`] windows each (4 GiB of
/// address): with more in one buffer, runs in windows past its first 4 GiB drew broken geometry
/// on a GTX 1080 (driver 582.78), as if an offset into the buffer were cut to 32 bits on the way
/// (the draws' arguments are read at such an offset). A
/// window's offset ([`Windows::offset`]) still counts across all of them; [`Windows::va_at`] and
/// [`Windows::resource_at`] find its buffer.
pub(crate) struct Windows {
    parts: Vec<std::sync::Arc<crate::sparse::Sparse>>,
    /// Each part's first byte's host address.
    vas: Vec<u64>,
    /// The windows' memory, held for the process.
    _spans: Vec<crate::sparse::Span>,
    /// The windows.
    pub(crate) count: u32,
    /// The bytes with memory at the start of each window.
    pub(crate) backed: u64,
}

/// The most windows one reserved buffer holds ([`Windows`]): 4 GiB of address.
pub(crate) const WINDOWS_A_PART: u32 = ((1u64 << 32) / SLOT_BYTES) as u32;

#[cfg(test)]
#[test]
fn every_window_lies_below_4_gib_of_its_part() {
    for k in 0..512u32 {
        for inside in [0, 4, SLOT_BYTES - 4] {
            let (part, at) = Windows::part(Windows::offset(k) + inside);
            assert_eq!(part, (k / WINDOWS_A_PART) as usize);
            assert_eq!(at, u64::from(k % WINDOWS_A_PART) * SLOT_BYTES + inside);
            assert!(at < 1 << 32);
        }
    }
}

impl Windows {
    /// The part an offset counted across the windows lies in, and the offset in that part.
    fn part(offset: u64) -> (usize, u64) {
        let k = offset / SLOT_BYTES;
        let part = k / u64::from(WINDOWS_A_PART);
        (part as usize, offset - part * u64::from(WINDOWS_A_PART) * SLOT_BYTES)
    }

    /// The host address of the byte at `offset` (counted across the windows).
    pub(crate) fn va_at(&self, offset: u64) -> u64 {
        let (part, at) = Self::part(offset);
        self.vas[part] + at
    }

    /// The buffer that holds the byte at `offset` (counted across the windows), and its offset
    /// there.
    pub(crate) fn resource_at(&self, offset: u64) -> (&ID3D12Resource, u64) {
        let (part, at) = Self::part(offset);
        (self.parts[part].resource(), at)
    }

    /// Every part's barrier from `before` to `after`.
    pub(crate) fn transitions(&self, before: D3D12_RESOURCE_STATES, after: D3D12_RESOURCE_STATES) -> smallvec::SmallVec<[D3D12_RESOURCE_BARRIER; 2]> {
        self.parts.iter().map(|p| transition(p.resource(), before, after)).collect()
    }

    /// The byte offset of window `k`, counted across the windows.
    pub(crate) fn offset(k: u32) -> u64 {
        u64::from(k) * SLOT_BYTES
    }
}

/// `LARP_MESH_WINDOWS`: how many windows ([`Windows`]), 0 for none (indirect runs then
/// take a slot of the buffer each); 24 unless set, at most 256.
fn windows_asked() -> u32 {
    std::env::var("LARP_MESH_WINDOWS")
        .ok()
        .and_then(|v| v.trim().parse::<u32>().ok())
        .map_or(24, |n| n.min(256))
}

/// A power of two of MiB from 1 to 32 (others rounded down) in the variable `name`, `default`
/// unless set.
fn mib_asked(name: &str, default: u64) -> u64 {
    std::env::var(name).ok().and_then(|v| v.trim().parse::<u64>().ok()).map_or(default, |n| 1 << n.clamp(1, 32).ilog2())
}

/// The memory behind each window in MiB unless `LARP_MESH_WINDOW_MIB` says otherwise.
const WINDOW_MIB: u64 = 32;

/// `LARP_MESH_WINDOW_MIB`: the memory behind each window in MiB, [`WINDOW_MIB`] unless set (a run
/// that needs more loses the rest of its geometry): a power of two from 1 to 32 (others rounded
/// down), so a window's memory is whole chunks of the reserved buffer (windows start
/// [`SLOT_BYTES`] apart) and pieces of the heaps (at most 32 MiB).
fn window_mib_asked() -> u64 {
    mib_asked("LARP_MESH_WINDOW_MIB", WINDOW_MIB)
}

/// The largest indirect run the frame line's samples showed on a GTX 1080: 30,690 KiB.
#[cfg(test)]
#[test]
fn a_window_holds_the_largest_sampled_run() {
    assert!(WINDOW_MIB << 20 >= 30_690 << 10);
}

// Each span is retained for the process. Empty space on the loading
// screen is not room we can spend permanently. Limit batch width, never
// the capacity of an individual run: draw.rs flushes at FULL_WINDOWS.
fn automatic_windows(
    physical: u64,
    figures: Option<crate::cardmem::Figures>,
    compact: bool,
    corner: bool,
    bytes: u64,
) -> u32 {
    let budget = figures.map_or(0, |f| f.budget);
    let usable = match (physical, budget) {
        (0, n) | (n, 0) => n,
        (a, b) => a.min(b),
    };
    if usable > 0 && usable <= (8 << 30) {
        return if usable <= (6 << 30) { 8 } else { 12 };
    }
    if compact { return 16; }
    if !corner { return 24; }
    let free = figures.map_or(0, |f| f.target().min(f.system).saturating_sub(f.used));
    let affordable = free.saturating_sub(1 << 30) / bytes;
    if affordable >= 32 { 32 } else if affordable >= 28 { 28 } else { 24 }
}

#[test]
fn mesh_window_backing_is_bounded_even_on_an_empty_loading_screen() {
    use crate::cardmem::Figures;
    let size = WINDOW_MIB << 20;
    let f = Figures { budget: 7085 << 20, system: 7085 << 20, used: 0 };
    assert_eq!(automatic_windows(8 << 30, Some(f), false, true, size), 12);
    assert_eq!(automatic_windows(8 << 30, None, false, true, size), 12);
    assert_eq!(automatic_windows(6 << 30, Some(f), false, true, size), 8);
    let large = Figures { budget: 11 << 30, system: 11 << 30, used: 0 };
    assert_eq!(automatic_windows(12 << 30, Some(large), false, true, size), 32);
    assert_eq!(automatic_windows(12 << 30, Some(large), true, true, size), 16);
}

/// The windows for batched indirect runs ([`Windows`]), made at the first ask; `None` with
/// batches off, `LARP_MESH_WINDOWS` 0, below tiled resources tier 2, or where the reserved
/// buffer or its memory cannot be had (said): indirect runs then take a slot of the buffer.
pub(crate) fn windows() -> Option<&'static Windows> {
    static WINDOWS: std::sync::OnceLock<Option<Windows>> = std::sync::OnceLock::new();
    WINDOWS
        .get_or_init(|| {
            let requested = windows_asked();
            let count = if requested == 24 {
                let figures = crate::cardmem::figures();
                let physical = crate::host::host().map_or(0, |h| h.adapter_memory());
                automatic_windows(physical, figures, crate::pipeline::compact_memory(),
                    crate::corner::enabled(), window_mib_asked() << 20)
            } else { requested };
            if count == 0 || !batching() {
                return None;
            }
            let backed = window_mib_asked() << 20;
            let parts: Option<Vec<_>> = (0..count.div_ceil(WINDOWS_A_PART))
                .map(|p| {
                    let n = (count - p * WINDOWS_A_PART).min(WINDOWS_A_PART);
                    crate::sparse::Sparse::new(
                        u64::from(n) * SLOT_BYTES,
                        backed,
                        D3D12_RESOURCE_STATE_COMMON,
                        crate::sparse::Class::Geometry,
                    )
                })
                .collect();
            let Some(parts) = parts else {
                tracing::warn!(count, "mesh fallback: no reserved buffer for indirect runs' windows; each takes a slot of the mesh buffer");
                return None;
            };
            let spans: Option<Vec<_>> = (0..count)
                .map(|k| {
                    let (part, at) = Windows::part(Windows::offset(k));
                    parts[part].span(at, backed)
                })
                .collect();
            let Some(spans) = spans else {
                tracing::warn!(count, mib = backed >> 20, "mesh fallback: no memory for indirect runs' windows; each takes a slot of the mesh buffer");
                return None;
            };
            if prefer_mesh_memory() {
                // All spans succeeded and are held for the life of Windows.
                // Never promote the virtual resource or a shared heap.
                for heap in spans.iter().filter_map(crate::sparse::Span::dedicated_heap) {
                    prefer_local(&heap);
                }
            }
            // SAFETY: live buffers.
            let vas: Vec<u64> = parts.iter().map(|p| unsafe { p.resource().GetGPUVirtualAddress() }).collect();
            tracing::info!(
                count,
                mib_each = backed >> 20,
                buffers = parts.len(),
                mib = (u64::from(count) * backed) >> 20,
                "mesh fallback: windows for batched indirect runs (a reserved buffer, the start of each window mapped)"
            );
            Some(Windows { parts, vas, _spans: spans, count, backed })
        })
        .as_ref()
}

/// Whether mesh runs go in batches (module comment): on with the mesh buffer
/// unless `LARP_MESH_BATCH` turns it off.
pub(crate) fn batching() -> bool {
    static ON: std::sync::OnceLock<bool> = std::sync::OnceLock::new();
    *ON.get_or_init(|| batch_asked() && buffer().is_some())
}

/// Per frame line ([`counts_text`]): the title's mesh dispatches that
/// reached the fallback; batches flushed and runs pushed in them; runs by
/// themselves (not batched; with an occlusion query open, counted apart
/// too); batches flushed with no run drawn; runs
/// of indirect dispatches; the bytes of the buffer the batches took and the
/// most runs one held; then the batches' flushes by what called for them
/// ([`WHY`], from [`WHY_FIRST`] on).
static COUNTS: [AtomicU64; WHY_FIRST + WHY.len()] = [const { AtomicU64::new(0) }; WHY_FIRST + WHY.len()];
pub(crate) const BATCHES: usize = 0;
pub(crate) const BATCHED_RUNS: usize = 1;
pub(crate) const SINGLE_RUNS: usize = 2;
pub(crate) const EMPTY_BATCHES: usize = 3;
pub(crate) const DISPATCHES: usize = 4;
pub(crate) const SINGLE_QUERIES: usize = 5;
pub(crate) const INDIRECT_RUNS: usize = 6;
pub(crate) const BATCH_BYTES: usize = 7;
pub(crate) const BATCH_LARGEST: usize = 8;
/// Runs of the hybrid path drawn indexed.
pub(crate) const INDEXED: usize = 9;
pub(crate) const GUARDED: usize = 10;
pub(crate) const PACKED_HEADERS: usize = 11;
pub(crate) const INDEX_REUSE: usize = 12;
pub(crate) const WHY_FIRST: usize = 13;

pub(crate) fn shared_indices() -> bool {
    static ON: std::sync::OnceLock<bool> = std::sync::OnceLock::new();
    *ON.get_or_init(|| cfg!(feature = "game-paths") && larp_shader::emit::host_nvidia()
        && !turned_off("LARP_MESH_SHARED_INDICES"))
}

/// Preserve the ordinary zero-fill for shaders without a proven final store.
pub(crate) fn single_write() -> bool {
    static ON: std::sync::OnceLock<bool> = std::sync::OnceLock::new();
    cfg!(feature = "game-paths") && larp_shader::emit::host_nvidia()
        && *ON.get_or_init(|| !turned_off("LARP_MESH_SINGLE_WRITE"))
}

/// Specialize before the first allocation, without creating any resources
/// on pipeline workers. The batch also checks its actual backing at use.
pub(crate) fn compact_bytes() -> u32 {
    static BYTES: std::sync::OnceLock<u32> = std::sync::OnceLock::new();
    *BYTES.get_or_init(|| {
        if windows_asked() == 0 { SLOT_BYTES as u32 } else { (window_mib_asked() << 20) as u32 }
    })
}

/// Independent of the dispatch-count experiment. The sampler reads dense
/// group counts, so it always uses the unmodified producer.
pub(crate) fn compact_depth() -> bool {
    static ON: std::sync::OnceLock<bool> = std::sync::OnceLock::new();
    cfg!(feature = "game-paths") && larp_shader::emit::host_nvidia()
        && larp_shader::emit::host_max_wave() == 32
        && *ON.get_or_init(|| !turned_off("LARP_MESH_COMPACT_DEPTH"))
}

/// Only carry the reserved windows over a capacity flush. The caller has
/// already checked the next indirect command and will push it on this list.
pub(crate) fn chain_windows() -> bool {
    static ON: std::sync::OnceLock<bool> = std::sync::OnceLock::new();
    *ON.get_or_init(|| cfg!(feature = "game-paths") && !turned_off("LARP_MESH_CHAIN_WINDOWS"))
}

/// The experimental route is selectable without changing the user profile.
pub(crate) fn fast() -> bool {
    static ON: std::sync::OnceLock<bool> = std::sync::OnceLock::new();
    *ON.get_or_init(|| std::env::var("LARP_MESH_FAST").as_deref() == Ok("1"))
}

/// D3D12 clamps count to MaxCommandCount=1. For a single uncounted
/// dispatch its X argument is already a 0/positive predicate. Never
/// replace the game's own count. No CPU readback or additional dispatch.
pub(crate) fn gate<'a, T>(
    arguments: &'a T,
    offset: u64,
    count: Option<(&'a T, u64)>,
    enabled: bool,
) -> Option<(&'a T, u64)> {
    count.or_else(|| enabled.then_some((arguments, offset)))
}

#[test]
fn indirect_gate_only_uses_x_when_there_is_no_count() {
    assert_eq!(gate(&1, 44, None, true), Some((&1, 44)));
    assert_eq!(gate(&1, 44, None, false), None);
    assert_eq!(gate(&1, 44, Some((&2, 8)), true), Some((&2, 8)));
    assert_eq!(gate(&1, 44, Some((&2, 8)), false), Some((&2, 8)));
}

/// What a batch's flush was called for, as `crate::draw::State::flush_mesh_batch_for`
/// is told: the index into [`WHY`].
pub(crate) const FULL: u8 = 0;
pub(crate) const DRAW: u8 = 1;
pub(crate) const DISPATCH: u8 = 2;
pub(crate) const BARRIER: u8 = 3;
pub(crate) const COPY: u8 = 4;
pub(crate) const QUERY: u8 = 5;
pub(crate) const TARGETS: u8 = 6;
pub(crate) const HEAPS: u8 = 7;
pub(crate) const END: u8 = 8;
pub(crate) const LAYER: u8 = 9;
pub(crate) const SINGLE: u8 = 10;
/// The batch's runs hit the mesh buffer's room (`mesh_batch_used` vs `b.bytes`),
/// not the windows.
pub(crate) const FULL_DIRECT: u8 = 11;
/// The batch's runs hit the windows' room (`mesh_batch_windows` vs `w.count`),
/// not the mesh buffer.
pub(crate) const FULL_WINDOWS: u8 = 12;
/// The causes' names, by the constants above.
pub(crate) const WHY: [&str; 13] = [
    "the buffer full",           // 0 FULL (batch run limit)
    "a draw of the title's",     // 1 DRAW
    "a dispatch",                // 2 DISPATCH
    "a barrier",                 // 3 BARRIER
    "a copy or clear",           // 4 COPY
    "a query",                   // 5 QUERY
    "other targets",             // 6 TARGETS
    "other descriptor heaps",    // 7 HEAPS
    "the list's end",            // 8 END
    "a pass of the layer's",     // 9 LAYER
    "a run by itself",           // 10 SINGLE
    "the direct buffer full",    // 11 FULL_DIRECT
    "the windows full",          // 12 FULL_WINDOWS
];

/// `n` more of [`COUNTS`]' `what`.
pub(crate) fn count(what: usize, n: u64) {
    if cfg!(feature = "quiet") {
        return;
    }
    COUNTS[what].fetch_add(n, Ordering::Relaxed);
}

/// [`COUNTS`]' `what` at least `n`.
pub(crate) fn count_most(what: usize, n: u64) {
    if cfg!(feature = "quiet") {
        return;
    }
    COUNTS[what].fetch_max(n, Ordering::Relaxed);
}

/// The counts since the last ask, as text for the frame line (empty while
/// nothing ran).
pub(crate) fn counts_text(frames: f64) -> String {
    let counts = COUNTS.each_ref().map(|c| c.swap(0, Ordering::Relaxed));
    let [batches, runs, single, empty, dispatches, queries, indirect, bytes, largest] =
        [BATCHES, BATCHED_RUNS, SINGLE_RUNS, EMPTY_BATCHES, DISPATCHES, SINGLE_QUERIES, INDIRECT_RUNS, BATCH_BYTES, BATCH_LARGEST]
            .map(|i| counts[i]);
    if dispatches + batches + runs + single == 0 {
        return String::new();
    }
    let per = |n: u64| n as f64 / frames.max(1.0);
    let mut s = format!(
        "; mesh dispatches run as compute per frame: {:.0}: {:.0} in {:.0} batches ({:.1} a batch, the largest {largest}, {:.0} KiB of \
         the buffer a run)",
        per(dispatches),
        per(runs),
        per(batches),
        if batches == 0 { 0.0 } else { runs as f64 / batches as f64 },
        if runs == 0 { 0.0 } else { bytes as f64 / runs as f64 / 1024.0 },
    );
    if counts[INDEXED] != 0 {
        s.push_str(&format!(", {:.1} hybrid indexed", per(counts[INDEXED])));
    }
    if counts[PACKED_HEADERS] != 0 || counts[INDEX_REUSE] != 0 {
        s.push_str(&format!(", {:.1} packed headers, {:.1} index binds saved",
            per(counts[PACKED_HEADERS]), per(counts[INDEX_REUSE])));
    }
    if single > 0 {
        s.push_str(&format!(", {:.1} one by one ({:.1} with queries open)", per(single), per(queries)));
    }
    if indirect > 0 {
        s.push_str(&format!(", {:.1} of indirect dispatches", per(indirect)));
    }
    if counts[GUARDED] != 0 {
        s.push_str(&format!(", {:.1} dispatches gated by X", per(counts[GUARDED])));
    }
    if empty > 0 {
        s.push_str(&format!(", {:.1} batches with no draw", per(empty)));
    }
    let why: Vec<String> = WHY
        .iter()
        .enumerate()
        .filter(|&(k, _)| counts[WHY_FIRST + k] > 0)
        .map(|(k, name)| format!("{name} {:.1}", per(counts[WHY_FIRST + k])))
        .collect();
    if !why.is_empty() {
        s.push_str("; batches flushed for: ");
        s.push_str(&why.join(", "));
    }
    s.push_str(&samples_text());
    s
}

/// A batch's start, at its flush ([`MeshBuffer`] in the module comment;
/// `None` when all the batch's runs are in windows: the buffer is left alone):
/// the buffer from the common state into its unordered state for the
/// batch's dispatches, which follow, each into its own part of it (no
/// barrier between: they write apart). With indirect runs in the batch
/// (`headers`: each one's host address and `max_primitives`), their headers
/// are written first, all in one write ([3 * max_primitives, 0, 0, 0]: the
/// groups raise dword 1 to their count, and the draw reads the four as its
/// arguments), what holds them passing through the copy destination state
/// once for the whole batch.
/// With `w`, the headers (host addresses) are in the windows, which go
/// through the same states while the buffer goes straight to its unordered
/// state; the windows are left alone in a batch with no indirect run.
/// Returns (compute state replaced, shared index view of the windows).
/// Only the packed writer emits nonzero StartIndexLocation values.
///
/// # Safety
/// An open list, buffer in COMMON, windows in windows_before. A capacity
/// flush on this same list may have left the windows in their read state.
pub(crate) unsafe fn batch_begin(
    host_list: &crate::host::HostList,
    b: Option<&MeshBuffer>,
    w: Option<&Windows>,
    headers: &[(u64, u32, bool)],
    windows_before: D3D12_RESOURCE_STATES,
) -> (bool, bool) {
    let list: &ID3D12GraphicsCommandList7 = &host_list.list7;
    let common = D3D12_RESOURCE_STATE_COMMON;
    let unordered = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    let dest = D3D12_RESOURCE_STATE_COPY_DEST;
    // SAFETY: as the caller promises.
    unsafe {
        if headers.is_empty() {
            let b = b.expect("direct batch needs a buffer");
            list.ResourceBarrier(&[transition(&b.resource, common, unordered)]);
            return (false, false);
        }
        let unordered_all = || {
            let mut barriers = w.map_or_else(Default::default, |w| w.transitions(windows_before, unordered));
            barriers.extend(b.map(|b| transition(&b.resource, common, unordered)));
            list.ResourceBarrier(&barriers);
        };
        let packed = shared_indices()
            && w.is_some_and(|w| w.parts.len() == 1 && headers.len() <= w.count as usize
                && headers.first().is_some_and(|h| h.0 == w.va_at(0)))
            && crate::mesh_headers::write_windows(host_list, headers, unordered_all);
        if packed || crate::mesh_headers::write(host_list, headers, unordered_all) {
            // Only the indirect headers are touched by this kernel. With
            // windows, direct runs use another resource and never touch them.
            if scoped_headers() {
                if let Some(w) = w {
                    let waits: smallvec::SmallVec<[_; 2]> =
                        w.parts.iter().map(|p| crate::host::uav_barrier_for(p.resource())).collect();
                    list.ResourceBarrier(&waits);
                } else {
                    list.ResourceBarrier(&[crate::host::uav_barrier_for(&b.expect("headers in mesh buffer").resource)]);
                }
            } else {
                let wait = D3D12_RESOURCE_BARRIER { Type: D3D12_RESOURCE_BARRIER_TYPE_UAV, ..Default::default() };
                list.ResourceBarrier(&[wait]);
            }
            return (true, packed);
        }
        let params: Vec<D3D12_WRITEBUFFERIMMEDIATE_PARAMETER> = headers
            .iter()
            .flat_map(|&(va, max_primitives, indexed)| {
                draw_header(max_primitives, indexed).into_iter().take(header_len(indexed))
                    .enumerate()
                    .map(move |(k, value)| D3D12_WRITEBUFFERIMMEDIATE_PARAMETER { Dest: va + 4 * k as u64, Value: value })
            })
            .collect();
        match w {
            Some(w) => {
                let mut barriers = w.transitions(windows_before, dest);
                if let Some(b) = b {
                    barriers.push(transition(&b.resource, common, unordered));
                }
                list.ResourceBarrier(&barriers);
                list.WriteBufferImmediate(params.len() as u32, params.as_ptr(), None);
                list.ResourceBarrier(&w.transitions(dest, unordered));
            }
            None => {
                let b = b.expect("batch without windows needs a buffer");
                list.ResourceBarrier(&[transition(&b.resource, common, dest)]);
                list.WriteBufferImmediate(params.len() as u32, params.as_ptr(), None);
                list.ResourceBarrier(&[transition(&b.resource, dest, unordered)]);
            }
        }
    }
    (false, false)
}

/// After a batch's last dispatch: the buffer readable by the draws (and by
/// indirect execution with `indirect`, for the draws that read a run's
/// header; with `w`, the windows hold the headers, and they take that state
/// instead). The buffer's state, for [`batch_end`].
///
/// # Safety
/// An open list in a batch; the buffer live.
pub(crate) unsafe fn batch_readable(
    list: &ID3D12GraphicsCommandList,
    b: Option<&MeshBuffer>,
    w: Option<&Windows>,
    indirect: bool,
    indexed: bool,
    columns: bool,
) -> D3D12_RESOURCE_STATES {
    // Hybrid-only batches never fetch vertex columns from the buffer.
    // The title vertex shader gets the absolute vertex ID from the IA.
    // Mixed batches retain both read bits until their last draw.
    let shader = if indexed && !columns {
        windows::Win32::Graphics::Direct3D12::D3D12_RESOURCE_STATE_INDEX_BUFFER
    } else {
        read_state(indexed)
    };
    let headers = shader | D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT;
    let unordered = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    // SAFETY: as the caller promises.
    unsafe {
        match (indirect, w) {
            (true, Some(w)) => {
                let mut barriers = w.transitions(unordered, headers);
                if let Some(b) = b {
                    barriers.push(transition(&b.resource, unordered, shader));
                }
                list.ResourceBarrier(&barriers);
                shader
            }
            (true, None) => {
                let b = b.expect("batch without windows needs a buffer");
                list.ResourceBarrier(&[transition(&b.resource, unordered, headers)]);
                headers
            }
            (false, _) => {
                let b = b.expect("batch without windows needs a buffer");
                list.ResourceBarrier(&[transition(&b.resource, unordered, shader)]);
                shader
            }
        }
    }
}

/// After the batch's draws: the buffer back in the common state from
/// `from`, and with `indirect` and `w` the windows from the state
/// [`batch_readable`] gave them. With `samples` (indirect runs' offsets, in
/// the windows with `w`, and their programs' bytes a group) and the
/// [`sampler`], each such run's group count (its header's dword 1) is
/// copied to the sampler's ring first, what holds them passing through the
/// copy source state.
///
/// # Safety
/// An open list; the buffer live and in state `from`. If carrying windows,
/// the next batch must consume those same windows on this list.
pub(crate) unsafe fn batch_end(
    list: &ID3D12GraphicsCommandList,
    b: Option<&MeshBuffer>,
    w: Option<&Windows>,
    indirect: bool,
    from: D3D12_RESOURCE_STATES,
    samples: &[Sample],
    carry_windows: bool,
) {
    let common = D3D12_RESOURCE_STATE_COMMON;
    let headers = from | D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT;
    // SAFETY: as the caller promises.
    unsafe {
        // The windows, with the batch's indirect runs in them: sampled from there, else back.
        if let (true, Some(w)) = (indirect, w) {
            if carry_windows {
                debug_assert!(samples.is_empty());
                if let Some(b) = b {
                    list.ResourceBarrier(&[transition(&b.resource, from, common)]);
                }
                return;
            }
            let sample = (!samples.is_empty()).then(sampler).flatten();
            let target = if sample.is_some() { D3D12_RESOURCE_STATE_COPY_SOURCE } else { common };
            let mut barriers = w.transitions(headers, target);
            if let Some(b) = b {
                barriers.push(transition(&b.resource, from, common));
            }
            list.ResourceBarrier(&barriers);
            let Some(s) = sample else { return };
            s.copy(list, |offset| w.resource_at(offset), samples);
            list.ResourceBarrier(&w.transitions(D3D12_RESOURCE_STATE_COPY_SOURCE, common));
            return;
        }
        let b = b.expect("batch without windows needs a buffer");
        if let Some(s) = (!samples.is_empty()).then(sampler).flatten() {
            list.ResourceBarrier(&[transition(&b.resource, from, D3D12_RESOURCE_STATE_COPY_SOURCE)]);
            s.copy(list, |offset| (&b.resource, offset), samples);
            list.ResourceBarrier(&[transition(&b.resource, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COMMON)]);
            return;
        }
        list.ResourceBarrier(&[transition(&b.resource, from, D3D12_RESOURCE_STATE_COMMON)]);
    }
}

/// An indirect run whose group count is sampled ([`batch_end`]): its offset (in the windows with
/// them, else in the buffer), its program's bytes a group, and the memory of its window (0: a slot
/// of the buffer).
pub(crate) struct Sample {
    pub(crate) offset: u64,
    pub(crate) indexed: bool,
    pub(crate) group_bytes: u32,
    pub(crate) limit: u64,
}

impl Sampler {
    /// Each of `samples` (a run's offset in `from`, in the copy source state, and the rest
    /// [`Sample`] says): its header's dword 1 copied to the next entry of the ring.
    ///
    /// # Safety
    /// An open list; `from` live and in the copy source state.
    unsafe fn copy<'a>(
        &self,
        list: &ID3D12GraphicsCommandList,
        from: impl Fn(u64) -> (&'a ID3D12Resource, u64),
        samples: &[Sample],
    ) {
        let s = self;
        // SAFETY: as the caller promises.
        unsafe {
            let first = s.write.fetch_add(samples.len() as u64, Ordering::Relaxed);
            let now = sample_ms();
            for (k, sample) in samples.iter().enumerate() {
                let at = (first + k as u64) % SAMPLE_RING;
                s.indexed[at as usize].store(sample.indexed, Ordering::Relaxed);
                s.group_bytes[at as usize].store(sample.group_bytes, Ordering::Relaxed);
                s.limit[at as usize].store(sample.limit, Ordering::Relaxed);
                s.recorded[at as usize].store(now, Ordering::Relaxed);
                let (resource, offset) = from(sample.offset);
                list.CopyBufferRegion(&s.resource, at * 4, resource, offset + if sample.indexed { 0 } else { 4 }, 4);
            }
        }
    }
}

/// Entries of the [`sampler`]'s ring.
const SAMPLE_RING: u64 = 16_384;

/// One batch in this many with indirect runs has their group counts
/// sampled ([`batch_end`]).
pub(crate) const SAMPLE_EVERY: u64 = 64;

/// How old an entry of the ring must be to be read at a report, in
/// milliseconds since its copy was recorded: younger ones may not have run.
const SAMPLE_AGE_MS: u64 = 1_000;

/// What a ring entry holds until its copy runs ([`batch_end`] after a
/// report): an entry that still holds it at the next report never ran.
const NOT_RUN: u32 = u32::MAX;

/// Milliseconds since the first ask, for the ring entries' ages.
fn sample_ms() -> u64 {
    static START: std::sync::OnceLock<std::time::Instant> = std::sync::OnceLock::new();
    START.get_or_init(std::time::Instant::now).elapsed().as_millis() as u64
}

/// What indirect runs' groups took ([`sampler`]): a read-back ring the
/// sampled runs' group counts are copied to, kept mapped, with each entry's
/// bytes a group (written when its copy is recorded; 0 once reported).
pub(crate) struct Sampler {
    resource: ID3D12Resource,
    /// The ring's mapped first dword (an address: the mapping lives as long
    /// as the process).
    at: usize,
    group_bytes: Vec<std::sync::atomic::AtomicU32>,
    indexed: Vec<std::sync::atomic::AtomicBool>,
    /// Each entry's window memory ([`Sample`]).
    limit: Vec<AtomicU64>,
    /// When each entry's copy was recorded ([`sample_ms`]).
    recorded: Vec<AtomicU64>,
    write: AtomicU64,
    read: AtomicU64,
}

/// The sampler of indirect runs' group counts, made at the first ask;
/// `None` without a host or with batches off.
pub(crate) fn sampler() -> Option<&'static Sampler> {
    if cfg!(feature = "quiet") {
        return None;
    }
    static SAMPLER: std::sync::OnceLock<Option<Sampler>> = std::sync::OnceLock::new();
    SAMPLER
        .get_or_init(|| {
            if !batching() {
                return None;
            }
            let device = &crate::host::host()?.device;
            let readback = D3D12_HEAP_PROPERTIES { Type: D3D12_HEAP_TYPE_READBACK, ..Default::default() };
            let desc = D3D12_RESOURCE_DESC {
                Dimension: D3D12_RESOURCE_DIMENSION_BUFFER,
                Width: SAMPLE_RING * 4,
                Height: 1,
                DepthOrArraySize: 1,
                MipLevels: 1,
                SampleDesc: DXGI_SAMPLE_DESC { Count: 1, Quality: 0 },
                Layout: D3D12_TEXTURE_LAYOUT_ROW_MAJOR,
                ..Default::default()
            };
            let mut back: Option<ID3D12Resource> = None;
            let mut at = std::ptr::null_mut();
            // SAFETY: plain object creation; a read-back buffer may stay mapped.
            unsafe {
                device
                    .CreateCommittedResource(&readback, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST, None, &mut back)
                    .ok()?;
                back.as_ref()?.Map(0, None, Some(&mut at)).ok()?;
                // SAFETY: the mapping just made holds the whole ring; nothing writes it yet.
                std::slice::from_raw_parts_mut(at.cast::<u32>(), SAMPLE_RING as usize).fill(NOT_RUN);
            }
            crate::hostmem::committed(crate::hostmem::Pool::Diagnostics, &readback, back.as_ref()?);
            Some(Sampler {
                resource: back?,
                at: at as usize,
                indexed: (0..SAMPLE_RING).map(|_| std::sync::atomic::AtomicBool::new(false)).collect(),
                group_bytes: (0..SAMPLE_RING).map(|_| std::sync::atomic::AtomicU32::new(0)).collect(),
                limit: (0..SAMPLE_RING).map(|_| AtomicU64::new(0)).collect(),
                recorded: (0..SAMPLE_RING).map(|_| AtomicU64::new(0)).collect(),
                write: AtomicU64::new(0),
                read: AtomicU64::new(0),
            })
        })
        .as_ref()
}

/// The sampled indirect runs since the last report, as text for the frame
/// line (empty with none): how many had no group, and the bytes the others'
/// groups took from where their views are bound (the header and a slot a
/// group), by size.
fn samples_text() -> String {
    let Some(s) = sampler() else {
        return String::new();
    };
    let write = s.write.load(Ordering::Relaxed);
    let start = s.read.load(Ordering::Relaxed).max(write.saturating_sub(SAMPLE_RING));
    // The entries old enough, in the order they were recorded (a lap of the ring at most).
    let now = sample_ms();
    let mut end = start;
    while end < write && now.saturating_sub(s.recorded[(end % SAMPLE_RING) as usize].load(Ordering::Relaxed)) >= SAMPLE_AGE_MS {
        end += 1;
    }
    if end <= start {
        return String::new();
    }
    s.read.store(end, Ordering::Relaxed);
    // Bytes up to 64 KiB, 256 KiB, 1, 4, 16 MiB, and more.
    const BOUNDS: [u64; 5] = [64 << 10, 256 << 10, 1 << 20, 4 << 20, 16 << 20];
    let mut bins = [0u64; BOUNDS.len() + 1];
    let (mut none, mut seen, mut most_groups, mut most_bytes) = (0u64, 0u64, 0u32, 0u64);
    // Runs past their window's memory (their last groups dropped), with the windows.
    let w = windows();
    let mut past = 0u64;
    for i in start..end {
        let at = (i % SAMPLE_RING) as usize;
        let group_bytes = s.group_bytes[at].swap(0, Ordering::Relaxed);
        let limit = s.limit[at].swap(0, Ordering::Relaxed);
        if group_bytes == 0 {
            continue;
        }
        // SAFETY: the ring's mapping lives as long as the process; a dword read whatever the
        // card writes meanwhile (a sample, not a sum), and written back as not run: the next
        // copy into this entry is recorded a lap of the ring later, after this read.
        let groups = unsafe {
            let dword = (s.at as *mut u32).add(at);
            let groups = std::ptr::read_volatile(dword);
            std::ptr::write_volatile(dword, NOT_RUN);
            groups
        };
        if groups == NOT_RUN {
            // (Its list never ran, or has not yet.)
            continue;
        }
        // DrawIndexed counts R32 indices in dword zero, not groups in dword one.
        let groups = if s.indexed[at].load(Ordering::Relaxed) {
            groups / (group_bytes / 4).max(1)
        } else { groups };
        seen += 1;
        let bytes = u64::from(larp_shader::emit::MESH_OUT_HEADER) + u64::from(groups) * u64::from(group_bytes);
        if groups == 0 {
            none += 1;
            continue;
        }
        bins[BOUNDS.iter().position(|&b| bytes <= b).unwrap_or(BOUNDS.len())] += 1;
        most_groups = most_groups.max(groups);
        most_bytes = most_bytes.max(bytes);
        if limit > 0 && bytes > limit {
            past += 1;
        }
    }
    if seen == 0 {
        return String::new();
    }
    let pct = |n: u64| 100.0 * n as f64 / seen as f64;
    format!(
        "; indirect runs sampled {seen}: no group {:.1}%, bytes to 64 KiB {:.1}%, to 256 KiB {:.1}%, to 1 MiB {:.1}%, to 4 MiB \
         {:.1}%, to 16 MiB {:.1}%, more {:.1}%; the most {most_groups} groups, {} KiB{}",
        pct(none),
        pct(bins[0]),
        pct(bins[1]),
        pct(bins[2]),
        pct(bins[3]),
        pct(bins[4]),
        pct(bins[5]),
        most_bytes >> 10,
        w.map_or(String::new(), |w| format!("; past their window's memory {past} (windows {} MiB)", w.backed >> 20)),
    )
}

/// One run of a mesh pipeline as compute and a triangle list, by itself:
/// what batches replace (module comment), still taken while the title's
/// occlusion queries are open on the list, or with batches off.
pub(crate) struct MeshRun<'a> {
    pub(crate) indexed: bool,
    pub(crate) list: &'a ID3D12GraphicsCommandList,
    /// The mesh buffer, in the common state, and slot 0's host address.
    pub(crate) buffer: &'a ID3D12Resource,
    pub(crate) va: u64,
    pub(crate) max_primitives: u32,
    /// Instances from this one on would read the sink slot
    /// (`MeshOut::groups_cap`).
    pub(crate) groups_cap: u32,
    /// The topology the list has again after the draw (the title's, for its
    /// next draw); `None` leaves the triangle list.
    pub(crate) restore: Option<D3D_PRIMITIVE_TOPOLOGY>,
}

/// DrawIndexedInstanced has five dwords, including the signed base vertex.
/// The index pass raises IndexCount, the full pass raises InstanceCount.
pub(crate) fn draw_header(max_primitives: u32, indexed: bool) -> [u32; 5] {
    if indexed { [0, 1, 0, 0, 0] } else { [max_primitives * 3, 0, 0, 0, 0] }
}

/// How many of [`draw_header`]'s dwords the draw reads: what follows them in a plain run is its groups'.
pub(crate) fn header_len(indexed: bool) -> usize {
    if indexed { 5 } else { 4 }
}

// The old "fast" experiment also gave ExecuteIndirect a GPU count pointer
// for every dispatch. Keep the two independent optimizations separate from
// that slow path. No new GPU queries, buffer reads or decisions per run.
pub(crate) fn lean_vertex() -> bool {
    static ON: std::sync::OnceLock<bool> = std::sync::OnceLock::new();
    fast() || *ON.get_or_init(|| cfg!(feature = "game-paths") && larp_shader::emit::host_nvidia()
        && !turned_off("LARP_MESH_LEAN_VERTEX"))
}

fn scoped_headers() -> bool {
    static ON: std::sync::OnceLock<bool> = std::sync::OnceLock::new();
    fast() || *ON.get_or_init(|| cfg!(feature = "game-paths") && larp_shader::emit::host_nvidia()
        && !turned_off("LARP_MESH_SCOPED_HEADERS"))
}

/// A/B switch for the old predicated DRAW only. Never change the game's DISPATCH count.
pub(crate) fn draw_reference() -> bool {
    static REFERENCE: std::sync::OnceLock<bool> = std::sync::OnceLock::new();
    *REFERENCE.get_or_init(|| std::env::var("LARP_MESH_DRAW_REFERENCE").as_deref() == Ok("1"))
}

/// The reference path predicates its single DRAW on a field already in its arguments.
pub(crate) fn count_at(indexed: bool, at: u64) -> u64 {
    if indexed { at } else { at + 4 }
}

fn read_state(indexed: bool) -> D3D12_RESOURCE_STATES {
    use windows::Win32::Graphics::Direct3D12::D3D12_RESOURCE_STATE_INDEX_BUFFER;
    let mut read = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    if indexed { read |= D3D12_RESOURCE_STATE_INDEX_BUFFER; }
    read
}

/// Bind just the dense data after the argument header, within this run.
pub(crate) unsafe fn bind_indices(list: &ID3D12GraphicsCommandList, va: u64, bytes: u64) {
    // SAFETY: the run fits in one slot.
    unsafe { bind_index_span(list, va, bytes.min(SLOT_BYTES)) };
}

/// One R32 view covering the runs of a single resource. Each draw uses
/// its own byte offset / 4 as StartIndexLocation. No change to BaseVertex.
/// The caller checks the span, lifetime and INDEX_BUFFER state.
pub(crate) unsafe fn bind_index_span(list: &ID3D12GraphicsCommandList, va: u64, bytes: u64) {
    use windows::Win32::Graphics::Direct3D12::D3D12_INDEX_BUFFER_VIEW;
    use windows::Win32::Graphics::Dxgi::Common::DXGI_FORMAT_R32_UINT;
    let header = u64::from(larp_shader::emit::MESH_OUT_HEADER);
    let view = D3D12_INDEX_BUFFER_VIEW {
        BufferLocation: va + header,
        SizeInBytes: u32::try_from(bytes.saturating_sub(header)).expect("mesh index span"),
        Format: DXGI_FORMAT_R32_UINT,
    };
    // SAFETY: the caller keeps the buffer live in INDEX_BUFFER state.
    unsafe { list.IASetIndexBuffer(Some(&view)) };
}

#[test]
fn draw_headers_start_empty_and_keep_the_fixed_argument() {
    assert_eq!(draw_header(32, false)[..header_len(false)], [96, 0, 0, 0]);
    assert_eq!(draw_header(32, true)[..header_len(true)], [0, 1, 0, 0, 0]);
    assert_ne!(read_state(false), read_state(true));
}

#[test]
fn empty_indirect_draws_emit_no_vertices_with_or_without_the_predicate() {
    for indexed in [false, true] {
        let field = ((count_at(indexed, 512) - 512) / 4) as usize;
        for groups in [0, 1, 2, 255, 65535] {
            let mut args = draw_header(32, indexed);
            args[field] = if indexed { 96 * groups } else { groups };
            let vertices = u64::from(args[0]) * u64::from(args[1]);
            assert_eq!(vertices, 96 * u64::from(groups));
            assert_eq!(vertices, vertices * u64::from(args[field].min(1)));
        }
    }
}

#[test]
fn a_draw_counts_its_commands_by_its_group_count() {
    // The instance count of plain arguments, the first dword an indexed run's groups add to.
    assert_eq!(count_at(false, 512), 516);
    assert_eq!(count_at(true, 512), 512);
}

impl MeshRun<'_> {
    /// `x` groups, the compute pipeline and its root arguments bound (the
    /// buffer's among them): dispatches them, then `graphics` binds the
    /// graphics pipeline and its root arguments (false: nothing is drawn) and
    /// the groups are drawn, one instance a group up to the cap. Whether it
    /// drew.
    ///
    /// # Safety
    /// An open list with the compute pipeline bound; live resources.
    pub(crate) unsafe fn direct(&self, x: u32, graphics: impl FnOnce() -> bool) -> bool {
        let n = x.min(65_535);
        if n == 0 {
            return true;
        }
        let (l, buffer) = (self.list, self.buffer);
        // SAFETY: as the caller promises.
        unsafe {
            l.ResourceBarrier(&[transition(buffer, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS)]);
            l.Dispatch(n, 1, 1);
            l.ResourceBarrier(&[transition(
                buffer,
                D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                read_state(self.indexed),
            )]);
        }
        let drawn = graphics();
        // SAFETY: as above, the graphics pipeline bound when `drawn`.
        unsafe {
            if drawn {
                let groups = n.min(self.groups_cap);
                if self.indexed {
                    bind_indices(l, self.va, SLOT_BYTES);
                    self.draw_from_buffer(|l| l.DrawIndexedInstanced(self.max_primitives * 3 * groups, 1, 0, 0, 0));
                } else {
                    self.draw_from_buffer(|l| l.DrawInstanced(self.max_primitives * 3, groups, 0, 0));
                }
            }
            l.ResourceBarrier(&[transition(
                buffer,
                read_state(self.indexed),
                D3D12_RESOURCE_STATE_COMMON,
            )]);
        }
        drawn
    }

    /// One indirect record, the compute pipeline and its root arguments
    /// bound: the record at `arguments` (a dispatch's `(x, y, z)` with the
    /// title's stride, in `dispatch`) runs as recorded, or not at all when
    /// the count at `count` is 0. Each group raises the instance count (the
    /// index count of an indexed run) in the buffer's header, which is written
    /// first ([`draw_header`]), and the draw (`draw`) reads the header.
    /// `graphics` as for [`Self::direct`]. Whether it drew; `None` on a
    /// list without `WriteBufferImmediate`.
    ///
    /// # Safety
    /// As [`Self::direct`]; the argument and count buffers readable by
    /// indirect execution.
    pub(crate) unsafe fn indirect(
        &self,
        dispatch: &ID3D12CommandSignature,
        draw: &ID3D12CommandSignature,
        (arguments, at): (&ID3D12Resource, u64),
        count: Option<(&ID3D12Resource, u64)>,
        graphics: impl FnOnce() -> bool,
    ) -> Option<bool> {
        let (l, buffer, va) = (self.list, self.buffer, self.va);
        let l2 = l.cast::<ID3D12GraphicsCommandList2>().ok()?;
        let read = read_state(self.indexed) | D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT;
        // SAFETY: as the caller promises.
        unsafe {
            l.ResourceBarrier(&[transition(buffer, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST)]);
            let header = draw_header(self.max_primitives, self.indexed);
            let params: Vec<D3D12_WRITEBUFFERIMMEDIATE_PARAMETER> = header
                .iter()
                .enumerate()
                .map(|(k, &value)| D3D12_WRITEBUFFERIMMEDIATE_PARAMETER { Dest: va + 4 * k as u64, Value: value })
                .collect();
            l2.WriteBufferImmediate(params.len() as u32, params.as_ptr(), None);
            l.ResourceBarrier(&[transition(buffer, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS)]);
            l.ExecuteIndirect(dispatch, 1, arguments, at, count.map(|c| c.0), count.map_or(0, |c| c.1));
            l.ResourceBarrier(&[transition(buffer, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, read)]);
        }
        let drawn = graphics();
        // SAFETY: as above, the graphics pipeline bound when `drawn`.
        unsafe {
            if drawn {
                if self.indexed { bind_indices(l, va, SLOT_BYTES); }
                self.draw_from_buffer(|l| l.ExecuteIndirect(draw, 1, buffer, 0, None, 0));
            }
            l.ResourceBarrier(&[transition(buffer, read, D3D12_RESOURCE_STATE_COMMON)]);
        }
        Some(drawn)
    }

    /// The draw itself: a triangle list, then the topology to restore.
    unsafe fn draw_from_buffer(&self, draw: impl FnOnce(&ID3D12GraphicsCommandList)) {
        let l = self.list;
        // SAFETY: an open list with the graphics pipeline bound.
        unsafe {
            l.IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            draw(l);
            if let Some(t) = self.restore {
                l.IASetPrimitiveTopology(t);
            }
        }
    }
}

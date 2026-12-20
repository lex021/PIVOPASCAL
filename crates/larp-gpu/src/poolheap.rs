//! The title's alias pool on the host: its resources' host copies share
//! memory where the title has them share physical pages.
//!
//! The title's render targets, the other textures its passes write and its
//! pass-lifetime buffers lie in one reservation, the alias pool, whose
//! address pages show few physical pages: resources whose passes do not
//! overlap are given the same pages.
//! A drive as a Series S had 1,739 MiB of addresses over 360 MiB of pages.
//! A host copy of memory of its own for each resource holds what the
//! addresses come to, not what the pages do: 1,072 MiB for the 530
//! resources used in one run, 1,645 for all 644.
//!
//! Here the pool's resources are placed in one heap, and two of them
//! overlap in it only if the title has them share a physical page. That
//! restriction is what makes the title's own records enough: the title
//! takes a resource into use by a barrier from the undefined layout, with
//! the discard flag or a clear behind it for a texture, and at that barrier
//! puts every resource that shares a page with it back to undefined
//! (`crate::barriers` passes them unchanged), which is what D3D12 asks of
//! resources that share memory. Two resources the title does not have
//! share get no such barriers between them, however far apart their passes
//! are, so they never overlap here. The title's pages cannot be followed
//! page by page: it gives a resource pages that are not next to each
//! other, and a placed resource is one range of its heap. So the layer
//! packs them itself under the restriction, which came to 387 MiB for
//! those 530 resources and 476 for the 644.
//!
//! **The members** are the title's objects at addresses in the pool
//! ([`member`], at `crate::resource` `create_at_address`; [`gone`] at their
//! end). The title places the pool and creates every object of it before
//! any is used, at start-up and again at a frame reset, where it frees the
//! reservation and takes a new one.
//!
//! **The layout** of a reservation is made at the first host copy asked
//! for in it ([`texture`], [`buffer`]): each member's size and alignment
//! from the device, the physical pages under it from `larp_hle`
//! (`crate::regions::pool_pages`), the members packed largest first at the
//! lowest offset where everything they would overlap shares a page with
//! them, and a heap of what that comes to. A host whose heaps hold one kind
//! of resource gets a heap for targets, one for other textures and one for
//! buffers. A member made after the layout, or whose description is not
//! the one laid out, gets memory of its own as before (counted).
//!
//! A placed resource holds its heap (private data), so a layout whose
//! reservation the title freed is dropped here and its heap goes with the
//! last resource in it.
//!
//! Sharing is for a card that has no room for a host copy each
//! (`crate::cardmem::share_pool`); with room, nothing here is used.
//!
//! Lock order: [`STATE`] is taken under a texture's own lock
//! (`crate::resource` `hosted`); a buffer's copy asks for its place with no
//! lock of `crate::shadow`'s held. Under it only the reservations' lock
//! (`crate::regions`) is taken, and `larp_hle`'s table of pages is
//! asked without waiting for it. A place is fixed per member and nothing
//! is reserved by asking: a copy made and let go unused (another thread's
//! was stored first) leaves nothing behind.

use std::collections::{BTreeMap, HashMap, HashSet};
use std::sync::Mutex;
use std::sync::atomic::{AtomicU64, Ordering::{Acquire, Relaxed, Release}};

use windows::Win32::Graphics::Direct3D12::{
    D3D12_FEATURE_D3D12_OPTIONS, D3D12_FEATURE_DATA_D3D12_OPTIONS, D3D12_HEAP_DESC, D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS,
    D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES, D3D12_HEAP_FLAG_ALLOW_ONLY_RT_DS_TEXTURES, D3D12_HEAP_FLAG_NONE,
    D3D12_HEAP_FLAGS, D3D12_HEAP_PROPERTIES, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESIDENCY_PRIORITY_HIGH, D3D12_RESOURCE_DESC,
    D3D12_RESOURCE_DIMENSION_BUFFER, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
    D3D12_RESOURCE_HEAP_TIER_2, ID3D12Device1, ID3D12Heap, ID3D12Pageable, ID3D12Resource,
};
use windows::core::Interface;

const PAGE: usize = 64 << 10;

/// A title object at an address of the pool.
struct Member {
    /// The object (several may be made at one address; the last is the
    /// member).
    object: usize,
    placement: u64,
    /// The end of its title memory.
    end: usize,
    /// Its host copy's description (a buffer's: its bytes on 64 KiB), and
    /// the formats a texture's host copy is made castable to
    /// (`crate::formatviews::casts_for`).
    desc: D3D12_RESOURCE_DESC,
    casts: Box<[u32]>,
}

/// Where a member's host copy lies.
struct Place {
    heap: usize,
    offset: u64,
    desc: D3D12_RESOURCE_DESC,
}

/// A reservation's layout.
struct Layout {
    range: (usize, usize),
    /// Which placement of the pool it is of
    /// (`crate::regions::pool_placements`).
    placement: u64,
    heaps: Vec<ID3D12Heap>,
    places: HashMap<usize, Place>,
    released: Vec<u64>,
}

#[derive(Default)]
struct State {
    /// By address.
    members: BTreeMap<usize, Member>,
    layouts: Vec<Layout>,
    /// Reservations (with their placement) no heap could be made for: not
    /// tried again.
    refused: Vec<(usize, usize, u64)>,
    reset: ResetViews,
}
// SAFETY: D3D12 objects are free-threaded.
unsafe impl Send for State {}

static STATE: Mutex<Option<State>> = Mutex::new(None);

fn state() -> std::sync::MutexGuard<'static, Option<State>> {
    STATE.lock().unwrap_or_else(|e| e.into_inner())
}

/// Keys from superseded placements only. As in slotfree, allow three submit
/// frames for lists recorded before a reset to reach the queues. The host
/// must still drain those queues before changing any shader-visible slot.
#[derive(Default)]
struct ResetViews {
    after: u64,
    keys: HashSet<u64>,
}

impl ResetViews {
    fn add(&mut self, layout: &mut Layout, placement: u64, frame: u64) {
        if layout.placement < placement && !layout.released.is_empty() {
            self.enqueue(layout.released.drain(..), frame);
        }
    }

    fn enqueue(&mut self, keys: impl IntoIterator<Item = u64>, frame: u64) {
        self.keys.extend(keys);
        // Rapid successive resets share a pass after the last one's grace period.
        self.after = self.after.max(frame.saturating_add(3));
    }

    fn take(&mut self, frame: u64, (started, finished): (u64, u64)) -> Option<HashSet<u64>> {
        if self.keys.is_empty() || frame < self.after || started != finished {
            return None;
        }
        Some(std::mem::take(self).keys)
    }
}

/// Fast negative check at each submission. Only written under STATE.
static RESET_AFTER: AtomicU64 = AtomicU64::new(0);

pub(crate) fn reset_due() -> bool {
    let after = RESET_AFTER.load(Acquire);
    after != 0 && crate::frame::current() >= after
}

/// Under the submission lock after settling. Another reset may have
/// extended the wait since reset_due, so recheck while taking the keys.
pub(crate) fn reset_views() -> Option<HashSet<u64>> {
    let mut g = state();
    let keys = g.as_mut()?.reset.take(crate::frame::current(), crate::host::submissions())?;
    RESET_AFTER.store(0, Release);
    Some(keys)
}

// Since the start.
const LAID_OUT: usize = 0;
const PLACED_TEXTURES: usize = 1;
const PLACED_BUFFERS: usize = 2;
/// A host copy asked for at a pool address that the layout does not have
/// (made after it), and one whose description is not the one laid out.
const LATE: usize = 3;
const UNLIKE: usize = 4;
/// The pages could not be asked without waiting; a heap was refused; a
/// placement was refused (the caller then makes the copy on its own).
const BUSY: usize = 5;
const NO_HEAP: usize = 6;
const REFUSED: usize = 7;
const COUNTS: usize = 8;
static COUNT: [AtomicU64; COUNTS] = [const { AtomicU64::new(0) }; COUNTS];
/// Of the layout made last: members, the bytes of a host copy each, the
/// heaps' bytes.
static LAST: [AtomicU64; 3] = [const { AtomicU64::new(0) }; 3];

/// The title made `object`, of host description `desc`, at `[address,
/// end)` (a buffer's: its bytes on 64 KiB): a member, if the address is in
/// the pool.
/// `casts`: the formats a texture's host copy is made castable to.
pub(crate) fn member(object: usize, address: usize, end: usize, desc: D3D12_RESOURCE_DESC, casts: Box<[u32]>) {
    if crate::regions::pool_range_of(address).is_none() {
        return;
    }
    let placement = crate::regions::pool_placements();
    state().get_or_insert_with(State::default).members.insert(address, Member { object, placement, end, desc, casts });
}

/// Discard obsolete layouts only after reading placement and ranges together.
/// The returned heaps must be dropped outside STATE. Placed objects still
/// hold the heap through their private COM references.
impl State {
    fn prune(&mut self, placement: u64, live: &[(usize, usize)], frame: u64) -> Vec<Layout> {
        let mut retired = Vec::new();
        for mut layout in std::mem::take(&mut self.layouts) {
            if layout.placement == placement && live.contains(&layout.range) {
                self.layouts.push(layout);
            } else {
                self.reset.add(&mut layout, placement, frame);
                retired.push(layout);
            }
        }
        self.refused.retain(|r| r.2 == placement && live.contains(&(r.0, r.1)));
        retired
    }
}

pub(crate) fn prune_layouts() {
    let mut g = state();
    let Some(s) = g.as_mut() else { return };
    let (placement, live) = crate::regions::pool_snapshot();
    let retired = s.prune(placement, &live, crate::frame::current());
    RESET_AFTER.store(s.reset.after, Release);
    let expired = s.reset.keys.len();
    drop(g);
    if !retired.is_empty() {
        tracing::info!(placement, layouts = retired.len(), expired, "alias pool: retired superseded layouts");
    }
}

/// Resource::drop calls this immediately before invalidating the object's
/// views. Avoid nesting the view table lock under STATE. Only numeric keys
/// survive here. No reference added by this path can pin a resource.
pub(crate) fn gone(object: usize, address: usize) {
    let placement = {
        let mut g = state();
        let Some(s) = g.as_mut() else { return };
        let Some(m) = s.members.get(&address).filter(|m| m.object == object) else { return };
        let placement = m.placement;
        s.members.remove(&address);
        placement
    };
    static ON: std::sync::OnceLock<bool> = std::sync::OnceLock::new();
    if !*ON.get_or_init(|| crate::enabled_by_default("LARP_ALIAS_LET_GO")) {
        return;
    }
    let keys = crate::descriptor::pool_view_keys(object);
    if keys.is_empty() {
        return;
    }
    let mut g = state();
    let Some(s) = g.as_mut() else { return };
    if let Some(layout) = s.layouts.iter_mut().find(|l| l.placement == placement && l.places.contains_key(&address)) {
        layout.released.extend(keys);
    } else if placement < crate::regions::pool_placements() {
        // Destruction may finish after the new reservation was published.
        s.reset.enqueue(keys, crate::frame::current());
        RESET_AFTER.store(s.reset.after, Release);
    }
}

/// Where the host copy of the texture at `address`, of host description
/// `desc`, is placed: the heap and the offset. `None`: it is made with
/// memory of its own.
pub(crate) fn texture(address: usize, desc: &D3D12_RESOURCE_DESC) -> Option<(ID3D12Heap, u64)> {
    let found = place(address, desc);
    if found.is_some() {
        COUNT[PLACED_TEXTURES].fetch_add(1, Relaxed);
    }
    found
}

/// As [`texture`], for the host copy of the buffer at `address` of `size`
/// bytes (on 64 KiB).
pub(crate) fn buffer(address: usize, size: u64) -> Option<(ID3D12Heap, u64)> {
    let found = place(address, &buffer_desc(size));
    if found.is_some() {
        COUNT[PLACED_BUFFERS].fetch_add(1, Relaxed);
    }
    found
}

/// A placement the host refused: the caller made the copy on its own.
pub(crate) fn refused() {
    COUNT[REFUSED].fetch_add(1, Relaxed);
}

/// `resource`, placed in `heap`, holds it until the host destroys it.
/// `false` where it cannot be made to (said once): the caller lets the
/// resource go and makes the copy on its own.
pub(crate) fn hold(resource: &ID3D12Resource, heap: &ID3D12Heap) -> bool {
    // {8E0B2F64-6C1D-4E57-9A33-51D0C7A4E2B9}
    const KEY: windows::core::GUID = windows::core::GUID::from_u128(0x8e0b2f64_6c1d_4e57_9a33_51d0c7a4e2b9);
    // SAFETY: a plain call on a live object; the host takes a reference of
    // its own to the heap and releases it when it destroys the resource.
    match unsafe { resource.SetPrivateDataInterface(&KEY, heap) } {
        Ok(()) => true,
        Err(e) => {
            static SAID: std::sync::Once = std::sync::Once::new();
            SAID.call_once(|| tracing::warn!(error = %e, "alias pool: a resource placed in its heap could not be made to hold the heap: made on its own (said once)"));
            false
        }
    }
}

/// The description of a host buffer of `size` bytes, as
/// `Host::uav_buffer_from` makes it.
pub(crate) fn buffer_desc(size: u64) -> D3D12_RESOURCE_DESC {
    use windows::Win32::Graphics::Direct3D12::{D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, D3D12_TEXTURE_LAYOUT_ROW_MAJOR};
    use windows::Win32::Graphics::Dxgi::Common::DXGI_SAMPLE_DESC;
    D3D12_RESOURCE_DESC {
        Dimension: D3D12_RESOURCE_DIMENSION_BUFFER,
        Width: size.max(1),
        Height: 1,
        DepthOrArraySize: 1,
        MipLevels: 1,
        SampleDesc: DXGI_SAMPLE_DESC { Count: 1, Quality: 0 },
        Layout: D3D12_TEXTURE_LAYOUT_ROW_MAJOR,
        Flags: D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
        ..Default::default()
    }
}

fn same(a: &D3D12_RESOURCE_DESC, b: &D3D12_RESOURCE_DESC) -> bool {
    (a.Dimension, a.Width, a.Height, a.DepthOrArraySize, a.MipLevels, a.Format, a.SampleDesc.Count, a.SampleDesc.Quality, a.Flags)
        == (b.Dimension, b.Width, b.Height, b.DepthOrArraySize, b.MipLevels, b.Format, b.SampleDesc.Count, b.SampleDesc.Quality, b.Flags)
}

fn place(address: usize, desc: &D3D12_RESOURCE_DESC) -> Option<(ID3D12Heap, u64)> {
    crate::regions::pool_range_of(address)?;
    if !crate::cardmem::share_pool() {
        return None;
    }
    let _retired;
    let mut g = state();
    let s = g.as_mut()?;
    let mut placement = crate::regions::pool_placements();
    let mut range = crate::regions::pool_range_of(address)?;
    if !s.layouts.iter().any(|l| l.range == range && l.placement == placement) {
        let (current, live) = crate::regions::pool_snapshot();
        placement = current;
        range = live.iter().copied().find(|&(base, end)| base <= address && address < end)?;
        _retired = s.prune(placement, &live, crate::frame::current());
        RESET_AFTER.store(s.reset.after, Release);
        if !s.layouts.iter().any(|l| l.range == range && l.placement == placement) {
            if s.refused.contains(&(range.0, range.1, placement)) {
                return None;
            }
            match lay_out(&s.members, range, placement) {
                Ok(layout) => s.layouts.push(layout),
                Err(Why::Busy) => {
                    COUNT[BUSY].fetch_add(1, Relaxed);
                    return None;
                }
                Err(Why::NoHeap) => {
                    COUNT[NO_HEAP].fetch_add(1, Relaxed);
                    s.refused.push((range.0, range.1, placement));
                    return None;
                }
            }
        }
    }
    // Placed again meanwhile: this layout is of a placement gone.
    if crate::regions::pool_placements() != placement || crate::regions::pool_range_of(address) != Some(range) {
        return None;
    }
    let layout = s.layouts.iter().find(|l| l.range == range && l.placement == placement)?;
    let Some(place) = layout.places.get(&address) else {
        COUNT[LATE].fetch_add(1, Relaxed);
        return None;
    };
    if !same(&place.desc, desc) {
        COUNT[UNLIKE].fetch_add(1, Relaxed);
        return None;
    }
    Some((layout.heaps[place.heap].clone(), place.offset))
}

enum Why {
    Busy,
    NoHeap,
}

/// Which heap a resource of `desc` goes in on a host whose heaps hold one
/// kind: targets, other textures, buffers.
fn kind(desc: &D3D12_RESOURCE_DESC) -> usize {
    if desc.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER {
        2
    } else if (desc.Flags & (D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)).0 != 0 {
        0
    } else {
        1
    }
}

/// The layout of reservation `range`, the pool's `placement`th, for
/// `members` (module comment).
fn lay_out(members: &BTreeMap<usize, Member>, range: (usize, usize), placement: u64) -> Result<Layout, Why> {
    let host = crate::host::host().ok_or(Why::NoHeap)?;
    let pages = crate::regions::pool_pages(range.0, range.1).ok_or(Why::Busy)?;
    // (The pages come in address order.)
    let under = |from: usize, to: usize| {
        let first = pages.partition_point(|p| p.0 < from & !(PAGE - 1));
        pages[first..].iter().take_while(move |p| p.0 < to).map(|p| p.1)
    };
    struct One {
        address: usize,
        desc: D3D12_RESOURCE_DESC,
        size: u64,
        alignment: u64,
        heap: usize,
        /// Console byte span and per-page sub-ranges (`larpcity/larp#1816`).
        bytes: u64,
        spans: Vec<([usize; 2], usize, usize)>,
    }
    let mut options = D3D12_FEATURE_DATA_D3D12_OPTIONS::default();
    // SAFETY: a plain query into a structure of the size given.
    let one_heap = unsafe {
        host.device.CheckFeatureSupport(
            D3D12_FEATURE_D3D12_OPTIONS,
            (&raw mut options).cast(),
            size_of::<D3D12_FEATURE_DATA_D3D12_OPTIONS>() as u32,
        )
    }
    .is_ok()
        && options.ResourceHeapTier.0 >= D3D12_RESOURCE_HEAP_TIER_2.0;
    let mut ones: Vec<One> = Vec::new();
    let mut by_page: HashMap<[usize; 2], Vec<usize>> = HashMap::new();
    for (&address, m) in members.range(range.0..range.1) {
        if m.placement != placement {
            continue;
        }
        // One the title gave no pages has no memory of the pool's.
        let mut any = false;
        for page in under(address, m.end) {
            by_page.entry(page).or_default().push(ones.len());
            any = true;
        }
        if !any {
            continue;
        }
        let (size, alignment) = if m.desc.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER {
            (m.desc.Width.next_multiple_of(PAGE as u64), PAGE as u64)
        } else {
            // SAFETY: a plain query on a live device.
            let info = unsafe { host.device.GetResourceAllocationInfo(0, &[m.desc]) };
            if info.SizeInBytes == u64::MAX || info.Alignment == 0 {
                by_page.values_mut().for_each(|v| v.retain(|&i| i != ones.len()));
                continue;
            }
            // What it takes made castable, where the host says: no less
            // than that.
            let castable = castable_info(host, &m.desc, &m.casts);
            (
                info.SizeInBytes.max(castable.map_or(0, |c| c.0)),
                info.Alignment.max(castable.map_or(0, |c| c.1)).max(PAGE as u64),
            )
        };
        let first = pages.partition_point(|p| p.0 < address & !(PAGE - 1));
        let spans = pages[first..]
            .iter()
            .take_while(|p| p.0 < m.end)
            .map(|p| (p.1, address.max(p.0) - p.0, m.end.min(p.0 + PAGE) - p.0))
            .collect();
        ones.push(One {
            address,
            desc: m.desc,
            size,
            alignment,
            heap: if one_heap { 0 } else { kind(&m.desc) },
            bytes: (m.end - address) as u64,
            spans,
        });
    }
    let mut shares: Vec<Vec<bool>> = vec![vec![false; ones.len()]; ones.len()];
    for there in by_page.values() {
        for &i in there {
            for &j in there {
                shares[i][j] = i != j;
            }
        }
    }
    // Issue #215 / larpcity #1816 (hasmangreg, ivorycrayon): two alias-pool members
    // that share a console physical page usually overlap on only part of their bytes,
    // and the title reads retained bytes from the non-overlapping part even across an
    // UNDEFINED barrier. Allowing arbitrary host overlap overwrote those bytes and
    // produced bright red/blue/purple outlines along water edges and silhouettes over
    // water. Limit host overlap to each pair's common console bytes scaled to host size.
    let limit_overlap = alias_overlap_limit();
    let common: Vec<Vec<u64>> = if limit_overlap {
        let mut on_page: HashMap<[usize; 2], Vec<(usize, usize, usize)>> = HashMap::new();
        for (i, one) in ones.iter().enumerate() {
            for &(page, lo, hi) in &one.spans {
                on_page.entry(page).or_default().push((i, lo, hi));
            }
        }
        let mut c = vec![vec![0u64; ones.len()]; ones.len()];
        for there in on_page.values() {
            for &(i, a0, a1) in there {
                for &(j, b0, b1) in there {
                    if i != j && a1.min(b1) > a0.max(b0) {
                        c[i][j] += (a1.min(b1) - a0.max(b0)) as u64;
                    }
                }
            }
        }
        c
    } else {
        Vec::new()
    };
    let allow = |i: usize, j: usize| -> u64 {
        if !limit_overlap {
            return u64::MAX;
        }
        allowed_overlap(common[i][j], ones[i].bytes, ones[i].size, ones[j].bytes, ones[j].size)
    };
    // Largest first, each at the lowest offset (0, or the end of one
    // placed) where everything placed that it would overlap shares a page
    // with it, by no more than the common-byte limit above.
    let mut order: Vec<usize> = (0..ones.len()).collect();
    order.sort_by_key(|&i| (std::cmp::Reverse(ones[i].size), ones[i].address));
    let heaps_n = if one_heap { 1 } else { 3 };
    let mut placed: Vec<Vec<(u64, u64, usize)>> = vec![Vec::new(); heaps_n];
    let mut ends: Vec<Vec<u64>> = vec![vec![0]; heaps_n];
    let mut offsets = vec![0u64; ones.len()];
    for &i in &order {
        let one = &ones[i];
        let there = &mut placed[one.heap];
        let at = ends[one.heap]
            .iter()
            .map(|&end| end.next_multiple_of(one.alignment))
            .find(|&at| {
                there.iter().all(|&(from, to, j)| {
                    to <= at
                        || from >= at + one.size
                        || (shares[i][j] && to.min(at + one.size) - from.max(at) <= allow(i, j))
                })
            })
            .unwrap_or(0);
        offsets[i] = at;
        there.push((at, at + one.size, i));
        let end = at + one.size;
        let ends = &mut ends[one.heap];
        if let Err(spot) = ends.binary_search(&end) {
            ends.insert(spot, end);
        }
    }
    // The old first-fit search can place a member only at zero or at an
    // earlier member's end. It misses legal positions inside a shared tail.
    // Run once at layout creation. Preserve the old layout on ties, on a
    // disabled overlap guard, or if any validation/size check fails.
    static TIGHT: std::sync::OnceLock<bool> = std::sync::OnceLock::new();
    if limit_overlap && *TIGHT.get_or_init(|| crate::enabled_by_default("LARP_ALIAS_PACK_TAILS")) {
        for there in &mut placed {
            if let Some(better) = pack_tails(there, |i| ones[i].alignment, |i, j| {
                if shares[i][j] { allow(i, j) } else { 0 }
            }) {
                for &(at, _, index) in &better {
                    offsets[index] = at;
                }
                *there = better;
            }
        }
    }
    let flags: [D3D12_HEAP_FLAGS; 3] = if one_heap {
        [D3D12_HEAP_FLAG_NONE; 3]
    } else {
        [D3D12_HEAP_FLAG_ALLOW_ONLY_RT_DS_TEXTURES, D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES, D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS]
    };
    let mut heaps: Vec<ID3D12Heap> = Vec::new();
    let mut held = 0u64;
    for (n, there) in placed.iter().enumerate() {
        let top = there.iter().map(|p| p.1).max().unwrap_or(0).max(PAGE as u64).next_multiple_of(PAGE as u64);
        let alignment = there.iter().map(|p| ones[p.2].alignment).max().unwrap_or(PAGE as u64);
        let desc = D3D12_HEAP_DESC {
            SizeInBytes: top.next_multiple_of(alignment),
            Properties: D3D12_HEAP_PROPERTIES { Type: D3D12_HEAP_TYPE_DEFAULT, ..Default::default() },
            Alignment: alignment,
            Flags: flags[n],
        };
        let mut heap: Option<ID3D12Heap> = None;
        // SAFETY: plain creation.
        let made = unsafe { host.device.CreateHeap(&desc, &mut heap) };
        let Some(heap) = made.as_ref().ok().and(heap) else {
            tracing::warn!(
                error = ?made.err(),
                bytes = desc.SizeInBytes,
                "alias pool: no heap for its host copies: each gets memory of its own"
            );
            return Err(Why::NoHeap);
        };
        crate::hostmem::heap(crate::hostmem::Pool::AliasPool, &heap);
        crate::host::name(&heap, || format!("the alias pool {:#x}+{:#x}, heap {n}", range.0, range.1 - range.0));
        // larpcity #3789 / #4650: the pool's members are the title's render targets and
        // depth buffers. Left at WDDM's default priority on cards under 10 GiB, this heap
        // (about 0.5 GiB) is the first thing the system moves to PC memory when a new heap
        // needs room, and the wait for the card then stays at ~100 ms a frame (#4650:
        // 25.9 -> 7.7 fps without it, 26.5 -> 18-20 fps with it). Keep it at HIGH, as
        // LarpCity does since v1.3.1-rc.2 (`LARP_RESIDENCY_ALIAS_POOL`, default on, `0`
        // turns it off).
        if alias_pool_high()
            && let Ok(dev1) = host.device.cast::<ID3D12Device1>()
            && let Ok(pageable) = heap.cast::<ID3D12Pageable>()
        {
            let objects = [Some(pageable)];
            let priorities = [D3D12_RESIDENCY_PRIORITY_HIGH];
            // SAFETY: single valid heap pageable and matching priority pointer.
            if let Err(error) = unsafe { dev1.SetResidencyPriority(1, objects.as_ptr(), priorities.as_ptr()) } {
                crate::cardmem::ALIAS_FAILURES.fetch_add(1, std::sync::atomic::Ordering::Relaxed);
                tracing::warn!(%error, "alias pool priority request failed");
            }
        }
        held += desc.SizeInBytes;
        heaps.push(heap);
    }
    let own: u64 = ones.iter().map(|o| o.size).sum();
    COUNT[LAID_OUT].fetch_add(1, Relaxed);
    LAST[0].store(ones.len() as u64, Relaxed);
    LAST[1].store(own, Relaxed);
    LAST[2].store(held, Relaxed);
    tracing::debug!(
        "alias pool: {:#x}+{:#x} laid out on the host: {} members of {} with pages under them, {} MB with memory of its \
         own each, {} MB in {} heap(s), members overlapping only where the title has them share a page",
        range.0,
        range.1 - range.0,
        ones.len(),
        members.range(range.0..range.1).count(),
        own >> 20,
        held >> 20,
        heaps.len(),
    );
    let places = ones
        .iter()
        .enumerate()
        .map(|(i, o)| (o.address, Place { heap: o.heap, offset: offsets[i], desc: o.desc }))
        .collect();
    Ok(Layout { range, placement, heaps, places, released: Vec::new() })
}

/// The size and alignment of a texture of `desc` made castable to `casts`,
/// where there are any and the host has the call that says.
fn castable_info(host: &crate::host::Host, desc: &D3D12_RESOURCE_DESC, casts: &[u32]) -> Option<(u64, u64)> {
    use windows::Win32::Graphics::Direct3D12::{D3D12_MIP_REGION, D3D12_RESOURCE_DESC1, ID3D12Device12};
    use windows::Win32::Graphics::Dxgi::Common::DXGI_FORMAT;
    use windows::core::Interface;
    if casts.is_empty() {
        return None;
    }
    let device: ID3D12Device12 = host.device.cast().ok()?;
    let desc1 = D3D12_RESOURCE_DESC1 {
        Dimension: desc.Dimension,
        Alignment: desc.Alignment,
        Width: desc.Width,
        Height: desc.Height,
        DepthOrArraySize: desc.DepthOrArraySize,
        MipLevels: desc.MipLevels,
        Format: desc.Format,
        SampleDesc: desc.SampleDesc,
        Layout: desc.Layout,
        Flags: desc.Flags,
        SamplerFeedbackMipRegion: D3D12_MIP_REGION::default(),
    };
    let formats: Vec<DXGI_FORMAT> = casts.iter().map(|&f| DXGI_FORMAT(f as i32)).collect();
    let (count, list) = (formats.len() as u32, formats.as_ptr());
    // SAFETY: one description, its one list of `count` formats.
    let info = unsafe { device.GetResourceAllocationInfo3(0, 1, &desc1, Some(&count), Some(&list), None) };
    (info.SizeInBytes != u64::MAX && info.Alignment != 0).then_some((info.SizeInBytes, info.Alignment))
}

/// The diagnostics report's line.
#[cfg(feature = "diagnostics")]
pub(crate) fn report() {
    let c: [u64; COUNTS] = std::array::from_fn(|i| COUNT[i].load(Relaxed));
    let members = state().as_ref().map_or(0, |s| s.members.len());
    tracing::debug!(
        "memory of the alias pool, shared on the host (on: {}): {members} title objects in it now; layouts made {}, the last \
         of {} members, {} MB with memory of its own each, {} MB in its heaps; host copies placed in a heap since the start: \
         {} textures, {} buffers; made with memory of their own: {} not in the layout (made after it), {} of another \
         description than laid out, {} whose placement the host refused (each expected 0); layouts put off because the \
         pages' table was busy {}, heaps refused {}",
        u8::from(crate::cardmem::share_pool()),
        c[LAID_OUT],
        LAST[0].load(Relaxed),
        LAST[1].load(Relaxed) >> 20,
        LAST[2].load(Relaxed) >> 20,
        c[PLACED_TEXTURES],
        c[PLACED_BUFFERS],
        c[LATE],
        c[UNLIKE],
        c[REFUSED],
        c[BUSY],
        c[NO_HEAP],
    );
}

/// Whether the alias pool's heaps are kept at `D3D12_RESIDENCY_PRIORITY_HIGH`
/// (`LARP_RESIDENCY_ALIAS_POOL`: unset or anything but `0` is on), on every card.
fn alias_pool_high() -> bool {
    static ON: std::sync::OnceLock<bool> = std::sync::OnceLock::new();
    *ON.get_or_init(|| {
        let on = std::env::var_os("LARP_RESIDENCY_ALIAS_POOL")
            .is_none_or(|v| v.to_str().map(str::trim) != Some("0"));
        tracing::info!(on, "alias pool: heaps at HIGH residency priority (LARP_RESIDENCY_ALIAS_POOL)");
        on
    })
}

/// Whether alias-pool host overlaps are bounded to each pair's common console bytes
/// (`LARP_ALIAS_OVERLAP_LIMIT`: unset or anything but `0` is on; issue #215 / larpcity #1816).
fn alias_overlap_limit() -> bool {
    static ON: std::sync::OnceLock<bool> = std::sync::OnceLock::new();
    *ON.get_or_init(|| {
        let on = std::env::var_os("LARP_ALIAS_OVERLAP_LIMIT")
            .is_none_or(|v| v.to_str().map(str::trim) != Some("0"));
        tracing::info!(on, "alias pool: common-byte overlap limit (LARP_ALIAS_OVERLAP_LIMIT)");
        on
    })
}

/// Maximum host byte overlap allowed between two alias-pool members that share `common`
/// console bytes, scaled to the smaller of each member's host size fraction.
fn allowed_overlap(common: u64, bytes_a: u64, size_a: u64, bytes_b: u64, size_b: u64) -> u64 {
    let scaled = |bytes: u64, size: u64| {
        (common.min(bytes) as u128 * size as u128 / bytes.max(1) as u128) as u64
    };
    scaled(bytes_a, size_a).min(scaled(bytes_b, size_b))
}

type Placement = (u64, u64, usize);

/// A previous interval [a,b) can overlap the new one by at most m bytes.
/// If both are longer than m, the two legal regions are end <= a+m or
/// start >= b-m. Visiting forbidden intervals in order of a+m gives the
/// lowest aligned fit in one pass. No changes to the common-page test,
/// heap type, cast list, allocation size or driver alignment.
fn pack_tails(
    original: &[Placement],
    alignment: impl Fn(usize) -> u64,
    allowed: impl Fn(usize, usize) -> u64,
) -> Option<Vec<Placement>> {
    if original.len() < 2 { return None; }
    let granule = original.iter().map(|p| alignment(p.2)).max()?.max(PAGE as u64);
    let extent = |items: &[Placement]| items.iter().map(|p| p.1).max()?.checked_next_multiple_of(granule);
    let limit = extent(original)?;
    let mut result = Vec::<Placement>::with_capacity(original.len());
    let mut blocked = Vec::with_capacity(original.len());
    for &(from, to, i) in original {
        let size = to.checked_sub(from)?;
        let align = alignment(i);
        if size == 0 || !align.is_power_of_two() { return None; }
        blocked.clear();
        for &(a, b, j) in &result {
            let m = allowed(i, j);
            if m < size.min(b - a) {
                blocked.push((a + m, b - m));
            }
        }
        blocked.sort_unstable();
        let mut start = 0u64;
        for &(left, right) in &blocked {
            if start.checked_add(size)? <= left { break; }
            if start < right { start = right.checked_next_multiple_of(align)?; }
        }
        let end = start.checked_add(size)?;
        if end > limit { return None; }
        result.push((start, end, i));
    }
    if extent(&result)? >= limit { return None; }
    // Fail closed on any invalid pair, even in an optimized build.
    for (n, &(a, b, i)) in result.iter().enumerate() {
        for &(c, d, j) in &result[..n] {
            if b.min(d).saturating_sub(a.max(c)) > allowed(i, j) { return None; }
        }
    }
    Some(result)
}

#[cfg(test)]
mod reset_tests {
    use super::*;

    #[test]
    fn alias_tail_fits_only_proven_common_bytes() {
        let p = PAGE as u64;
        let old = [(0, 8*p, 0), (8*p, 14*p, 1), (14*p, 18*p, 2)];
        let new = pack_tails(&old, |_| p, |i,j| if (i,j) == (1,0) { 3*p } else { 0 }).unwrap();
        assert_eq!(new, [(0,8*p,0), (5*p,11*p,1), (11*p,15*p,2)]);
        assert!(pack_tails(&old, |_| p, |_,_| 0).is_none());
        assert!(pack_tails(&old, |_| p, |_,_| p-1).is_none());
        assert!(pack_tails(&old, |_| 0, |_,_| p).is_none());
    }

    #[test]
    fn alias_tail_matches_aligned_exhaustive_search() {
        let p = PAGE as u64;
        for seed in 0..96u64 {
            let align = |i: usize| p << ((seed + i as u64) % 3);
            let cap = |i: usize,j: usize| p * ((i as u64*13 + j as u64*7 + seed) % 11) / 2;
            let old: Vec<_> = (0..12usize).map(|i| {
                let start = 16*p*i as u64;
                (start, start + p*(1+(seed*7+i as u64*3)%12), i)
            }).collect();
            let packed = pack_tails(&old, align, cap).unwrap();
            for (i, &(a,b,k)) in packed.iter().enumerate() {
                let len = old[i].1 - old[i].0;
                let first = (0..=a).step_by(align(i) as usize).find(|&x|
                    packed[..i].iter().all(|&(c,d,j)| d.min(x+len).saturating_sub(x.max(c)) <= cap(i,j)));
                assert_eq!((Some(a), b-a, k), (first, len, i));
            }
        }
    }

    fn layout(placement: u64, key: u64) -> Layout {
        Layout {
            range: (0, PAGE),
            placement,
            heaps: Vec::new(),
            places: HashMap::new(),
            released: vec![key],
        }
    }

    #[test]
    fn reset_views_require_both_recording_grace_and_completed_submissions() {
        let mut reset = ResetViews::default();
        reset.add(&mut layout(1, 42), 2, 10);
        assert!(reset.take(12, (50, 50)).is_none());
        assert!(reset.take(13, (60, 59)).is_none());
        assert_eq!(reset.take(14, (60, 60)), Some(HashSet::from([42])));
        assert!(reset.take(15, (61, 61)).is_none());
    }

    #[test]
    fn reset_views_ignore_current_ranges_and_wait_for_the_latest_reset() {
        let mut reset = ResetViews::default();
        let mut active = layout(2, 22);
        reset.add(&mut active, 2, 10);
        assert!(reset.keys.is_empty());
        assert_eq!(active.released, [22]);
        reset.add(&mut layout(1, 11), 2, 10);
        reset.add(&mut active, 3, 12);
        assert!(reset.take(14, (60, 60)).is_none());
        assert_eq!(reset.take(15, (60, 60)), Some(HashSet::from([11, 22])));
    }
}

#[cfg(test)]
mod overlap_tests {
    use super::allowed_overlap;

    #[test]
    fn allowed_overlap_scales_common_console_bytes_to_host_size() {
        // 1 MiB shared out of a 4 MiB (host 4 MiB) and 2 MiB (host 3 MiB) member -> min(1 MiB, 1.5 MiB) = 1 MiB.
        assert_eq!(allowed_overlap(1 << 20, 4 << 20, 4 << 20, 2 << 20, 3 << 20), 1 << 20);
        // Zero common bytes allows zero host overlap even if pages touch.
        assert_eq!(allowed_overlap(0, 4 << 20, 4 << 20, 2 << 20, 2 << 20), 0);
        // Full overlap caps at the smaller member's host size.
        assert_eq!(allowed_overlap(2 << 20, 4 << 20, 4 << 20, 2 << 20, 2 << 20), 2 << 20);
    }
}

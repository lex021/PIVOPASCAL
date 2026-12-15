//! Tables the CPU writes and shaders read at every access, on a card whose memory the CPU cannot
//! map.
//!
//! A translated program reads a buffer in three steps that wait for each other: the view's slot in
//! its stage's list (the lists' scratch memory, `crate::host`), the slot's shift in the view heap's
//! table (`crate::descriptor::host`), then the bytes. Where the host has GPU upload heaps
//! (`Host::card_mapped_buffer`: a large BAR) the first two are in the card's memory, mapped. A card
//! without one read them in the PC's memory, where each of these dependent loads waits longer (about
//! three times as long, measured once on a GTX 1080).
//!
//! On such a card ([`on`]) the buffer shaders see is in the card's memory and the CPU writes another,
//! in upload memory: what it wrote goes up on the copy queue ahead of the submission whose lists read
//! it (`Host::tables_send`). Of a list's scratch memory that is all it handed out
//! (`HostList::scratch_up`), of a table by slot the pages written since they last went up ([`Pages`]).

use crate::host::{CopyClass, CopyUp, Host};
use crate::hostmem::Pool;
use std::sync::atomic::{AtomicU64, Ordering};
use std::sync::{Arc, Mutex, Weak};
use windows::Win32::Graphics::Direct3D12::*;

/// Whether the tables are the card's with the CPU's side in upload memory: a card whose memory the
/// CPU cannot map, under Microsoft's runtime (vkd3d-proton places upload memory by itself).
pub(crate) fn on(host: &Host) -> bool {
    !host.card_mapped_supported() && !crate::host::on_wine() && asked()
}

/// `LARP_CARD_TABLES=0` (or `off`) leaves them in upload memory, as before: the way back if the
/// card's copy misbehaves on some host.
fn asked() -> bool {
    static ON: std::sync::OnceLock<bool> = std::sync::OnceLock::new();
    *ON.get_or_init(|| !std::env::var("LARP_CARD_TABLES").is_ok_and(|v| matches!(v.trim(), "0" | "off")))
}

/// A buffer shaders read, in the card's memory, and the one the CPU writes in its place, as long and
/// mapped at `data`.
pub(crate) struct Twin {
    pub(crate) card: ID3D12Resource,
    pub(crate) up: ID3D12Resource,
    pub(crate) data: *mut u8,
}

/// A [`Twin`] of `size` bytes, neither side zeroed; `None` where the tables stay where they were
/// ([`on`]) or one side could not be made.
pub(crate) fn twin(host: &Host, size: u64) -> Option<Twin> {
    if !on(host) {
        return None;
    }
    let card = crate::heaps::buffer(
        &host.device,
        crate::heaps::Kind::Card,
        Pool::Bind,
        size,
        D3D12_RESOURCE_STATE_COMMON,
        D3D12_RESOURCE_FLAG_NONE,
    )
    .or_else(|| host.uav_buffer(Pool::Bind, size))?;
    let (up, data) = host.upload_buffer(Pool::Bind, size)?;
    Some(Twin { card, up, data })
}

/// A table of dwords by slot that shaders read and the CPU writes at any time ([`Table::set`]).
pub(crate) struct Table {
    buffer: ID3D12Resource,
    data: *mut u32,
    dwords: usize,
    /// What sends its writes up, where `buffer` is not what the CPU writes.
    sides: Option<Arc<Sides>>,
}

// SAFETY: the mapping lives as long as the buffers the table holds; a dword has one writer at a time
// ([`Table::set`]).
unsafe impl Send for Table {}
// SAFETY: as above.
unsafe impl Sync for Table {}

/// A [`Table`]'s two buffers and the pages of it to send.
struct Sides {
    card: ID3D12Resource,
    up: ID3D12Resource,
    pages: Pages,
}

impl Drop for Sides {
    /// A copy sent may not have run yet, nor the lists that read what it wrote.
    fn drop(&mut self) {
        crate::host::retire(self.card.clone());
        crate::host::retire(self.up.clone());
    }
}

/// The tables whose writes are sent ([`Host::tables_send`]).
static TABLES: Mutex<Vec<Weak<Sides>>> = Mutex::new(Vec::new());

impl Table {
    /// `dwords` dwords of zero: in the card's memory, mapped or with a CPU side, else in upload
    /// memory.
    pub(crate) fn new(host: &Host, dwords: u32) -> Option<Self> {
        let bytes = u64::from(dwords) * 4;
        let (buffer, data, up) = match twin(host, bytes) {
            Some(Twin { card, up, data }) => (card, data, Some(up)),
            None => {
                let (buffer, data) =
                    host.card_mapped_buffer(Pool::Bind, bytes).or_else(|| host.upload_buffer(Pool::Bind, bytes))?;
                (buffer, data, None)
            }
        };
        // SAFETY: the buffer's whole mapping.
        unsafe { std::ptr::write_bytes(data, 0, bytes as usize) };
        let sides = up.map(|up| {
            let sides = Arc::new(Sides { card: buffer.clone(), up, pages: Pages::new(bytes) });
            sides.pages.wrote_all();
            TABLES.lock().unwrap_or_else(|e| e.into_inner()).push(Arc::downgrade(&sides));
            sides
        });
        Some(Self { buffer, data: data.cast(), dwords: dwords as usize, sides })
    }

    /// The buffer shaders read.
    pub(crate) fn buffer(&self) -> &ID3D12Resource {
        &self.buffer
    }

    /// Dword `index` is `value` for every list submitted from here on, and may be for those that
    /// run now (a dword: they read what it was or what it is). By one writer of the dword at a time.
    pub(crate) fn set(&self, index: u32, value: u32) {
        assert!((index as usize) < self.dwords);
        // SAFETY: inside the mapping.
        unsafe { self.data.add(index as usize).write_volatile(value) };
        if let Some(sides) = &self.sides {
            sides.pages.wrote(u64::from(index) * 4);
        }
    }
}

/// Tables with writes to send, held until the copies of them are sent ([`changed`]).
#[must_use]
pub(crate) struct Held(#[allow(dead_code)] Vec<Arc<Sides>>);

/// Adds to `copies` what was written of the tables since the last call.
pub(crate) fn changed(copies: &mut Vec<CopyUp>) -> Held {
    let mut tables = TABLES.lock().unwrap_or_else(|e| e.into_inner());
    let mut held = Vec::with_capacity(tables.len());
    tables.retain(|table| {
        let table = table.upgrade();
        let alive = table.is_some();
        held.extend(table);
        alive
    });
    drop(tables);
    for table in &held {
        table.pages.take(|from, to| {
            copies.push(CopyUp {
                class: CopyClass::Tables,
                to: table.card.clone(),
                from: table.up.clone(),
                offset: from,
                at: from,
                len: to - from,
            });
        });
    }
    Held(held)
}

/// A page of [`Pages`].
const PAGE: u64 = 4 << 10;

/// The pages of a mapped table written since they were last sent up.
pub(crate) struct Pages {
    bits: Box<[AtomicU64]>,
    bytes: u64,
}

impl Pages {
    /// Over a table of `bytes`, none of them written.
    pub(crate) fn new(bytes: u64) -> Self {
        Self { bits: (0..bytes.div_ceil(PAGE).div_ceil(64)).map(|_| AtomicU64::new(0)).collect(), bytes }
    }

    /// The byte at `at` was written, before this call.
    ///
    /// The bit is stored even where it is set: a sender may take it between that write and this
    /// call, with the write still in this processor's write-combining buffer (the locked store here
    /// empties it), and the page has to go up again.
    pub(crate) fn wrote(&self, at: u64) {
        let page = at / PAGE;
        self.bits[(page / 64) as usize].fetch_or(1 << (page % 64), Ordering::Release);
    }

    /// Every byte was written, before this call.
    pub(crate) fn wrote_all(&self) {
        let pages = self.bytes.div_ceil(PAGE);
        for (word, from) in self.bits.iter().zip((0..pages).step_by(64)) {
            word.fetch_or(u64::MAX >> (64 - (pages - from).min(64)), Ordering::Release);
        }
    }

    /// Calls `range` with the bytes `[from, to)` of each run of pages written since the last call:
    /// what is there when `range` reads them, or later, has every write before a [`Pages::wrote`]
    /// that came before this call.
    pub(crate) fn take(&self, mut range: impl FnMut(u64, u64)) {
        // The run of pages so far, `[from, to)`.
        let mut run: Option<(u64, u64)> = None;
        for (word, first) in self.bits.iter().zip((0..).step_by(64)) {
            if word.load(Ordering::Relaxed) == 0 {
                continue;
            }
            let mut bits = word.swap(0, Ordering::Acquire);
            while bits != 0 {
                let skip = bits.trailing_zeros();
                let pages = (bits >> skip).trailing_ones();
                let from = first + u64::from(skip);
                let to = from + u64::from(pages);
                bits &= !((u64::MAX >> (64 - pages)) << skip);
                run = match run {
                    Some((start, end)) if end == from => Some((start, to)),
                    Some((start, end)) => {
                        range(start * PAGE, (end * PAGE).min(self.bytes));
                        Some((from, to))
                    }
                    None => Some((from, to)),
                };
            }
        }
        if let Some((start, end)) = run {
            range(start * PAGE, (end * PAGE).min(self.bytes));
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn taken(pages: &Pages) -> Vec<(u64, u64)> {
        let mut out = Vec::new();
        pages.take(|from, to| out.push((from, to)));
        out
    }

    #[test]
    fn a_written_page_goes_up_once_and_again_when_it_is_written_again() {
        let pages = Pages::new(1 << 20);
        assert_eq!(taken(&pages), []);
        pages.wrote(5000);
        pages.wrote(5004);
        assert_eq!(taken(&pages), [(4096, 8192)]);
        assert_eq!(taken(&pages), []);
        pages.wrote(8191);
        assert_eq!(taken(&pages), [(4096, 8192)]);
    }

    #[test]
    fn pages_that_touch_go_up_as_one_range_also_across_the_words_of_the_map() {
        let pages = Pages::new(1 << 20);
        for page in [0, 2, 3, 63, 64, 65, 200] {
            pages.wrote(page * PAGE);
        }
        assert_eq!(
            taken(&pages),
            [(0, PAGE), (2 * PAGE, 4 * PAGE), (63 * PAGE, 66 * PAGE), (200 * PAGE, 201 * PAGE)]
        );
    }

    #[test]
    fn the_last_range_ends_where_the_table_does() {
        let pages = Pages::new(3 * PAGE + 100);
        pages.wrote(3 * PAGE + 96);
        assert_eq!(taken(&pages), [(3 * PAGE, 3 * PAGE + 100)]);
        pages.wrote_all();
        assert_eq!(taken(&pages), [(0, 3 * PAGE + 100)]);
        let whole = Pages::new(128 * PAGE);
        whole.wrote_all();
        assert_eq!(taken(&whole), [(0, 128 * PAGE)]);
    }

    /// Writers store and then mark, a sender takes the marks and then copies, all at once: whatever
    /// was written is in the copy after the take that follows the last write.
    #[test]
    fn no_write_is_lost_to_a_send_under_way() {
        const DWORDS: usize = 64 << 10;
        let table: Vec<AtomicU64> = (0..DWORDS).map(|_| AtomicU64::new(0)).collect();
        let pages = Pages::new(DWORDS as u64 * 4);
        let mut copy = vec![0; DWORDS];
        let send = |copy: &mut Vec<u64>| {
            pages.take(|from, to| {
                for i in from as usize / 4..to as usize / 4 {
                    copy[i] = table[i].load(Ordering::Relaxed);
                }
            });
        };
        let left = AtomicU64::new(4);
        std::thread::scope(|s| {
            for writer in 0..4usize {
                let (table, pages, left) = (&table, &pages, &left);
                s.spawn(move || {
                    for n in 1..60_000usize {
                        let at = (n * 7919 + writer * 13) * 4 % DWORDS + writer;
                        table[at].store(n as u64, Ordering::Relaxed);
                        pages.wrote(at as u64 * 4);
                    }
                    left.fetch_sub(1, Ordering::Release);
                });
            }
            while left.load(Ordering::Acquire) != 0 {
                send(&mut copy);
            }
            send(&mut copy);
        });
        let now: Vec<u64> = table.iter().map(|v| v.load(Ordering::Relaxed)).collect();
        assert!(now.iter().any(|&v| v != 0));
        assert!(copy == now, "a written dword did not go up");
    }
}

/// What the card sees, read back from it.
#[cfg(test)]
mod device_tests {
    use crate::host::{Host, HostList, StepFrom, host};
    use crate::hostmem::Pool;
    use windows::Win32::Graphics::Direct3D12::*;

    fn card() -> &'static Host {
        let host = host().expect("a D3D12 device");
        assert!(super::on(host), "this host maps the card's memory: its tables are there already");
        host
    }

    /// Whether `buffer` is in memory the CPU cannot map.
    fn on_card(buffer: &ID3D12Resource) -> bool {
        let mut heap = D3D12_HEAP_PROPERTIES::default();
        // SAFETY: a plain query of a live buffer.
        unsafe { buffer.GetHeapProperties(Some(&mut heap), None).unwrap() };
        heap.Type == D3D12_HEAP_TYPE_DEFAULT
    }

    /// Runs `list` (which the layer would skip with nothing of the title's in it) and gives the first `len`
    /// bytes of `back`, which it copied into.
    fn run(host: &Host, list: &HostList, back: &ID3D12Resource, len: usize) -> Vec<u8> {
        list.note_gpu_work();
        list.close();
        host.execute(&[list]);
        let mut data = std::ptr::null_mut();
        // SAFETY: a read-back buffer of at least `len` bytes that the card has finished with.
        unsafe {
            back.Map(0, None, Some(&mut data)).unwrap();
            let bytes = std::slice::from_raw_parts(data.cast::<u8>(), len).to_vec();
            back.Unmap(0, None);
            bytes
        }
    }

    #[test]
    #[ignore = "requires a hardware D3D12 adapter with no GPU upload heap"]
    fn scratch_memory_is_the_cards_and_holds_every_byte_written_before_the_list_runs() {
        let host = card();
        let list = host.new_list().unwrap();
        // The first chunk left with room in it, the second filled to its end, a third begun.
        let sizes = [1000u64, 200 << 10, 100 << 10, (4 << 20) - (100 << 10), 48, 5000];
        let total: u64 = sizes.iter().sum();
        let back = host.read_back_buffer(Pool::ReadBack, total).unwrap();
        let mut want = Vec::new();
        for (k, len) in sizes.into_iter().enumerate() {
            let (buffer, offset, gpu, to) = list.scratch_view(len).unwrap();
            assert!(on_card(&buffer), "the buffer shaders read of piece {k} is in the PC's memory");
            // SAFETY: a live buffer.
            assert_eq!(gpu, unsafe { buffer.GetGPUVirtualAddress() } + offset);
            let bytes: Vec<u8> = (0..len).map(|i| (i % 251) as u8 ^ (k as u8 * 37)).collect();
            if k % 2 == 0 {
                // SAFETY: `len` bytes of the list's scratch memory.
                unsafe { std::ptr::copy_nonoverlapping(bytes.as_ptr(), to, bytes.len()) };
            } else {
                // Filled at the submission, as constants are.
                list.defer_fill(to, bytes.as_ptr(), bytes.len(), StepFrom::FillRoot);
            }
            // SAFETY: an open list; ranges inside live buffers the list or the test holds.
            unsafe { list.list.CopyBufferRegion(&back, want.iter().map(Vec::len).sum::<usize>() as u64, &*buffer, offset, len) };
            want.push(bytes);
        }
        let got = run(host, &list, &back, total as usize);
        let mut at = 0;
        for (k, bytes) in want.iter().enumerate() {
            assert!(got[at..at + bytes.len()] == bytes[..], "piece {k} of {} bytes is not what was written", bytes.len());
            at += bytes.len();
        }
    }

    #[test]
    #[ignore = "requires a hardware D3D12 adapter with no GPU upload heap"]
    fn a_shift_set_is_in_the_cards_table_for_the_next_list_that_runs() {
        let host = card();
        let heap = crate::descriptor::test_view_heap();
        let views = heap.host().unwrap();
        let table = views.shifts_buffer().unwrap();
        assert!(on_card(table), "the table of shifts is in the PC's memory");
        assert!(on_card(views.strides_buffer().unwrap()), "the table of strides is in the PC's memory");
        let read = |index: u32| {
            let list = host.new_list().unwrap();
            let back = host.read_back_buffer(Pool::ReadBack, 4).unwrap();
            // SAFETY: an open list, a dword inside two live buffers.
            unsafe { list.list.CopyBufferRegion(&back, 0, table, u64::from(index) * 4, 4) };
            u32::from_le_bytes(run(host, &list, &back, 4).try_into().unwrap())
        };
        let (near, far) = (77, larp_shader::emit::SLOT_STRIDES_COUNT - 1);
        assert_eq!((read(near), read(far)), (0, 0));
        views.set_shift(near, 8);
        views.set_shift(far, 12);
        assert_eq!((read(near), read(far)), (8, 12));
        views.set_shift(near, 0);
        assert_eq!((read(near), read(far)), (0, 12));
    }

    /// The slot it reads by is no list's to take, and none that translated programs name.
    #[test]
    #[ignore = "requires a hardware D3D12 adapter with no GPU upload heap"]
    fn a_program_reads_the_shifts_by_the_view_the_heap_has_of_them() {
        const SOURCE: &str = "cbuffer C : register(b0) { uint4 at; }; ByteAddressBuffer shifts : register(t0); \
                              RWByteAddressBuffer to : register(u0); \
                              [numthreads(1, 1, 1)] void main() { to.Store3(0, uint3(shifts.Load(at.x), shifts.Load(at.y), shifts.Load(at.z))); }";
        let host = card();
        let heap = crate::descriptor::test_view_heap();
        let views = heap.host().unwrap();
        let (near, far) = (77, larp_shader::emit::SLOT_STRIDES_COUNT - 1);
        views.set_shift(near, 8);
        views.set_shift(far, 12);
        let range =
            D3D12_DESCRIPTOR_RANGE { RangeType: D3D12_DESCRIPTOR_RANGE_TYPE_SRV, NumDescriptors: 1, ..Default::default() };
        let table = D3D12_ROOT_PARAMETER {
            ParameterType: D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE,
            Anonymous: D3D12_ROOT_PARAMETER_0 {
                DescriptorTable: D3D12_ROOT_DESCRIPTOR_TABLE { NumDescriptorRanges: 1, pDescriptorRanges: &range },
            },
            ShaderVisibility: D3D12_SHADER_VISIBILITY_ALL,
        };
        let root = crate::host::root_signature_from_params(
            &host.device,
            &[crate::host::root_param_constants(0, 4), table, crate::host::root_param_descriptor(D3D12_ROOT_PARAMETER_TYPE_UAV, 0)],
        )
        .unwrap();
        let program = crate::indirect::compute(&host.device, &root, SOURCE).unwrap();
        let view = views.shifts_view().expect("the heap has no view of its shifts");
        use larp_shader::emit::{heap_view_slot, loop_report_slot, mesh_report_slot};
        for slot in [heap_view_slot(), loop_report_slot(), mesh_report_slot()] {
            assert_ne!(view, views.gpu_handle(slot).ptr, "translated programs have a use of their own for slot {slot}");
        }
        let mut taken = Vec::new();
        while let Some(slot) = views.dynamic(1) {
            taken.push(views.gpu_handle(slot).ptr);
        }
        assert!(!taken.is_empty() && !taken.contains(&view), "a list took the slot of the shifts' view");
        let list = host.new_list().unwrap();
        let to = host.uav_buffer(Pool::Bind, 16).unwrap();
        let back = host.read_back_buffer(Pool::ReadBack, 12).unwrap();
        // (Past the table's end a view reads zero.)
        let at = [near * 4, far * 4, larp_shader::emit::SLOT_STRIDES_COUNT * 4];
        // SAFETY: an open list, live objects the test holds until the card is done, constants of the parameter's size.
        unsafe {
            let l = &list.list;
            l.SetDescriptorHeaps(&[Some(views.heap.clone())]);
            l.SetComputeRootSignature(&root);
            l.SetPipelineState(&program);
            l.SetComputeRoot32BitConstants(0, 3, at.as_ptr().cast(), 0);
            l.SetComputeRootDescriptorTable(1, D3D12_GPU_DESCRIPTOR_HANDLE { ptr: view });
            l.SetComputeRootUnorderedAccessView(2, to.GetGPUVirtualAddress());
            l.Dispatch(1, 1, 1);
            l.ResourceBarrier(&[crate::host::transition(&to, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE)]);
            l.CopyBufferRegion(&back, 0, &to, 0, 12);
        }
        let got = run(host, &list, &back, 12);
        let got: Vec<u32> = got.chunks_exact(4).map(|b| u32::from_le_bytes(b.try_into().unwrap())).collect();
        assert_eq!(got, [8, 12, 0]);
    }
}

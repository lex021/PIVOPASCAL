//! Sparse per-list queries. Resolve once at close, read only on fence retirement.
use crate::host::HostList;
use std::sync::{
    Mutex, OnceLock,
    atomic::{AtomicU64, Ordering::Relaxed},
};
use windows::Win32::Graphics::{Direct3D12::*, Dxgi::Common::DXGI_SAMPLE_DESC};

const CAP: u32 = 4;
static FRAME: AtomicU64 = AtomicU64::new(0);
static SEQ: AtomicU64 = AtomicU64::new(0);
static BUDGET: AtomicU64 = AtomicU64::new(0);

#[inline]
fn enabled() -> bool {
    static ON: OnceLock<bool> = OnceLock::new();
    *ON.get_or_init(|| {
        let on = larp_core::switch::on("LARP_VISIBILITY_DIAG");
        if on { tracing::info!(target:"larp_gpu::host","visibility diagnostics: sampled pipeline statistics, 120 frame interval"); }
        on
    })
}
pub(crate) fn frame() {
    if enabled() && (FRAME.fetch_add(1, Relaxed) + 1).is_multiple_of(120) {
        BUDGET.store(24, Relaxed);
    }
}
#[derive(Default)]
pub(crate) struct Samples(Mutex<Option<Page>>);
struct Page {
    heap: ID3D12QueryHeap,
    back: ID3D12Resource,
    tags: Vec<Tag>,
}
struct Tag {
    frame: u64,
    path: &'static str,
    targets: usize,
    limit: u32,
    counted: bool,
    shader: String,
}
impl Page {
    fn new() -> Option<Self> {
        let device = &crate::host::host()?.device;
        let mut heap = None;
        let mut back = None;
        let props = D3D12_HEAP_PROPERTIES {
            Type: D3D12_HEAP_TYPE_READBACK,
            ..Default::default()
        };
        let desc = D3D12_RESOURCE_DESC {
            Dimension: D3D12_RESOURCE_DIMENSION_BUFFER,
            Width: CAP as u64 * size_of::<D3D12_QUERY_DATA_PIPELINE_STATISTICS>() as u64,
            Height: 1,
            DepthOrArraySize: 1,
            MipLevels: 1,
            SampleDesc: DXGI_SAMPLE_DESC {
                Count: 1,
                Quality: 0,
            },
            Layout: D3D12_TEXTURE_LAYOUT_ROW_MAJOR,
            ..Default::default()
        };
        // SAFETY: private per-list resources held through submission and retirement.
        unsafe {
            device
                .CreateQueryHeap(
                    &D3D12_QUERY_HEAP_DESC {
                        Type: D3D12_QUERY_HEAP_TYPE_PIPELINE_STATISTICS,
                        Count: CAP,
                        NodeMask: 0,
                    },
                    &mut heap,
                )
                .ok()?;
            device
                .CreateCommittedResource(
                    &props,
                    D3D12_HEAP_FLAG_NONE,
                    &desc,
                    D3D12_RESOURCE_STATE_COPY_DEST,
                    None,
                    &mut back,
                )
                .ok()?;
        }
        Some(Self {
            heap: heap?,
            back: back?,
            tags: Vec::with_capacity(CAP as usize),
        })
    }
}
impl Samples {
    pub(crate) fn reset(&self) {
        if enabled()
            && let Some(p) = self.0.lock().unwrap_or_else(|e| e.into_inner()).as_mut()
        {
            p.tags.clear();
        }
    }
}
pub(crate) struct Sample<'a>(&'a HostList, ID3D12QueryHeap, u32);
impl Drop for Sample<'_> {
    fn drop(&mut self) {
        // SAFETY: exact pair for the query begun below, on the same open list.
        unsafe {
            self.0
                .list
                .EndQuery(&self.1, D3D12_QUERY_TYPE_PIPELINE_STATISTICS, self.2)
        }
    }
}
#[inline]
pub(crate) fn begin<'a>(
    list: &'a HostList,
    path: &'static str,
    targets: usize,
    limit: u32,
    counted: bool,
    shader: &str,
) -> Option<Sample<'a>> {
    if !enabled()
        || BUDGET.load(Relaxed) == 0
        || !SEQ.fetch_add(1, Relaxed).is_multiple_of(127)
        || list.queries().open()
    {
        return None;
    }
    // SAFETY: GetType reads immutable list metadata.
    if unsafe { list.list.GetType() } != D3D12_COMMAND_LIST_TYPE_DIRECT {
        return None;
    }
    let mut slot = list
        .zones
        .visibility
        .0
        .lock()
        .unwrap_or_else(|e| e.into_inner());
    if slot.is_none() {
        *slot = Page::new();
    }
    let p = slot.as_mut()?;
    let i = p.tags.len() as u32;
    if i >= CAP {
        return None;
    }
    BUDGET
        .fetch_update(Relaxed, Relaxed, |b| b.checked_sub(1))
        .ok()?;
    p.tags.push(Tag {
        frame: FRAME.load(Relaxed),
        path,
        targets,
        limit,
        counted,
        shader: shader.into(),
    });
    // SAFETY: distinct indices in a list-local heap, no open game query.
    unsafe {
        list.list
            .BeginQuery(&p.heap, D3D12_QUERY_TYPE_PIPELINE_STATISTICS, i)
    }
    Some(Sample(list, p.heap.clone(), i))
}
pub(super) fn close(list: &HostList) {
    if enabled()
        && let Some(p) = list
            .zones
            .visibility
            .0
            .lock()
            .unwrap_or_else(|e| e.into_inner())
            .as_ref()
        && !p.tags.is_empty()
    {
        // SAFETY: all sampled scopes ended before Close.
        unsafe {
            list.list.ResolveQueryData(
                &p.heap,
                D3D12_QUERY_TYPE_PIPELINE_STATISTICS,
                0,
                p.tags.len() as u32,
                &p.back,
                0,
            )
        }
    }
}
pub(super) fn landed(list: &HostList) {
    if !enabled() {
        return;
    }
    let mut lock = list
        .zones
        .visibility
        .0
        .lock()
        .unwrap_or_else(|e| e.into_inner());
    let Some(p) = lock.as_mut() else { return };
    if p.tags.is_empty() {
        return;
    }
    let mut data = std::ptr::null_mut();
    // SAFETY: called after the submission fence, before the list returns to its pool.
    unsafe {
        if p.back.Map(0, None, Some(&mut data)).is_err() {
            p.tags.clear();
            return;
        }
        for (i, t) in p.tags.drain(..).enumerate() {
            let q = data
                .cast::<D3D12_QUERY_DATA_PIPELINE_STATISTICS>()
                .add(i)
                .read_unaligned();
            tracing::info!(target:"larp_gpu::host",frame=t.frame,path=t.path,targets=t.targets,limit=t.limit,counted=t.counted,shader=%t.shader,
                primitives=q.IAPrimitives,vs=q.VSInvocations,clip_in=q.CInvocations,clip_out=q.CPrimitives,ps=q.PSInvocations,cs=q.CSInvocations,"visibility sample");
        }
        p.back.Unmap(0, Some(&D3D12_RANGE { Begin: 0, End: 0 }));
    }
}

//! Recording-local cache. Only positive resolutions enter it. The caller still
//! installs bindings via Sent, which tracks signature changes and invalidations.
use super::{Arg, HostList, HotTables};
use crate::host::FastMap;
use windows::Win32::Graphics::Direct3D12::ID3D12Resource;

#[derive(Default, Clone, Copy, PartialEq, Eq)]
pub(super) struct Epoch {
    refresh: (u64, u64),
    indirect: u64,
    writes: u64,
    seq: u64,
    frame: u64,
    opened: u64,
    part: u64,
    live: u64,
    list: u64,
}
impl Epoch {
    pub(super) fn read(list: &HostList, part: u64, live: u64) -> Self {
        Self {
            refresh: list.refresh_key(),
            indirect: list.indirect_epoch(),
            writes: list.texture_writes(),
            seq: crate::descriptor::stage::seq(),
            frame: crate::frame::current(),
            opened: crate::bufobj::opened(),
            part,
            live,
            list: list.id(),
        }
    }
}
#[derive(Clone, Copy, PartialEq, Eq)]
pub(super) struct Input {
    pub address: u64,
    pub size: u64,
    pub kind: Arg,
    pub bias: bool,
}
#[derive(Clone, Copy)]
struct Binding {
    input: Input,
    param: u32,
    value: u64,
}
type Stage = (usize, usize, bool);
#[derive(Default)]
struct Line {
    epoch: Option<Epoch>,
    stage: Option<Stage>,
    args: Vec<Binding>,
}
type RawKey = (usize, u32, u32, [u32; 5]);

#[derive(Default)]
pub(super) struct Reuse {
    epoch: Option<Epoch>,
    lines: Vec<[Line; 2]>,
    current: Option<usize>,
    // Independent of the shader and parameter number.
    addresses: FastMap<(u64, u64, u8, bool), u64>,
    raw_slots: FastMap<RawKey, u32>,
    raw_hot: [(RawKey, u32); 16],
    raw_valid: u16,
    pub snapshots: FastMap<(usize, u64, u64, bool), (ID3D12Resource, u64)>,
}
pub(super) fn enabled() -> bool {
    static ON: std::sync::OnceLock<bool> = std::sync::OnceLock::new();
    !cfg!(feature = "diagnostics")
        && *ON.get_or_init(|| std::env::var("LARP_VIEW_REUSE").as_deref() != Ok("0"))
}
impl Reuse {
    fn clear_raw(&mut self) {
        self.raw_valid = 0;
        self.raw_slots.clear();
    }
    #[inline]
    fn raw_line(k: &RawKey) -> usize {
        (k.1.wrapping_mul(0x9e37_79b1) >> 28) as usize
    }
    #[inline]
    pub(super) fn raw_get(&mut self, k: RawKey) -> Option<u32> {
        let i = Self::raw_line(&k);
        if self.raw_valid & (1 << i) != 0 && self.raw_hot[i].0 == k {
            return Some(self.raw_hot[i].1);
        }
        let slot = *self.raw_slots.get(&k)?;
        self.raw_hot[i] = (k, slot);
        self.raw_valid |= 1 << i;
        Some(slot)
    }
    pub(super) fn raw_put(&mut self, k: RawKey, slot: u32) {
        self.raw_slots.insert(k, slot);
        let i = Self::raw_line(&k);
        self.raw_hot[i] = (k, slot);
        self.raw_valid |= 1 << i;
    }
    // All inputs must match before the first root is installed. No partial replay.
    pub fn replay(
        &self,
        n: usize,
        mut expected: impl FnMut(usize) -> Option<(u32, Input)>,
        mut send: impl FnMut(u32, Arg, u64),
    ) -> bool {
        let Some(i) = self.current else { return false };
        let args = &self.lines[i][0].args;
        if n == 0
            || n != args.len()
            || !args
                .iter()
                .enumerate()
                .all(|(j, b)| expected(j) == Some((b.param, b.input)))
        {
            return false;
        }
        for b in args {
            send(b.param, b.input.kind, b.value);
        }
        true
    }
    pub fn reset(&mut self) {
        self.current = None;
        self.epoch = None;
        self.addresses.clear();
        self.snapshots.clear();
        self.clear_raw();
        for line in self.lines.iter_mut().flatten() {
            line.stage = None;
            line.args.clear();
        }
    }
    pub fn sync(&mut self, e: Epoch) {
        if self.epoch != Some(e) {
            // Drop old snapshots, not the backing allocations of the maps.
            self.current = None;
            self.epoch = Some(e);
            self.addresses.clear();
            self.snapshots.clear();
            self.clear_raw();
        }
    }
    pub fn begin(&mut self, stage: Stage, epoch: Epoch) {
        self.sync(epoch);
        if self.lines.is_empty() {
            self.lines.resize_with(64, Default::default);
        }
        let i = HotTables::bucket((stage.0, stage.1 as u64, stage.2 as usize));
        let set = &mut self.lines[i];
        if set[0].stage != Some(stage) {
            set.swap(0, 1);
            if set[0].stage != Some(stage) {
                set[0].stage = Some(stage);
                set[0].args.clear();
            }
        }
        if set[0].epoch != Some(epoch) {
            set[0].args.clear();
            set[0].epoch = Some(epoch);
        }
        self.current = Some(i);
    }
    pub fn get(&self, idx: usize, param: u32, input: Input) -> Option<u64> {
        let line = &self.lines[self.current?][0];
        if let Some(b) = line.args.get(idx) {
            if b.input == input && b.param == param {
                return Some(b.value);
            }
        }
        if input.kind == Arg::Table {
            return None;
        }
        self.addresses
            .get(&(input.address, input.size, input.kind as u8, input.bias))
            .copied()
    }
    pub fn put(&mut self, idx: usize, param: u32, input: Input, value: u64) {
        let Some(i) = self.current else { return };
        let line = &mut self.lines[i][0];
        let b = Binding {
            input,
            param,
            value,
        };
        if idx < line.args.len() {
            line.args[idx] = b;
        } else if idx == line.args.len() && idx < 24 {
            line.args.push(b);
        }
        if input.kind != Arg::Table {
            self.addresses.insert(
                (input.address, input.size, input.kind as u8, input.bias),
                value,
            );
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    fn input(i: u64) -> Input {
        Input {
            kind: match i % 3 {
                0 => Arg::Srv,
                1 => Arg::Cbv,
                _ => Arg::Table,
            },
            address: i + 1,
            size: 64,
            bias: false,
        }
    }
    #[test]
    fn raw_slots_are_scoped_by_heap_generation_and_writes() {
        let mut m = Reuse::default();
        m.sync(Epoch::default());
        let key = (12, 23, 34, [0; 5]);
        m.raw_put(key, 99);
        assert_eq!(m.raw_get(key), Some(99));
        let other = (13, 23, 35, [0; 5]);
        m.raw_put(other, 77);
        assert_eq!(m.raw_get(key), Some(99));
        assert_eq!(m.raw_get(other), Some(77));
        m.raw_put(other, 33);
        assert_eq!(m.raw_get(other), Some(33));
        m.sync(Epoch::default());
        assert_eq!(m.raw_slots.get(&key), Some(&99));
        assert!(!m.raw_slots.contains_key(&(12, 23, 35, [0; 5])));
        assert!(!m.raw_slots.contains_key(&(13, 23, 34, [0; 5])));
        assert!(!m.raw_slots.contains_key(&(12, 23, 34, [1; 5])));
        m.sync(Epoch {
            indirect: 1,
            ..Default::default()
        });
        assert!(m.raw_slots.is_empty());
        assert_eq!(m.raw_get(other), None);
    }
    #[test]
    fn full_bundle_is_atomic() {
        let mut m = Reuse::default();
        m.begin((1, 2, false), Epoch::default());
        for i in 0..25 {
            m.put(i, i as u32, input(i as u64), i as u64 + 1);
        }
        assert!(!m.replay(25, |_| None, |_, _, _| panic!()));
        assert!(!m.replay(
            24,
            |i| Some((i as u32, input(if i == 23 { 25 } else { i as u64 }))),
            |_, _, _| panic!()
        ));
        let mut values = vec![];
        assert!(m.replay(
            24,
            |i| Some((i as u32, input(i as u64))),
            |_, _, v| values.push(v)
        ));
        assert_eq!(values, (1..=24).collect::<Vec<_>>());
    }
    #[test]
    fn writes_and_rebinding_invalidate() {
        let mut m = Reuse::default();
        let e = Epoch::default();
        let s = (2, 3, true);
        for changed in [
            Epoch { indirect: 1, ..e },
            Epoch { writes: 2, ..e },
            Epoch { frame: 3, ..e },
            Epoch { seq: 4, ..e },
            Epoch { opened: 1, ..e },
            Epoch { part: 2, ..e },
            Epoch { live: 2, ..e },
            Epoch { list: 2, ..e },
            Epoch {
                refresh: (1, 0),
                ..e
            },
        ] {
            m.reset();
            m.begin(s, e);
            m.put(0, 1, input(0), 100);
            assert_eq!(m.get(0, 1, input(0)), Some(100));
            assert_eq!(
                m.get(
                    0,
                    1,
                    Input {
                        bias: true,
                        ..input(0)
                    }
                ),
                None
            );
            assert_eq!(
                m.get(
                    0,
                    1,
                    Input {
                        kind: Arg::Cbv,
                        ..input(0)
                    }
                ),
                None
            );
            m.begin((3, 4, false), e);
            assert_eq!(m.get(0, 2, input(0)), Some(100));
            m.begin(s, changed);
            assert_eq!(m.get(0, 1, input(0)), None);
        }
    }
}

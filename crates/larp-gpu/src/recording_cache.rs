// Immutable list uploads. Hits only save the copy, never skip resource readiness.
type UploadScope = (u64, u64, usize, u64);
#[derive(Default)]
struct UploadLine {
    scope: Option<UploadScope>,
    words: Vec<u32>,
    place: (usize, u64),
}
#[derive(Default)]
pub(super) struct WordCache(Vec<UploadLine>);
impl WordCache {
    pub(super) fn bucket(words: &[u32]) -> usize {
        let v = u64::from(words[0])
            ^ (u64::from(words[words.len() - 1]) << 20)
            ^ (words.len() as u64).rotate_left(41);
        (v.wrapping_mul(0x9e3779b97f4a7c15) >> 58) as usize
    }
    pub(super) fn get(&self, scope: UploadScope, words: &[u32]) -> Option<(usize, u64)> {
        let l = self.0.get(Self::bucket(words))?;
        (l.scope == Some(scope) && l.words == words).then_some(l.place)
    }
    pub(super) fn put(&mut self, scope: UploadScope, words: &[u32], place: (usize, u64)) {
        if self.0.is_empty() {
            self.0.resize_with(64, Default::default);
        }
        let line = &mut self.0[Self::bucket(words)];
        line.scope = Some(scope);
        line.words.clear();
        line.words.extend_from_slice(words);
        line.place = place;
    }
    pub(super) fn clear(&mut self) {
        for line in &mut self.0 {
            line.scope = None;
        }
    }
}

#[derive(Default)]
pub(super) struct BundleRecordCache {
    // Decoder only depends on the literal 32 bytes. No addresses or resource refs are cached.
    lines: Vec<([u64; 4], Option<crate::descriptor::DecodedRecord>)>,
}
impl BundleRecordCache {
    #[inline]
    pub(super) fn decode(&mut self, words: [u64; 4]) -> Option<crate::descriptor::DecodedRecord> {
        if words == [0; 4] {
            return None;
        }
        if self.lines.is_empty() {
            self.lines.resize(128, ([0; 4], None));
        }
        let h = words[0] ^ words[1].rotate_left(19) ^ words[2].rotate_left(37) ^ words[3];
        let line = &mut self.lines[(h.wrapping_mul(0x9e3779b97f4a7c15) >> 57) as usize];
        if line.0 != words {
            *line = (words, crate::descriptor::record_from_words(words));
        }
        line.1
    }
}

#[derive(Default, Copy, Clone)]
#[repr(C)]
struct MemoEntry {
    key: u64,
    slot: u32,
    epoch: u16,
    texture: bool,
    carried: bool,
}
const _: () = assert!(size_of::<[MemoEntry; 512]>() == 8192);
#[derive(Default)]
pub(super) struct StagedMemo {
    entries: Vec<MemoEntry>,
    pub(super) scope: Option<(u64, u64, u64, u64)>,
    epoch: u16,
}
impl StagedMemo {
    pub(super) fn sync(&mut self, scope: (u64, u64, u64, u64)) {
        if self.scope != Some(scope) {
            self.scope = Some(scope);
            self.epoch = self.epoch.wrapping_add(1);
            if self.epoch == 0 {
                self.entries.fill(MemoEntry::default());
                self.epoch = 1;
            }
        }
    }
    #[inline]
    pub(super) fn quick(
        &mut self,
        r: &crate::descriptor::Record,
    ) -> Option<crate::descriptor::stage::Quick> {
        use crate::descriptor::stage;
        // Placed/mip views can depend on additional carried words.
        let key = (u64::from(r.generation) << 32) | u64::from(r.i);
        if key == 0 || !r.plain_generation() || cfg!(feature = "diagnostics") {
            return stage::quick(r);
        }
        if self.entries.is_empty() {
            self.entries.resize(512, MemoEntry::default());
        }
        let e = &mut self.entries[(key.wrapping_mul(0x9e3779b97f4a7c15) >> 55) as usize];
        if e.key == key && e.epoch == self.epoch {
            return Some(stage::Quick {
                index: e.slot,
                texture: e.texture,
                carried: e.carried,
            });
        }
        let q = stage::quick(r)?;
        *e = MemoEntry {
            key,
            slot: q.index,
            epoch: self.epoch,
            texture: q.texture,
            carried: q.carried,
        };
        Some(q)
    }
}

#[test]
fn exact_words_and_scope_required() {
    let mut c = WordCache::default();
    let scope = (1, 2, 3, 4);
    c.put(scope, &[4, 5, 6], (7, 8));
    assert_eq!(c.get(scope, &[4, 5, 6]), Some((7, 8)));
    assert_eq!(c.get(scope, &[4, 9, 6]), None);
    for other in [(0, 2, 3, 4), (1, 0, 3, 4), (1, 2, 0, 4), (1, 2, 3, 0)] {
        assert_eq!(c.get(other, &[4, 5, 6]), None);
    }
    c.clear();
    assert_eq!(c.get(scope, &[4, 5, 6]), None);
}
#[test]
fn staged_generation_wrap_clears_old_keys() {
    let mut c = StagedMemo::default();
    c.entries.resize(
        512,
        MemoEntry {
            key: 7,
            ..Default::default()
        },
    );
    c.epoch = u16::MAX;
    c.sync((1, 2, 3, 4));
    assert_eq!(c.epoch, 1);
    assert!(c.entries.iter().all(|e| e.key == 0));
}

use super::{Built, Counts, LASTS_SHIFT, OWED, OWN_SHIFT, Own};
use crate::descriptor::{self, stage};
#[derive(Default)]
pub(super) struct TransientTableCache(Vec<Snapshot>);
#[derive(Default)]
struct Snapshot {
    scope: Option<UploadScope>,
    counts: Counts,
    layout: u64,
    seq: u64,
    records: Vec<[u64; 4]>,
    entries: Vec<u32>,
    words: Vec<u32>,
    at: Vec<u16>,
    place: (usize, u64),
}
impl TransientTableCache {
    fn index(layout: u64, records: &[[u64; 4]]) -> usize {
        let v = layout.rotate_left(32) ^ records[0][0] ^ records[0][1].rotate_left(17);
        (v.wrapping_mul(0x9e3779b97f4a7c15) >> 58) as usize
    }
    pub(super) fn clear(&mut self) {
        for s in &mut self.0 {
            s.scope = None;
        }
    }
    pub(super) fn restore(
        &self,
        b: &mut Built,
        scope: UploadScope,
        counts: Counts,
        layout: u64,
        count: u32,
        records: &[[u64; 4]],
    ) -> bool {
        let Some(s) = self.0.get(Self::index(layout, records)) else {
            return false;
        };
        let mask = !(OWED | 3 << LASTS_SHIFT | 3 << OWN_SHIFT);
        if s.scope != Some(scope)
            || s.layout != layout
            || s.counts != counts
            || s.words.len() != count as usize
            || s.records != records
            || s.entries.len() != b.entries.len()
            || s.entries
                .iter()
                .zip(&b.entries)
                .any(|(x, y)| (x ^ y) & mask != 0)
            || s.seq != stage::seq()
            || counts.moved != stage::moved()
        {
            return false;
        }
        b.entries.clone_from(&s.entries);
        b.words.clone_from(&s.words);
        b.records.clone_from(&s.records);
        b.at.clone_from(&s.at);
        b.found.clear();
        b.bytes.clear();
        (b.chunk, b.offset) = s.place;
        (b.list, b.part, b.heap, b.live) = scope;
        b.counts = counts;
        b.writes = 0;
        b.layout = layout;
        b.count = count;
        b.owe();
        b.made = true;
        true
    }
    pub(super) fn remember(&mut self, b: &Built, scope: UploadScope) {
        // Only fully resolved staged views. Never replay refused, temporary,
        // heap-fed, unready, null, or placed views and never suppress a barrier.
        if b.owed != 0
            || !b.bytes.is_empty()
            || b.chunk == 0
            || b.entries.iter().zip(&b.records).any(|(&e, &r)| {
                if Own::of(e) != Own::None || e & OWED != 0 {
                    return true;
                }
                let Some(descriptor::DecodedRecord::Staged(rec)) = descriptor::record_from_words(r)
                else {
                    return true;
                };
                !rec.plain_generation()
                    || !stage::quick(&rec)
                        .is_some_and(|q| q.index == b.words[(e & crate::tablefill::INDEX) as usize])
            })
        {
            return;
        }
        if self.0.is_empty() {
            self.0.resize_with(64, Default::default);
        }
        let s = &mut self.0[Self::index(b.layout, &b.records)];
        s.scope = Some(scope);
        s.counts = b.counts;
        s.layout = b.layout;
        s.seq = stage::seq();
        s.place = (b.chunk, b.offset);
        s.entries.clone_from(&b.entries);
        s.records.clone_from(&b.records);
        s.words.clone_from(&b.words);
        s.at.clone_from(&b.at);
    }
}

#[test]
fn transient_hits_require_records_layout_scope_and_generation() {
    let scope = (1, 2, 3, 4);
    let counts = Counts {
        moved: stage::moved(),
        ..Default::default()
    };
    let mut c = TransientTableCache::default();
    let records = [[1, 2, 3, 4]];
    c.0.resize_with(64, Default::default);
    c.0[TransientTableCache::index(5, &records)] = Snapshot {
        scope: Some(scope),
        counts,
        layout: 5,
        seq: stage::seq(),
        records: records.to_vec(),
        entries: vec![0],
        words: vec![45],
        at: vec![1],
        place: (6, 7),
    };
    let mut b = Built {
        entries: vec![0],
        ..Default::default()
    };
    assert!(!c.restore(&mut b, scope, counts, 5, 1, &[[1, 2, 3, 5]]));
    assert!(!c.restore(&mut b, (1, 0, 3, 4), counts, 5, 1, &records));
    assert!(!c.restore(&mut b, scope, counts, 4, 1, &records));
    assert!(!c.restore(
        &mut b,
        scope,
        Counts {
            buffers: 1,
            ..counts
        },
        5,
        1,
        &records
    ));
    b.entries[0] ^= 1 << crate::tablefill::CLASS_SHIFT;
    assert!(!c.restore(&mut b, scope, counts, 5, 1, &records));
    b.entries[0] = 0;
    assert!(c.restore(&mut b, scope, counts, 5, 1, &records));
    assert_eq!(b.words, [45]);
    c.clear();
    assert!(!c.restore(&mut b, scope, counts, 5, 1, &records));
}

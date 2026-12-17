//! CPU-side Corner job indexing. GPU upload and counted placement stay with Batch.
use super::JOBS;

/// A half-full open-addressed table keeps `place` allocation-free.
const HASH_SLOTS: usize = JOBS as usize * 2;

#[derive(Clone, Copy, Default, PartialEq, Eq)]
pub(super) struct Job {
    pub(super) packed: u32,
    pub(super) word: u32,
}

impl Job {
    pub(super) fn new(source: u32, word: u32, vertices: u32) -> Self {
        debug_assert!(source < 4 && vertices <= u32::MAX >> 2);
        Self {
            packed: vertices << 2 | source,
            word,
        }
    }
}

fn job_hash(job: Job) -> usize {
    let mut hash = job.word.wrapping_mul(0x9e37_79b1) ^ job.packed.wrapping_mul(0x85eb_ca6b);
    hash ^= hash >> 16;
    hash as usize & (HASH_SLOTS - 1)
}

pub(super) fn range_start(
    known: &[Job],
    prior: Option<usize>,
    len: usize,
    key: impl Fn(u32) -> Job,
) -> Option<usize> {
    let start = prior
        .filter(|&start| {
            known[start..]
                .iter()
                .take(len)
                .enumerate()
                .all(|(i, job)| *job == key(i as u32))
        })
        .unwrap_or(known.len());
    (len <= JOBS as usize - start).then_some(start)
}

pub(super) struct JobTable {
    pub(super) known: [Job; JOBS as usize],
    lookup: [u16; HASH_SLOTS],
    /// Counted batches only advance the append cursor; they never probe it.
    pub(super) len: usize,
}

impl JobTable {
    pub(super) fn new() -> Self {
        Self {
            known: [Job::default(); JOBS as usize],
            lookup: [0; HASH_SLOTS],
            len: 0,
        }
    }

    /// Return the lookup location on both hits and misses. At most half full.
    pub(super) fn probe(&self, key: Job) -> (usize, Option<usize>) {
        let mut slot = job_hash(key);
        loop {
            let entry = self.lookup[slot];
            if entry == 0 {
                return (slot, None);
            }
            let i = usize::from(entry - 1);
            if self.known[i] == key {
                return (slot, Some(i));
            }
            slot = (slot + 1) & (HASH_SLOTS - 1);
        }
    }

    pub(super) fn append(&mut self, key: Job, slot: usize) -> usize {
        let i = self.len;
        self.known[i] = key;
        self.lookup[slot] = (i + 1) as u16;
        self.len += 1;
        i
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn miss_reuses_bucket_and_collisions_find_the_correct_job() {
        let a = Job::new(0, 0, 384);
        let b = (1..)
            .map(|word| Job::new(0, word, 384))
            .find(|&job| job_hash(job) == job_hash(a))
            .unwrap();
        let mut table = JobTable::new();
        let (slot, missing) = table.probe(a);
        assert_eq!(missing, None);
        table.append(a, slot);
        let (next, missing) = table.probe(b);
        assert_ne!(next, slot);
        assert_eq!(missing, None);
        table.append(b, next);
        assert_eq!(table.probe(a), (slot, Some(0)));
        assert_eq!(table.probe(b), (next, Some(1)));

        let known = &table.known[..table.len];
        assert_eq!(
            range_start(known, Some(0), 2, |i| [a, b][i as usize]),
            Some(0)
        );
        assert_eq!(range_start(known, Some(0), 2, |_| a), Some(2));
    }
}

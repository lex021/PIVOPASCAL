//! Opt-in `LARP_SUBMIT_AHEAD=1`: offloads the title's queue submissions and
//! subsequent queue `Signal`/`Wait` calls onto a dedicated layer thread
//! (`larp-submit-ahead`), preserving strict call order while letting the
//! title's `ExecuteCommandLists` return as soon as host-side command lists are
//! detached.
//!
//! Ported from LarpCity PR #5706 (`LARP_SUBMIT_AHEAD`, GPL-3.0-or-later) and
//! adapted to VODKA's queue (`VecDeque<Held>`, `WAITING_LEN` mirror,
//! `Releaser::Queue` pass accounting).
//!
//! What runs where:
//! - On the title's thread, at `ExecuteCommandLists`: what touches the title's
//!   lists (`crate::list::detach`, `detach_parts` from the first list cut at a
//!   memory-value wait, and frame-generation's note of an upscaler dispatch).
//!   The title may reset its lists immediately once the call returns: the
//!   detached host sides (`crate::list::Detached`: its `HostList`, upload
//!   memory and draw state) are owned by the queued call, exactly as with a
//!   submission a waiting queue holds (`Held::Run`, "the title may reset the
//!   list meanwhile").
//! - On `larp-submit-ahead`, in the order of the title's calls across all
//!   queues: submission preparation and host `ExecuteCommandLists`
//!   (`crate::queue::Ahead::run`), plus any queue `Signal` or `Wait` made while
//!   queued calls are still pending.
//!
//! Drain points ([`drain`]) where the title thread waits until every call
//! queued so far has executed: `PresentX`, final queue `Release`, blocking
//! `SetEventOnCompletion` with no event handle, and a null-queue
//! `ExecuteCommandLists`. (Upstream also drains on queue `Suspend`; this tree
//! has no queue suspend method, so there is no such drain point here.)
//! Fences still signal when their flights land after the worker submits them,
//! so title fence waits remain ordered.
//!
//! Lease lifetimes are thread-independent: [`keep_small`](crate::host)'s
//! `(lease, list)` holds and `Deferred::copies_held` travel with the
//! detached lists and are kept until the flight the worker's `execute_late`
//! starts lands, whichever thread started it. `cardzones::frame()` runs on
//! the title's present after the present drain, so no detached list can race
//! it.
//!
//! Disabled automatically when `LARP_GPU_TIMING` is enabled (no late flights).
//! Logs a periodic summary line alongside the frame line ([`line`]).

use std::cell::Cell;
use std::collections::VecDeque;
use std::sync::atomic::{AtomicU64, Ordering::Relaxed, Ordering::SeqCst};
use std::sync::{Condvar, Mutex, OnceLock};
use std::time::Instant;

/// Maximum queued calls before the title thread waits for room (counted).
const MOST_QUEUED: usize = 64;

/// Whether an opt-in switch value enables the feature (`1`, `on`, `true`).
fn opted_value(v: &str) -> bool {
    let v = v.trim();
    v == "1" || v.eq_ignore_ascii_case("on") || v.eq_ignore_ascii_case("true")
}

/// Whether `LARP_SUBMIT_AHEAD=1` is active (opt-in, default off).
pub(crate) fn on() -> bool {
    static ON: OnceLock<bool> = OnceLock::new();
    *ON.get_or_init(|| {
        if !std::env::var("LARP_SUBMIT_AHEAD").is_ok_and(|v| opted_value(&v)) {
            return false;
        }
        if !crate::host::late() {
            tracing::warn!("submit ahead (LARP_SUBMIT_AHEAD): requires late submission, and LARP_GPU_TIMING is set; off");
            return false;
        }
        tracing::info!(
            "submit ahead (LARP_SUBMIT_AHEAD=1): title queue calls run in order on larp-submit-ahead; \
             ExecuteCommandLists returns once host lists are detached"
        );
        true
    })
}

/// A call queued for `larp-submit-ahead`.
enum Work {
    /// A detached title submission.
    Lists(crate::queue::Ahead),
    /// A queue `Signal` or `Wait`.
    Fence(crate::queue::AheadFence),
    #[cfg(test)]
    Call(Box<dyn FnOnce() + Send>),
}

/// Pending calls in FIFO order, plus monotonic pushed/done counters.
struct Line {
    queue: VecDeque<(Work, Option<Instant>)>,
    sleeping: bool,
    pushed: u64,
    done: u64,
    waiters: usize,
    drain_at: u64,
    full: usize,
}

const MAX_BATCH: usize = 16;

impl Line {
    fn full_limit(&self) -> bool {
        // Count work already taken by the worker, including its private batch.
        self.pushed - self.done >= MOST_QUEUED as u64
    }

    fn batch_size(&self) -> usize {
        // Never delay an existing drain behind later work. With multiple overlapping
        // drains, single-step after the first boundary until all waiters have returned.
        let boundary = self.drain_at.saturating_sub(self.done).max(1);
        let limit = if self.full > 0 { 2 } else if self.waiters != 0 { 8 } else { MAX_BATCH };
        self.queue.len().min(limit).min(boundary as usize)
    }
}

static LINE: Mutex<Line> = Mutex::new(Line { queue: VecDeque::new(), sleeping: false, pushed: 0, done: 0, waiters: 0, drain_at: u64::MAX, full: 0 });
/// Signalled when work is pushed to [`LINE`].
static GIVEN: Condvar = Condvar::new();
/// Wake producers independently of threads waiting for a completion boundary.
static SPACE: Condvar = Condvar::new();
static RAN: Condvar = Condvar::new();
/// Publish only idle/busy transitions under LINE. The worker's private batch
/// remains outstanding until every callback in it returns.
static BUSY: std::sync::atomic::AtomicBool = std::sync::atomic::AtomicBool::new(false);

thread_local! {
    /// True on the `larp-submit-ahead` worker thread.
    static WORKER: Cell<bool> = const { Cell::new(false) };
}

fn lock() -> std::sync::MutexGuard<'static, Line> {
    LINE.lock().unwrap_or_else(|e| e.into_inner())
}

/// Whether any queued calls have not yet finished running. False when off.
pub(crate) fn busy() -> bool {
    on() && BUSY.load(SeqCst)
}

/// Reason the title thread drained the worker ([`drain`]).
#[derive(Clone, Copy)]
pub(crate) enum Drain {
    Present = 0,
    Fence = 1,
    Release = 2,
    Other = 3,
}

// Per-interval telemetry counters.
const CALLS: usize = 0;
const LISTS: usize = 1;
const OTHER: usize = 2;
const TAKE_US: usize = 3;
const RUN_US: usize = 4;
const DELAY_US: usize = 5;
const DELAY_MOST_US: usize = 6;
const QUEUED_MOST: usize = 7;
const FULL: usize = 8;
const FULL_US: usize = 9;
const RUNS: usize = 10;
/// Drains that waited, and their microseconds, by [`Drain`] (2 slots each).
const DRAINS: usize = 11;
/// Runs begun more than [`LATE_US`] after enqueue.
const LATE: usize = DRAINS + 8;
const N: usize = LATE + 1;

/// Threshold (8 ms, half a 60 FPS frame) past which a queued run is counted late ([`LATE`]).
const LATE_US: u64 = 8_000;

static STATS: [AtomicU64; N] = [const { AtomicU64::new(0) }; N];

// Skip timestamps and statistics on quiet launches. The queue protocol is independent of telemetry.
fn telemetry() -> bool {
    if cfg!(feature = "quiet") {
        return false;
    }
    static ENABLED: OnceLock<bool> = OnceLock::new();
    *ENABLED.get_or_init(|| !std::env::var("LARP_LOG").is_ok_and(|v| v.trim().eq_ignore_ascii_case("off")))
}

pub(crate) fn timestamp() -> Option<Instant> {
    telemetry().then(Instant::now)
}

fn add(i: usize, n: u64) {
    if cfg!(feature = "quiet") {
        return;
    }
    STATS[i].fetch_add(n, Relaxed);
}

/// Spawns `larp-submit-ahead` once; returns false if spawning failed (calls run inline).
fn started() -> bool {
    static STARTED: OnceLock<bool> = OnceLock::new();
    *STARTED.get_or_init(|| match std::thread::Builder::new().name("larp-submit-ahead".into()).spawn(worker) {
        Ok(_) => true,
        Err(e) => {
            tracing::warn!(error = %e, "submit ahead (LARP_SUBMIT_AHEAD): failed to spawn worker thread; running inline");
            false
        }
    })
}

/// Enqueues `work` in FIFO order behind previously queued calls.
fn push(work: Work) {
    if !started() {
        run(work);
        return;
    }
    let measure = telemetry();
    let mut line = lock();
    if line.full_limit() {
        let began = measure.then(Instant::now);
        line.full += 1;
        while line.full_limit() {
            line = SPACE.wait(line).unwrap_or_else(|e| e.into_inner());
        }
        line.full -= 1;
        if let Some(began) = began {
            add(FULL, 1);
            add(FULL_US, began.elapsed().as_micros() as u64);
        }
    }
    let wake = line.sleeping && line.queue.is_empty();
    line.queue.push_back((work, measure.then(Instant::now)));
    if line.pushed == line.done { BUSY.store(true, SeqCst); }
    line.pushed += 1;
    if measure { STATS[QUEUED_MOST].fetch_max(line.queue.len() as u64, Relaxed); }
    drop(line);
    if wake { GIVEN.notify_one(); }
}

/// Enqueues a detached title submission (taken starting at `began`).
pub(crate) fn push_lists(ahead: crate::queue::Ahead, began: Option<Instant>) {
    if began.is_some() {
        add(CALLS, 1);
        add(LISTS, ahead.lists() as u64);
    }
    push(Work::Lists(ahead));
    if let Some(began) = began { add(TAKE_US, began.elapsed().as_micros() as u64); }
}

/// Enqueues a queue `Signal` or `Wait` behind pending calls ([`busy`]).
pub(crate) fn push_fence(call: crate::queue::AheadFence) {
    if telemetry() { add(OTHER, 1); }
    push(Work::Fence(call));
}

/// Waits until every call enqueued before this point has run.
/// No-op on the worker thread itself or when the switch is off.
pub(crate) fn drain(why: Drain) {
    if !busy() || WORKER.get() {
        return;
    }
    wait_all(why);
}

fn wait_all(why: Drain) {
    let began = timestamp();
    let mut line = lock();
    let target = line.pushed;
    if line.done >= target {
        return;
    }
    line.waiters += 1;
    line.drain_at = line.drain_at.min(target);
    while line.done < target {
        line = RAN.wait(line).unwrap_or_else(|e| e.into_inner());
    }
    line.waiters -= 1;
    if line.waiters == 0 { line.drain_at = u64::MAX; }
    drop(line);
    if let Some(began) = began {
        add(DRAINS + 2 * why as usize, 1);
        add(DRAINS + 2 * why as usize + 1, began.elapsed().as_micros() as u64);
    }
}

fn run(work: Work) {
    match work {
        Work::Lists(ahead) => ahead.run(),
        Work::Fence(call) => call.run(),
        #[cfg(test)]
        Work::Call(call) => call(),
    }
}

#[inline]
fn run_one(work: Work, at: Option<Instant>) {
    let began = at.map(|at| {
        let now = Instant::now();
        let delay = now.duration_since(at).as_micros() as u64;
        add(RUNS, 1);
        add(DELAY_US, delay);
        STATS[DELAY_MOST_US].fetch_max(delay, Relaxed);
        if delay > LATE_US { add(LATE, 1); }
        now
    });
    if std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| run(work))).is_err() {
        // Mirror the title-thread FFI boundary where unwinding is impossible.
        tracing::error!("submit ahead (LARP_SUBMIT_AHEAD): a queued title call panicked on larp-submit-ahead; aborting");
        std::process::abort();
    }
    if let Some(began) = began { add(RUN_US, began.elapsed().as_micros() as u64); }
}

/// Worker loop for `larp-submit-ahead`: executes queued calls in strict FIFO order.
fn worker() {
    WORKER.set(true);
    crate::host::frame_thread();
    // Match the title's submit thread priority so queued submissions are not delayed behind bulk workers.
    // SAFETY: GetCurrentThread returns a valid pseudo-handle for this thread.
    unsafe {
        use windows::Win32::System::Threading::*;
        let _ = SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    }
    let mut batch = VecDeque::with_capacity(MOST_QUEUED);
    let mut line = lock();
    let spare = MOST_QUEUED.saturating_sub(line.queue.len());
    line.queue.reserve(spare);
    loop {
        // Publish completion and take the next item under one lock. Never run callbacks locked.
        while line.queue.is_empty() {
            line.sleeping = true;
            line = GIVEN.wait(line).unwrap_or_else(|e| e.into_inner());
            line.sleeping = false;
        }
        let n = if line.queue.len() == 1 {
            let Some((work, at)) = line.queue.pop_front() else { continue };
            drop(line);
            run_one(work, at);
            1
        } else {
            let n = line.batch_size();
            if n == line.queue.len() {
                std::mem::swap(&mut batch, &mut line.queue);
            } else {
                batch.extend(line.queue.drain(..n));
            }
            drop(line);
            while let Some((work, at)) = batch.pop_front() {
                run_one(work, at);
            }
            n
        };
        line = lock();
        line.done += n as u64;
        if line.done == line.pushed { BUSY.store(false, SeqCst); }
        if line.full != 0 { SPACE.notify_all(); }
        if line.waiters != 0 && line.done >= line.drain_at {
            if line.waiters == 1 { RAN.notify_one(); } else { RAN.notify_all(); }
        }
    }
}

/// Logs per-frame `LARP_SUBMIT_AHEAD` telemetry alongside the periodic frame line.
pub(crate) fn line(frames: f64) {
    if !on() || !telemetry() || frames <= 0.0 {
        return;
    }
    let s: [u64; N] = std::array::from_fn(|i| STATS[i].swap(0, Relaxed));
    let per = |v: u64| v as f64 / frames;
    let ms = |us: u64| us as f64 / 1e3 / frames;
    let runs = s[RUNS].max(1);
    let drain = |d: Drain| (per(s[DRAINS + 2 * d as usize]), ms(s[DRAINS + 2 * d as usize + 1]));
    let (present, fence, release, other) =
        (drain(Drain::Present), drain(Drain::Fence), drain(Drain::Release), drain(Drain::Other));
    tracing::info!(
        "submit ahead (LARP_SUBMIT_AHEAD), a frame over {frames:.0} frames: {:.1} title submissions ({:.1} lists) \
         and {:.1} signals and waits behind them; on the title's threads {:.3} ms taking the lists, {:.3} ms waiting \
         at present ({:.1}), {:.3} at a fence ({:.1}), {:.3} at queue release ({:.1}), {:.3} elsewhere ({:.1}), \
         {:.3} for room in a full line ({:.1}); on larp-submit-ahead {:.3} ms running them, begun {:.3} ms after \
         enqueue on average and {:.3} at most, {} runs over 8 ms late; at most {} calls waiting",
        per(s[CALLS]),
        per(s[LISTS]),
        per(s[OTHER]),
        ms(s[TAKE_US]),
        present.1,
        present.0,
        fence.1,
        fence.0,
        release.1,
        release.0,
        other.1,
        other.0,
        ms(s[FULL_US]),
        per(s[FULL]),
        ms(s[RUN_US]),
        s[DELAY_US] as f64 / 1e3 / runs as f64,
        s[DELAY_MOST_US] as f64 / 1e3,
        s[LATE],
        s[QUEUED_MOST],
    );
}

#[cfg(test)]
mod tests {
    use super::{Drain, Work, opted_value, push, wait_all};
    use std::sync::{Arc, Mutex};

    #[test]
    fn opt_in_parsing_accepts_expected_values() {
        assert!(opted_value("1"));
        assert!(opted_value(" 1 "));
        assert!(opted_value("on"));
        assert!(opted_value("ON"));
        assert!(opted_value("true"));
        assert!(!opted_value("0"));
        assert!(!opted_value("off"));
        assert!(!opted_value("false"));
        assert!(!opted_value(""));
        assert!(!opted_value("2"));
    }

    /// Calls run in strict FIFO order even past a full line, and `wait_all` waits for completion.
    #[test]
    fn calls_run_in_order_and_a_drain_waits_for_them() {
        let seen = Arc::new(Mutex::new(Vec::new()));
        for i in 0..200u32 {
            let seen = Arc::clone(&seen);
            push(Work::Call(Box::new(move || {
                if i % 50 == 0 {
                    std::thread::sleep(std::time::Duration::from_millis(2));
                }
                seen.lock().unwrap().push(i);
            })));
        }
        wait_all(Drain::Other);
        assert_eq!(*seen.lock().unwrap(), (0..200).collect::<Vec<_>>());
    }

    #[test]
    fn private_batch_counts_towards_limit_and_stops_at_drain() {
        let mut line = super::Line {
            queue: (0..super::MAX_BATCH+4).map(|_| (Work::Call(Box::new(|| {})), None)).collect(),
            pushed: 64, done: 0, waiters: 0, sleeping: false, drain_at: u64::MAX, full: 0,
        };
        assert!(line.full_limit());
        assert_eq!(line.batch_size(), super::MAX_BATCH);
        line.drain_at = 3;
        assert_eq!(line.batch_size(), 3);
        line.full = 1;
        assert_eq!(line.batch_size(), 2);
        line.done = 3;
        assert_eq!(line.batch_size(), 1);
        assert!(!line.full_limit());
    }

    #[test]
    fn in_flight_batch_is_busy_until_worker_returns() {
        let (entered, started) = std::sync::mpsc::channel();
        let (resume, gate) = std::sync::mpsc::channel();
        push(Work::Call(Box::new(move || {
            entered.send(()).unwrap();
            gate.recv_timeout(std::time::Duration::from_secs(5)).unwrap();
        })));
        started.recv_timeout(std::time::Duration::from_secs(5)).unwrap();
        assert!(super::BUSY.load(super::SeqCst));
        resume.send(()).unwrap();
        wait_all(Drain::Present);
        let line = super::lock();
        assert_eq!(super::BUSY.load(super::SeqCst), line.done != line.pushed);
    }

    #[test]
    fn producers_keep_local_order_across_drains_and_idle_wakeups() {
        let producers: Vec<_> = (0..4).map(|_| std::thread::spawn(|| {
            let seen = Arc::new(Mutex::new(Vec::new()));
            for round in 0..64 {
                for step in 0..80 {
                    let out = Arc::clone(&seen);
                    push(Work::Call(Box::new(move || {
                        out.lock().unwrap().push(round * 80 + step);
                    })));
                }
                wait_all(Drain::Fence);
                assert_eq!(seen.lock().unwrap().len(), (round + 1) * 80);
                std::thread::yield_now();
            }
            assert!(seen.lock().unwrap().iter().copied().eq(0..64 * 80));
        })).collect();
        for producer in producers { producer.join().unwrap(); }
    }
}

//! Optional full timestamp export. Formatting and disk I/O run off the queue thread.
use super::{HostList, OnceLock, Sum, TARGET_SEPARATOR};
use std::{
    collections::HashMap,
    io::{self, Write},
    path::PathBuf,
    sync::mpsc,
};

#[derive(Default, Clone, Copy)]
pub(super) struct Calls {
    path: &'static str,
    count: u64,
    indirect: u64,
    capacity: u64,
}
impl Calls {
    fn merge(&mut self, rhs: Self) {
        if self.path.is_empty() {
            self.path = rhs.path;
        } else if !rhs.path.is_empty() && self.path != rhs.path {
            self.path = "mixed";
        }
        self.count += rhs.count;
        self.indirect += rhs.indirect;
        self.capacity += rhs.capacity;
    }
}
fn directory() -> Option<&'static PathBuf> {
    static DIR: OnceLock<Option<PathBuf>> = OnceLock::new();
    DIR.get_or_init(|| {
        std::env::var_os("LARP_CARD_CSV")
            .filter(|p| !p.is_empty())
            .map(PathBuf::from)
    })
    .as_ref()
}
#[inline]
pub(crate) fn command(list: &HostList, path: &'static str, indirect: Option<u32>) {
    if !super::times() || directory().is_none() {
        return;
    }
    let mut m = list.zones.marks();
    if let Some(mark) = m.marks.last_mut() {
        mark.calls.merge(Calls {
            path,
            count: 1,
            indirect: indirect.is_some() as u64,
            capacity: indirect.unwrap_or(0) as u64,
        });
    }
}
#[derive(Default, Clone, Copy)]
struct Stats {
    time: Sum,
    calls: Calls,
}
impl Stats {
    fn add(&mut self, other: Self) {
        self.time.stretches += other.time.stretches;
        self.time.ticks += other.time.ticks;
        self.time.longest = self.time.longest.max(other.time.longest);
        self.calls.merge(other.calls);
    }
}
#[derive(Default)]
pub(super) struct Detail(HashMap<(&'static str, &'static str), HashMap<String, Stats>>);
impl Detail {
    pub(super) fn record(&mut self, mark: &super::Mark, ticks: u64) {
        if directory().is_none() {
            return;
        }
        let group = self
            .0
            .entry((mark.scope.unwrap_or(""), mark.calls.path))
            .or_default();
        let s = match group.get_mut(mark.name.as_ref()) {
            Some(s) => s,
            None => group.entry(mark.name.to_string()).or_default(),
        };
        s.time.stretches += 1;
        s.time.ticks += ticks;
        s.time.longest = s.time.longest.max(ticks);
        s.calls.merge(mark.calls);
    }
}
struct Snapshot {
    detail: Detail,
    id: u64,
    frames: u64,
    hz: u64,
    queue: usize,
    missed: u64,
    gaps: Sum,
}
pub(super) fn send(
    detail: Detail,
    id: u64,
    frames: u64,
    hz: u64,
    queue: usize,
    missed: u64,
    gaps: Sum,
) {
    let Some(dir) = directory() else { return };
    static TX: OnceLock<mpsc::SyncSender<Snapshot>> = OnceLock::new();
    let tx = TX.get_or_init(|| {
        let (tx, rx) = mpsc::sync_channel::<Snapshot>(8);
        if let Err(e) = std::thread::Builder::new()
            .name("gpu-csv".into())
            .spawn(move || {
                for snapshot in rx {
                    if let Err(e) = snapshot.write(dir) {
                        tracing::warn!(%e,"GPU profile CSV failed");
                    }
                }
            })
        {
            tracing::warn!(%e,"GPU CSV worker unavailable");
        }
        tx
    });
    if tx
        .try_send(Snapshot {
            detail,
            id,
            frames,
            hz,
            queue,
            missed,
            gaps,
        })
        .is_err()
    {
        tracing::warn!(
            id,
            queue,
            "GPU CSV queue full or disconnected; snapshot lost"
        );
    }
}
fn text(s: &str) -> String {
    format!("\"{}\"", s.replace('"', "\"\"").replace(['\r', '\n'], " "))
}
fn family(s: &str) -> &'static str {
    let t = s.to_ascii_lowercase();
    for (label, keys) in [
        ("upscale", &["upscal", "fsr ", "dlss", "helix"][..]),
        ("temporal GI", &["34fb51b8a0312e82"]),
        ("temporal resolve", &["temporalresolve"]),
        ("final gather", &["finalgather", "2dc364df5d3278b8", "940c2635dc1312f4"]),
        ("mesh culling", &["batchcull", "meshletcull"]),
        ("material masks", &["materialmask"]),
        ("ray march", &["raymarch"]),
        ("decals", &["decal"]),
        ("shadow", &["shadow", "cascade"]),
        ("reflection", &["reflect", "raymiss", "06bb6e728c7c99bf"]),
        ("water", &["water", "ocean", "underwater"]),
        (
            "vegetation",
            &["grass", "foliage", "vegetation", "treeleaf"],
        ),
        (
            "lighting",
            &["irradiance", "light", "ambient", "screenprobe", "radiance"],
        ),
        (
            "gather",
            &[
                "gather_classified",
                "776d835da5ffa646",
                "87df99711607dd60",
                "8bbcbda6008eaa37",
            ],
        ),
        (
            "post",
            &["tonemap", "bloom", "depthoffield", "motionblur", "postfx"],
        ),
        ("corner args", &["corner argument"]),
        ("depth", &["depth only"]),
        ("geometry MRT", &["6 targets and depth"]),
    ] {
        if keys.iter().any(|k| t.contains(k)) {
            return label;
        }
    }
    if s.starts_with("draws") {
        "other graphics"
    } else if t.contains("compute ") || s == "dispatches" {
        "other compute"
    } else if s == super::COPIES {
        "copies"
    } else {
        "other"
    }
}
fn stage_hashes(name: &str) -> Vec<String> {
    let mut out = Vec::new();
    let mut last = "";
    for w in name
        .split(TARGET_SEPARATOR)
        .next()
        .unwrap_or("")
        .split_whitespace()
    {
        let w = w.trim_matches(['[', ']', ',', ':']);
        if matches!(
            last,
            "mesh"
                | "vertex"
                | "pixel"
                | "compute"
                | "geometry"
                | "hull"
                | "domain"
                | "amplification"
        ) && w.len() == 16
            && w.bytes().all(|b| b.is_ascii_hexdigit())
        {
            let k = format!("{last} {w}");
            if !out.contains(&k) {
                out.push(k);
            }
        }
        last = w;
    }
    out
}
fn route(path: &'static str, name: &str) -> &'static str {
    if !matches!(path, "mesh-proxy" | "mesh-direct" | "corner") {
        return path;
    }
    static PAIRS: OnceLock<Vec<(String, String)>> = OnceLock::new();
    let pairs = PAIRS.get_or_init(|| {
        std::env::var_os("LARP_PROFILE_HYBRID")
            .and_then(|p| std::fs::read_to_string(p).ok())
            .unwrap_or_default()
            .lines()
            .filter_map(|line| {
                let mut w = line.split_whitespace();
                let (m, p) = (w.next()?, w.next()?);
                if m.len() != 16 || p.len() != 16 {
                    return None;
                }
                Some((format!("mesh {m}"), format!("pixel {p}")))
            })
            .collect()
    });
    if pairs
        .iter()
        .any(|(m, p)| name.contains(m) && name.contains(p))
    {
        if path == "corner" { "corner-manifest" } else { "hybrid-manifest" }
    } else {
        path
    }
}
impl Snapshot {
    fn write(&self, dir: &std::path::Path) -> io::Result<()> {
        std::fs::create_dir_all(dir)?;
        let base = format!("{}-{:06}-q{}", std::process::id(), self.id, self.queue);
        let temp = dir.join(format!("{base}.tmp"));
        let mut f = io::BufWriter::new(std::fs::File::create(&temp)?);
        writeln!(
            f,
            "window,queue,frames,missed_marks_all_queues,kind,rank,group,path,phase,program,ms_frame,queue_pct,spans,calls,indirect_calls,max_records_sum,mean_span_ms,max_span_ms"
        )?;
        let mut passes = Vec::new();
        let mut groups = HashMap::<&str, Stats>::new();
        let mut shaders = HashMap::<String, Stats>::new();
        let mut total = 0u64;
        for (&(phase, path), map) in &self.detail.0 {
            for (name, &s) in map {
                total += s.time.ticks;
                let group = family(name);
                groups.entry(group).or_default().add(s);
                for k in stage_hashes(name) {
                    shaders.entry(k).or_default().add(s);
                }
                passes.push((s, group, route(path, name), phase, name.as_str()));
            }
        }
        let ms = |t: u64| t as f64 * 1000.0 / self.hz as f64;
        let mut emit =
            |kind: &str, rank: usize, s: Stats, g: &str, path: &str, phase: &str, name: &str| {
                let t = s.time;
                let c = s.calls;
                writeln!(
                    f,
                    "{},{},{},{},{},{},{},{},{},{},{:.7},{:.5},{},{},{},{},{:.7},{:.7}",
                    self.id,
                    self.queue,
                    self.frames,
                    self.missed,
                    kind,
                    rank,
                    text(g),
                    text(path),
                    text(phase),
                    text(name),
                    ms(t.ticks) / self.frames as f64,
                    if kind == "gap" {
                        0.0
                    } else {
                        100.0 * t.ticks as f64 / total.max(1) as f64
                    },
                    t.stretches,
                    c.count,
                    c.indirect,
                    c.capacity,
                    ms(t.ticks) / t.stretches.max(1) as f64,
                    ms(t.longest)
                )
            };
        passes.sort_unstable_by_key(|r| std::cmp::Reverse(r.0.time.ticks));
        for (i, (s, g, p, phase, n)) in passes.into_iter().enumerate() {
            emit("pass", i + 1, s, g, p, phase, n)?;
        }
        let mut groups: Vec<_> = groups.into_iter().collect();
        groups.sort_unstable_by_key(|r| std::cmp::Reverse(r.1.time.ticks));
        for (i, (g, s)) in groups.into_iter().enumerate() {
            emit("group", i + 1, s, g, "", "", "")?;
        }
        let mut shaders: Vec<_> = shaders.into_iter().collect();
        shaders.sort_unstable_by_key(|r| std::cmp::Reverse(r.1.time.ticks));
        for (i, (n, s)) in shaders.into_iter().enumerate() {
            emit("shader_inclusive", i + 1, s, "", "", "", &n)?;
        }
        emit(
            "gap",
            1,
            Stats {
                time: self.gaps,
                ..Default::default()
            },
            "between lists",
            "",
            "",
            "",
        )?;
        f.flush()?;
        drop(f);
        std::fs::rename(temp, dir.join(format!("{base}.csv")))
    }
}
#[test]
fn export_rows() {
    let mut d = Detail::default();
    let c = Calls {
        path: "corner",
        count: 2,
        indirect: 1,
        capacity: 16,
    };
    let mark=super::Mark{calls:c,scope:Some("test"),name:"draws: mesh 1234567890abcdef + pixel fedcba0987654321 | target draws 1280x720, 6 targets and depth".into()};
    assert_eq!(stage_hashes(&mark.name).len(), 2);
    d.0.entry(("test", "corner")).or_default().insert(
        mark.name.to_string(),
        Stats {
            time: Sum {
                ticks: 120,
                stretches: 2,
                longest: 80,
            },
            calls: c,
        },
    );
    let path = std::env::temp_dir().join(format!("larp-export-{}", std::process::id()));
    Snapshot {
        detail: d,
        id: 1,
        frames: 2,
        hz: 1000,
        queue: 0,
        missed: 0,
        gaps: Sum::default(),
    }
    .write(&path)
    .unwrap();
    let file = path.join(format!("{}-000001-q0.csv", std::process::id()));
    let data = std::fs::read_to_string(&file).unwrap();
    assert_eq!(data.lines().count(), 6);
    assert!(data.contains("60.0000000,100.00000,2,2,1,16,60.0000000,80.0000000"));
    std::fs::remove_file(file).unwrap();
}

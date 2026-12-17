// Optional Corner-only lowering for two specific Pascal DXIL pairs.
// v10 (CS + VS) always stays untouched. Reject unrecognized dataflow.
use regex::Regex;
use std::fmt::Write;

pub fn lower(ms: &str, ps: &str, ll: &str) -> Option<String> {
    match (ms, ps) {
        ("fe37198b455e52685de6f20cff26f913", "f73c5ed2bffc9f7cc252e45f29443b37") => {
            // The ballot chooses between walking a single cell and walking
            // different cells in lockstep. Each VS invocation owns one cell.
            // Use the shader's own single-cell list traversal (same 256 cap).
            if !ll.contains("%2038 = icmp eq i32 %2031, %2026")
                || !ll.contains("br i1 %2052, label %2207, label %2055")
                || !ll.contains("%2203 = icmp uge i32 %2202, 256")
                || !ll.contains("%2257 = icmp eq i32 %2254, %2253")
            {
                return None;
            }
            let mut out = String::new();
            for line in ll.lines() {
                let v = line.trim();
                if v.starts_with(
                    "%2031 = call i32 @dx.op.waveReadLaneFirst.i32(i32 118, i32 %2026)",
                ) {
                    writeln!(out, "  %2031 = add i32 %2026, 0").ok()?;
                } else if v.starts_with("%2046 = call %dx.types.fouri32 @dx.op.waveActiveBallot(") {
                    // A singleton ballot of (cell != first_cell) is empty.
                    writeln!(out, "  %2046 = add i32 0, 0").ok()?;
                } else if v.starts_with("%2047 = extractvalue %dx.types.fouri32 %2046, 0") {
                    writeln!(out, "  %2047 = add i32 %2046, 0").ok()?;
                } else if v.starts_with("%2048 = extractvalue %dx.types.fouri32 %2046, 1") {
                    writeln!(out, "  %2048 = add i32 %2046, 0").ok()?;
                } else if v.starts_with(
                    "%2254 = call i32 @dx.op.waveActiveOp.i32(i32 119, i32 %2253, i8 2, i8 1)",
                ) {
                    writeln!(out, "  %2254 = add i32 %2253, 0").ok()?;
                } else if !v.starts_with("declare ")
                    || !(v.contains("@dx.op.waveActiveBallot")
                        || v.contains("@dx.op.waveActiveOp."))
                {
                    writeln!(out, "{line}").ok()?;
                }
            }
            Some(out)
        }
        ("db43e2068eeff61f7f21187d9bfed0e9", "e1452e5b87e3c15ee0717505055510d8") => quad(ll),
        _ => None,
    }
}

fn quad(ll: &str) -> Option<String> {
    let lines: Vec<_> = ll.lines().collect();
    let at = |s: &str| lines.iter().position(|l| l.trim().starts_with(s));
    let entry = at("; <label>:173 ")?;
    let first = at("%1206 = and i32 %13, -4")?;
    let second = at("%1946 = call i32 @dx.op.quadReadLaneAt")?;
    if !(entry < first && first < second)
        || at("%23 = add i32 %22, %13")? >= entry
        || at("%172 = icmp ugt i32 %152, %166")? >= entry
        || at("%1945 = select i1 %1936, i32 1065353216, i32 0")? + 1 != second
        || lines[entry..second]
            .iter()
            .any(|l| l.contains("call void ") || l.contains("atomic") || l.contains(" store "))
    {
        return None;
    }
    let read = Regex::new(
        r"^  (%\d+) = call i32 @dx\.op\.quadReadLaneAt\.i32\(i32 122, i32 %(\d+), i32 ([0-3])\)",
    )
    .ok()?;
    if lines.iter().filter(|l| read.is_match(l)).count() != 140 {
        return None;
    }
    let replace_read = |l: &str| -> String {
        if let Some(c) = read.captures(l) {
            format!("  {} = add i32 %q{}.{}, 0", &c[1], &c[3], &c[2])
        } else {
            l.to_string()
        }
    };
    let token = Regex::new(r"%(\d+)\b").ok()?;
    let mut out = String::new();
    for (i, &l) in lines.iter().enumerate() {
        if l.contains("declare i32 @dx.op.quadReadLaneAt") {
            continue;
        }
        if l.trim().starts_with("br i1 %172, label %173, label %4819") {
            writeln!(out, "  br i1 %172, label %q0.start, label %4819").ok()?;
            continue;
        }
        // Re-evaluate the read-only producer subgraph for the four original
        // lanes. Cross-lane reads of the second mask need the first stage
        // of all four lanes before any mask can be calculated.
        if i == entry {
            for q in 0..4 {
                writeln!(
                    out,
                    "q{q}.start:
  %q{q}.base = and i32 %13, -4
  %q{q}.lane = or i32 %q{q}.base, {q}
  %q{q}.idx = add i32 %22, %q{q}.lane
  %q{q}.row = lshr i32 %q{q}.idx, %149
  %q{q}.active = icmp ugt i32 %152, %q{q}.row
  %q{q}.13 = select i1 %q{q}.active, i32 %q{q}.lane, i32 %13
  %q{q}.23 = add i32 %22, %q{q}.13
  %q{q}.166 = lshr i32 %q{q}.23, %149
  %q{q}.171 = and i32 %q{q}.23, %170
  br label %q{q}.173"
                )
                .ok()?;
                for &line in &lines[entry..first] {
                    if let Some(label) = line.strip_prefix("; <label>:") {
                        writeln!(out, "q{q}.{}:", label.split_whitespace().next()?).ok()?;
                    } else {
                        let text = token.replace_all(line, |c: &regex::Captures| {
                            let id = c[1].parse::<usize>().unwrap();
                            if matches!(id, 13 | 23 | 166 | 171 | 173..=1205) {
                                format!("%q{q}.{id}")
                            } else {
                                c[0].to_owned()
                            }
                        });
                        writeln!(out, "{text}").ok()?;
                    }
                }
                if q < 3 {
                    writeln!(out, "  br label %q{}.start", q + 1).ok()?;
                }
            }
            for q in 0..4 {
                for &line in &lines[first..second] {
                    let text = token
                        .replace_all(&replace_read(line), |c: &regex::Captures| {
                            let id = c[1].parse::<usize>().unwrap();
                            if matches!(id, 13 | 23 | 166 | 171 | 173..=1945) {
                                format!("%q{q}.{id}")
                            } else {
                                c[0].to_owned()
                            }
                        })
                        .into_owned();
                    writeln!(out, "{text}").ok()?;
                }
            }
            writeln!(out, "  br label %173").ok()?;
        }
        writeln!(out, "{}", replace_read(l)).ok()?;
    }
    Some(out)
}

// Index-only slice of a Corner VS. Never remove work from the attribute pass.
pub fn slice(a: Vec<String>) -> Vec<String> {
    let pure = |s: &str| {
        if s.contains("volatile") || s.contains("atomic") { return false; }
        if let Some((_, op)) = s.split_once("@dx.op.") {
            return matches!(op.split(['.', '(']).next().unwrap_or(""),
                "annotateHandle" | "createHandleFromHeap" | "createHandleFromBinding" |
                "createHandle" | "unary" | "binary" | "tertiary" | "dot2" | "dot3" | "dot4" |
                "legacyF16ToF32" | "legacyF32ToF16" | "rawBufferLoad" | "bufferLoad" |
                "cbufferLoadLegacy" | "textureLoad" | "sampleLevel" | "textureGather" |
                "getDimensions" | "isSpecialFloat" | "quaternary" | "makeDouble" | "splitDouble");
        }
        !s.contains("call ") && !s.contains("invoke ") && !s.contains("fence ")
    };
    for l in &a {
        let s = l.split(';').next().unwrap().trim();
        if s.is_empty() || s.ends_with(':') || s.starts_with("br ") {continue}
        if s.starts_with("store ") && s.contains("i32* %emu.p") {continue}
        if !s.starts_with('%') || !s.contains(" = ") || !pure(s) {return a}
    }
    // A block with no path to a store cannot contribute to primitive indices.
    // Keep its label as a branch target. No retained phi can use a removed edge.
    let mut labels = Vec::new();
    let mut owner = Vec::new();
    let mut pred = std::collections::HashMap::<&str,Vec<&str>>::new();
    let mut pending = Vec::new();
    for l in &a {
        let s = l.split(';').next().unwrap().trim();
        if let Some(name) = s.strip_suffix(':') { labels.push(name); }
        let Some(&block) = labels.last() else { return a };
        owner.push(block);
        if s.starts_with("store ") {pending.push(block);}
        if s.starts_with("br ") {
            for b in s.split("label %").skip(1) {
                let target = b.split(',').next().unwrap().trim();
                pred.entry(target).or_default().push(block);
            }
        }
    }
    let mut active = std::collections::HashSet::new();
    while let Some(b) = pending.pop() {
        if active.insert(b) {
            if let Some(ps) = pred.get(b) {pending.extend(ps.iter().copied());}
        }
    }
    let mut defs = std::collections::HashMap::new();
    let mut work = Vec::new();
    let mut live = vec![false; a.len()];
    for (i,l) in a.iter().enumerate() {
        let s = l.trim();
        if !active.contains(owner[i]) {continue}
        if let Some((id,_)) = s.split_once(" = ") { defs.insert(id,i); }
        else {work.push(i);}
    }
    while let Some(i) = work.pop() {
        if live[i] {continue}
        live[i]=true;
        for token in a[i].split(|c: char| !c.is_ascii_alphanumeric() && !"%._$-".contains(c)) {
            if let Some(&j) = defs.get(token) {work.push(j);}
        }
    }
    let mut out = Vec::new();
    for (i,l) in a.iter().enumerate() {
        if live[i] {out.push(l.clone());}
        else if l.trim().ends_with(':') {
            out.push(l.clone());
            out.push("  br label %emu.mid".to_string());
        }
    }
    out
}

#[cfg(test)]
mod tests {
    use super::slice;
    fn run(s: &str) -> String {
        slice(s.lines().map(String::from).collect()).join("\n")
    }

    #[test]
    fn keeps_phi_sources_and_both_edges() {
        let ir = "a.0:
  %dead = add i32 1, 2
  %c = icmp eq i32 %emu.p, 1
  br i1 %c, label %a.1, label %a.2
a.1:
  %x = add i32 %emu.p, 7
  br label %a.2
a.2:
  %v = phi i32 [ %x, %a.1 ], [ 0, %a.0 ]
  store i32 %v, i32* %emu.pi1, align 4
  br label %emu.mid";
        assert_eq!(run(ir),ir.replace("  %dead = add i32 1, 2\n",""));
    }

    #[test]
    fn skips_tail_without_a_store() {
        let ir = "a.0:
  store i32 2, i32* %emu.pnp, align 4
  br label %a.1
a.1:
  %v = add i32 2, 1
  br label %emu.mid";
        assert_eq!(run(ir),ir.replace("  %v = add i32 2, 1\n",""));
    }

    #[test]
    fn rejects_unknown_side_effects() {
        for op in ["call void @unknown()", "%x = call i32 @dx.op.atomicBinOp.i32()", "store i32 7, i32* %other"] {
            let ir = format!("a.0:\n  %dead = add i32 1, 2\n  {op}\n  br label %emu.mid");
            assert_eq!(run(&ir),ir);
        }
    }
}

//! Coalesce only the private wave64 handshakes emitted by exchange_halves.
//! Each exchange in a run uses disjoint LDS. A run starts and ends with
//! the original synchronization at block, memory and capacity boundaries.

use super::{Module, Op, Rmw, Term, V, for_each_operand, opt, successors};

const SLOTS: usize = 8;

// Only the two cascaded shadow shaders and the classified lighting kernels.
// No mesh producers, cull passes, pixel shaders, or third-party replacements.
pub(super) fn lighting(hash: u64) -> bool {
    matches!(hash,
        0x922e1d0ee1e19a85 | 0xbe6ce5d849d51127 |
        0x8bbcbda6008eaa37 | 0x915ed81ea580a276 | 0x776d835da5ffa646 | 0x87df99711607dd60 |
        0x0184869d6e47e5fa | 0x037ba4fa5aecbf89 | 0x0a4eca09cad151c0 | 0x26cf79a814c4a7c8 |
        0x2862e80ae0bfbd1f | 0x481d8caa494c661c | 0x5d31643ffcd84085 | 0x756fa3f4e4b4e935 |
        0x7c1419b5888b6d38 | 0x84eafa50504bc9ef | 0x85f8e9aba7fde2a6 | 0x8a7b68076089f7a8 |
        0x90f66a7ce8cd6085 | 0x9c6637ef8c1f1d96 | 0xa76402b7158613cf | 0xb3077d23eaff71b8 |
        0xb4939788e50c1ed7 | 0xbc6ca78d5425c179 | 0xc33149466b5352ed | 0xc7feccae4e01e454 |
        0xce30cb330ef34306 | 0xdb18772fff8e2c62 | 0xdd1a1a8167ae636e | 0xdf3aef23e6df0b24 |
        0xe5008781a83e9e6d | 0xede59e0c382bd4d9 | 0x919bafe017d59512)
}

#[derive(Clone, Copy, Default)]
enum Event {
    #[default]
    Other,
    Store(u8),
    Publish,
    Complete(u8),
}

#[derive(Default)]
struct Lighting {
    next: u32,
    mask: u8,
    events: Vec<(u32, Event)>,
    ticket: Option<(V, V, V, V, V)>,
}

#[derive(Default)]
pub(crate) struct Batch {
    stride: u32,
    delta: u32,
    block: usize,
    slot: usize,
    first: usize,
    publish: usize,
    end: usize,
    join: bool,
    reads: Vec<V>,
    light: Option<Box<Lighting>>,
}

impl Batch {
    pub(crate) fn reserve(&mut self, slot: u32, threads: u32, words: &mut u32) {
        let stride = 2 * threads.div_ceil(64);
        let extra = stride * (SLOTS as u32 - 1);
        // Keep all title LDS and the translator's counters at their original offsets.
        // Never push a group beyond the D3D12 compute shared memory limit.
        if stride == 0 || *words < slot.saturating_add(stride) || *words > 8192 - extra {
            return;
        }
        self.stride = stride;
        self.delta = *words - slot;
        *words += extra;
        if threads.is_multiple_of(64) && *words <= 8192 - stride
            && lighting(crate::emit::by_hash::current_hash())
            && std::env::var("LARP_LIGHT_WAVES").as_deref() != Ok("0")
        {
            // Leave pair zero exclusively to readlane. The rotating scratch
            // ring starts beyond all console LDS, counters and other users.
            *words += stride;
            self.light = Some(Box::default());
        }
    }

    pub(crate) fn begin(&mut self, m: &Module, block: usize, mine: V) -> u32 {
        if self.stride == 0 {
            return 0;
        }
        let body = &m.blocks[block].body;
        let mut next = self.block == block && self.end != 0 && self.end <= body.len()
            && self.slot + 1 < SLOTS;
        let mut independent = !self.reads.contains(&mine);
        if next {
            for &id in &body[self.end..] {
                let op = &m.insts[id as usize].op;
                // A memory access, atomic or foreign synchronization always ends
                // the run. Wave instructions stay in program order in this block.
                let safe = match op {
                    Op::Bin(..) | Op::Cast(..) | Op::Cmp(..) | Op::Select(..)
                    | Op::Extract(..) | Op::Gep(..) => true,
                    Op::Call(f, _) => matches!(opt::effect(&m.funcs[*f as usize]),
                        opt::Effect::Pure | opt::Effect::Lanes),
                    _ => false,
                };
                if !safe {
                    next = false;
                    break;
                }
                if independent {
                    for_each_operand(op, |v| independent &= !self.reads.contains(&v));
                }
            }
        }
        self.block = block;
        self.join = next && independent;
        if !self.join {
            self.reads.clear();
        }
        if next {
            self.slot += 1;
        } else {
            self.slot = 0;
            self.end = 0;
        }
        if let Some(light) = &mut self.light {
            let slot = light.next;
            light.next = (slot + 1) % SLOTS as u32;
            if !self.join {
                light.mask = 0;
            }
            light.mask |= 1 << slot;
            return self.delta + self.stride * slot;
        }
        if !next { 0 } else { self.delta + self.stride * (self.slot as u32 - 1) }
    }

    pub(crate) fn stored(&mut self, m: &Module, block: usize) {
        if self.stride != 0 {
            self.publish = m.blocks[block].body.len();
        }
    }

    pub(crate) fn end(&mut self, m: &mut Module, block: usize, lo: V, hi: V) {
        if self.stride == 0 {
            return;
        }
        let body = &mut m.blocks[block].body;
        let publish = body[self.publish];
        if let Some(light) = &mut self.light {
            let slot = (light.next + SLOTS as u32 - 1) % SLOTS as u32;
            light.events.push((body[self.publish - 1], Event::Store(1 << slot)));
            light.events.push((publish, Event::Publish));
            light.events.push((*body.last().unwrap(), Event::Complete(light.mask)));
        }
        let mut next_first = self.publish;
        if self.slot != 0 {
            next_first -= 1;
            // Different scratch slots allow the next store to precede the
            // previous read-completion fence. Its publish fence covers both.
            body.remove(self.end - 1);
            if self.join {
                // S0 B R0 S1 B R1 B -> S0 S1 B R0 R1 B. Only the two loads
                // of each exchange move. No use of them can cross their defs.
                let first = self.first;
                let stop = body.len() - 3; // the new loads and final fence
                let mut out = first;
                for i in first + 1..stop {
                    if !self.reads.contains(&V::Inst(body[i])) {
                        if body[i] == publish { next_first = out; }
                        body[out] = body[i];
                        out += 1;
                    }
                }
                for &v in &self.reads {
                    let V::Inst(id) = v else { unreachable!() };
                    body[out] = id;
                    out += 1;
                }
                debug_assert_eq!(out + 1, stop);
                body.remove(out);
            }
        }
        self.first = next_first;
        self.end = body.len();
        self.reads.extend([lo, hi]);
    }

    pub(crate) fn full_ballot(&self, m: &Module, mine: V) -> bool {
        if self.light.is_none() { return false; }
        let V::Inst(extract) = mine else { return false };
        let Op::Extract(V::Inst(ballot), 0) = m.insts[extract as usize].op else { return false };
        let Op::Call(f, args) = &m.insts[ballot as usize].op else { return false };
        m.funcs[*f as usize].name == "dx.op.waveActiveBallot"
            && args.len() == 2 && m.int_k(args[1]) == Some((1, 1))
    }

    pub(crate) fn leader(&mut self, first: V, old: V, base: V, width: V, zero: V) {
        if let Some(light) = &mut self.light {
            light.ticket = Some((first, old, base, width, zero));
        }
    }

    pub(crate) fn finish(&mut self, m: &mut Module, entry: usize) {
        let Some(light) = self.light.take() else { return };
        let mut events = vec![Event::Other; m.insts.len()];
        for (i, event) in light.events {
            events[i as usize] = event;
        }
        retire_private_fences(m, &events);
        m.share_light_lane(entry);
        if let Some((first, V::Inst(old), V::Inst(base), width, zero)) = light.ticket {
            elect_leader(m, entry, first, old, base, width, zero);
        }
    }
}

// Each private exchange publishes with a full group barrier before any
// consumer reads. Only its trailing read-completion fence is optional.
// Follow *every* successor until the next publication, including back edges.
// Reusing even one live slot earlier means the fence must stay. No title
// barrier or publication is a candidate, even if adjacent to a private one.
fn retire_private_fences(m: &mut Module, events: &[Event]) {
    let mut visited = vec![0usize; m.blocks.len()];
    let mut stack = Vec::new();
    let mut remove = vec![false; events.len()];
    for (b, block) in m.blocks.iter().enumerate() {
        'fence: for (pos, &id) in block.body.iter().enumerate() {
            let Event::Complete(mask) = events[id as usize] else { continue };
            let stamp = id as usize + 1;
            stack.clear();
            stack.push((b, pos + 1));
            'path: while let Some((bb, start)) = stack.pop() {
                let part = &m.blocks[bb];
                for &op in &part.body[start..] {
                    match events[op as usize] {
                        Event::Store(bits) if bits & mask != 0 => continue 'fence,
                        Event::Publish => continue 'path,
                        _ => {}
                    }
                }
                for &next in successors(part.term).iter() {
                    if visited[next] != stamp {
                        visited[next] = stamp;
                        stack.push((next, 0));
                    }
                }
            }
            remove[id as usize] = true;
        }
    }
    for block in &mut m.blocks {
        block.body.retain(|&id| !remove[id as usize]);
    }
}

// The translator's own entry counter allocates one 32-thread range per
// physical wave. Only lane zero increments it and only its return value is
// broadcast. Avoid issuing 31 additional contended atomic adds of zero.
// Split after lowering so entry-block insertions and predecessor phis are final.
fn elect_leader(m: &mut Module, entry: usize, first: V, old: u32, base: u32, width: V, zero: V) {
    let body = &m.blocks[entry].body;
    let Some(pos) = body.iter().position(|&i| i == old) else { return };
    if body.get(pos + 1) != Some(&base) { return; }
    let Op::AtomicRmw(Rmw::Add, ptr, V::Inst(sel)) = m.insts[old as usize].op else { return };
    if !matches!(m.insts[sel as usize].op, Op::Select(c, x, y) if (c,x,y)==(first,width,zero)) {
        return;
    }
    let Op::Call(f, args) = &m.insts[base as usize].op else { return };
    if m.funcs[*f as usize].name != "dx.op.waveReadLaneFirst.i32"
        || args.len() != 2 || args[1] != V::Inst(old) { return; }
    let leader = m.new_block();
    let join = m.new_block();
    let tail = m.blocks[entry].body.split_off(pos + 1);
    m.blocks[entry].body.pop();
    m.blocks[leader].body.push(old);
    m.insts[old as usize].op = Op::AtomicRmw(Rmw::Add, ptr, width);
    m.blocks[join].body = tail;
    let term = m.blocks[entry].term.take();
    m.blocks[join].term = term;
    for &dest in successors(term).iter() {
        for &id in &m.blocks[dest].phis {
            if let Op::Phi(edges) = &mut m.insts[id as usize].op {
                for (_, pred) in edges {
                    if *pred == entry { *pred = join; }
                }
            }
        }
    }
    m.terminate(entry, Term::CondBr(first, leader, join));
    m.terminate(leader, Term::Br(join));
    let result = m.phi(join, m.type_of(width));
    m.set_phi(result, vec![(zero, entry), (V::Inst(old), leader)]);
    if let Op::Call(_, args) = &mut m.insts[base as usize].op { args[1] = result; }
}

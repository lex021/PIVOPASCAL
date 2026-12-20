//! The fallbacks for hosts without mesh shaders or barycentrics (GTX 10):
//! mesh programs lowered as compute plus [`mesh_vs`], and pixel programs
//! that read the barycentrics stand-ins a geometry stage writes
//! ([`bary_gs`], [`rect_bary_gs`]), after pull request 2581 by qhukz13.

use super::container::{self, Psv, SigElement};
use super::*;
use crate::native::{ComputeIo, MeshIo, PsInput, ResourceType, RootParam, StageIo, Usage, UsedResource, VsOutput};

const S_ENDPGM: u32 = 0xBF81_0000;
/// `SPI_PS_INPUT_ADDR` bits: PERSP_CENTER, LINEAR_CENTER.
const PERSP_CENTER: u32 = 1 << 1;
const LINEAR_CENTER: u32 = 1 << 5;
/// Primitive export bits: a triangle (0, 1, 2), its edge flags, culled.
const TRIANGLE: u32 = 1 << 10 | 2 << 20;
const EDGE_FLAGS: u32 = 1 << 9 | 1 << 19 | 1 << 29;
const CULL: u32 = 1 << 31;

fn element(name: &str, kind: u8, row: u32) -> SigElement {
    SigElement {
        name: name.into(),
        index: 0,
        kind,
        comp: 9,
        interp: 0,
        row: Some(row),
        col: 0,
        cols: 4,
        usage: 0,
        half: false,
    }
}

fn validator() -> Option<validator::Validator> {
    #[cfg(windows)]
    {
        validator::Validator::load(validator::Validator::default_path().as_deref()).ok()
    }
    #[cfg(not(windows))]
    None
}

fn validate(label: &str, dxil: &[u8]) {
    if let Some(mut v) = validator() {
        v.validate(&mut dxil.to_vec()).unwrap_or_else(|e| panic!("{label}: {e}"));
    }
}

/// Pixel inputs for [`lower::place_fallback_inputs`]: the title's in
/// `rows`, one weights element read, a console barycentrics element
/// nothing read, and `vertex` float vertex values.
fn stand_in_inputs(rows: &[u32], vertex: u32) -> Vec<SigElement> {
    let element = |name: &str, index, kind, interp, row, cols| SigElement {
        name: name.into(),
        index,
        kind,
        comp: 9,
        interp,
        row,
        col: 0,
        cols,
        usage: 0,
        half: false,
    };
    let mut inputs: Vec<SigElement> = rows.iter().map(|&row| element("TEXCOORD", row, 0, 2, Some(row), 4)).collect();
    inputs.push(element(BARY_INPUT, 0, 0, 2, None, 3));
    inputs.push(element("SV_Barycentrics", 0, 28, 4, Some(40), 3));
    for n in 0..vertex {
        let index = vertex_index(1, n / 4, (n % 4) as u8);
        inputs.push(element(VERTEX_INPUT, index, 0, 1, None, 1));
    }
    inputs
}

/// The stand-ins take the registers the title's inputs leave free, lowest
/// first, and an unread weights element the fourth column of the weights
/// row; past 32 rows the program is refused.
#[test]
fn stand_ins_fill_free_registers_first() {
    use lower::place_fallback_inputs as place;
    // Rows 2 to 4 are free: the weights, then five vertex values.
    let mut inputs = stand_in_inputs(&[0, 1, 5], 5);
    place(&mut inputs).unwrap();
    let at = |name: &str, index| {
        let e = inputs.iter().find(|e| e.name == name && e.index == index).unwrap();
        (e.row.unwrap(), e.col, e.cols, e.interp)
    };
    assert_eq!(at(BARY_INPUT, 0), (2, 0, 3, 2));
    assert_eq!(at(BARY_INPUT, 2), (2, 3, 1, 2), "unread, beside the weights read");
    let vertex: Vec<_> = inputs
        .iter()
        .filter(|e| e.name == VERTEX_INPUT)
        .map(|e| (e.row.unwrap(), e.col))
        .collect();
    assert_eq!(vertex, [(3, 0), (3, 1), (3, 2), (3, 3), (4, 0)]);
    assert!(inputs.iter().all(|e| e.kind != 28));
    // Thirty rows of the title's, the weights and four vertex values: 32.
    let rows: Vec<u32> = (0..30).collect();
    let mut inputs = stand_in_inputs(&rows, 4);
    place(&mut inputs).unwrap();
    assert!(inputs.iter().all(|e| e.row.is_some_and(|r| r < 32)), "{inputs:?}");
    // One vertex value more needs a 33rd.
    let mut inputs = stand_in_inputs(&rows, 5);
    assert!(place(&mut inputs).is_err());
}

/// A system value moved out of the stand-ins' way takes the lowest free
/// register, below the highest one in use where one is free.
#[test]
fn moved_outputs_take_the_lowest_free_register() {
    let mut busy = vec![0, 1, 3, 31];
    assert_eq!(lowest_free_row(&mut busy), Some(2));
    assert_eq!(lowest_free_row(&mut busy), Some(4));
    let mut full: Vec<u32> = (0..32).collect();
    assert_eq!(lowest_free_row(&mut full), None);
}

/// A mesh program's outputs out of register order keep each element beside
/// its byte offset: the layout's parts list them in the order the offsets
/// were made, the order the pass-through vertex shader pairs them in.
#[test]
fn mesh_out_parts_keep_their_elements_beside_their_offsets() {
    let el = |name: &str, kind: u8, row: u32, cols: u8| SigElement {
        name: name.into(),
        index: 0,
        kind,
        comp: 9,
        interp: if kind == 0 { 2 } else { 0 },
        row: Some(row),
        col: 0,
        cols,
        usage: (1 << cols) - 1,
        half: false,
    };
    let outputs = [el("TEXCOORD", 0, 2, 2), el("SV_Position", 3, 0, 4), el("COLOR", 0, 1, 3)];
    let prims = [el("PRIMDATA", 0, 4, 1), el("PRIMFLAGS", 0, 3, 2)];
    let layout = MeshOut::new(3, 1, &outputs, &prims);
    assert_eq!(layout.vertex_at, [0, 8, 24]);
    assert_eq!(layout.primitive_at, [4, 8]);
    assert_eq!(layout.primitive_stride, 16);
    assert_eq!(layout.group_bytes(), 3 * 36 + 16);
    let names = |part: &[u8]| signature(part).unwrap().into_iter().map(|e| e.name).collect::<Vec<_>>();
    assert_eq!(names(&layout.osg1), ["TEXCOORD", "SV_Position", "COLOR"]);
    assert_eq!(names(&layout.psg1), ["PRIMDATA", "PRIMFLAGS"]);
    assert!(layout.groups_cap() >= 1);
}

/// A mesh program of one wave: lane n's vertex at (n & 1, n & 2) scaled by
/// `reach`, and the primitive export `prim` from every lane.
fn triangle_mesh(prim: u32) -> Result<HostShader, ShaderError> {
    triangle_mesh_with(prim, false)
}

/// [`triangle_mesh`]; with `data`, each primitive also has the float2 output PRIMDATA.
fn triangle_mesh_with(prim: u32, data: bool) -> Result<HostShader, ShaderError> {
    let reach = 2.0f32;
    let [x, y] = [reach.to_bits(), (reach / 2.0).to_bits()];
    let mut words = vec![
        0xD765_0001u32, // v_mbcnt_lo_u32_b32 v1, -1, 0
        0x0001_00C1,
        0x3604_0281, // v_and_b32 v2, 1, v1
        0x3606_0282, // v_and_b32 v3, 2, v1
        0x7E04_0D02, // v_cvt_f32_u32 v2, v2
        0x7E06_0D03, // v_cvt_f32_u32 v3, v3
        0x1008_04FF, // v_mul_f32 v4, reach, v2
        x,
        0x0608_08F3, // v_add_f32 v4, -1.0, v4
        0x100A_06FF, // v_mul_f32 v5, reach / 2, v3
        y,
        0x060A_0AF3, // v_add_f32 v5, -1.0, v5
        0x7E0C_02F0, // v_mov_b32 v6, 0.5
        0x7E0E_02F2, // v_mov_b32 v7, 1.0
        0x7E12_02FF, // v_mov_b32 v9, prim
        prim,
        0xF800_0941, // exp prim v9, off, off, off done
        0x0000_0009,
        0xF800_08CF, // exp pos0 v4, v5, v6, v7 done
        0x0706_0504,
    ];
    if data {
        words.extend([0xF800_0203, 0x0000_0504]); // exp param0 v4, v5, off, off
    }
    words.push(S_ENDPGM);
    let native = NativeProgram {
        stage: HwStage::Ms,
        wave64: false,
        vgprs: 10,
        layout: vec![],
        used: vec![],
        io: StageIo::Ms(MeshIo {
            // (`param` bit 7: of the primitive)
            outputs: data.then_some(VsOutput { usage: Usage::Generic, row: 0, param: 0x80, fp16: false, pack2: false }).into_iter().collect(),
            clip_cntl: 0,
            threads: 32,
            max_vertices: 32,
            max_primitives: 32,
            topology: 2,
            lds_bytes: 0,
        }),
        code: words.iter().flat_map(|w| w.to_le_bytes()).collect(),
    };
    let mut position = element("SV_Position", 3, 0);
    position.usage = 0xF;
    let osg1 = container::signature(&[position], false);
    let psg1 = container::signature(&[primitive_data()], false);
    let parts: [(&[u8; 4], &[u8]); 2] = [(b"OSG1", &osg1), (b"PSG1", &psg1)];
    let bytes = container::build(&parts[..1 + usize::from(data)]);
    let c = Container::parse(&bytes)?;
    let p = crate::spill::build(&native)?;
    translate_structured(&c, &native, &p)
}

/// The float2 output of each primitive of [`triangle_mesh_with`].
fn primitive_data() -> SigElement {
    SigElement { cols: 2, usage: 3, ..element("PRIMDATA", 0, 0) }
}

/// `cs`'s pass-through vertex shader as a translated shader (what the GPU
/// crate binds for it).
fn mesh_vs_shader(cs: &HostShader, ps: Option<&[u8]>) -> HostShader {
    let dxil = mesh_vs(cs.mesh_out.as_ref().unwrap(), ps).unwrap();
    HostShader {
        stage: HwStage::Vs,
        dxil,
        user_data: vec![],
        samplers: vec![],
        static_samplers: vec![],
        root_cbvs: vec![],
        root_srvs: vec![SLOT_MESH_IN],
        root_uavs: vec![],
        root_indexed_views: vec![],
        mesh_out: None,
        ..cs.clone()
    }
}

/// On a host without mesh shaders a mesh program translates as compute: no
/// output signatures, the root UAV [`SLOT_MESH_OUT`], and the layout of its
/// outputs (one position, 16 bytes a vertex; three packed indices, 4 bytes a
/// primitive). dxil.dll, where there is one, takes the module and its
/// pass-through vertex shader.
#[test]
fn a_mesh_program_translates_as_compute_without_mesh_shaders() {
    lower::TEST_MESH_COMPUTE.set(Some(true));
    for prim in [TRIANGLE, TRIANGLE | EDGE_FLAGS, TRIANGLE | EDGE_FLAGS | CULL] {
        let cs = triangle_mesh(prim).unwrap_or_else(|e| panic!("{prim:#x}: {e}"));
        let layout = cs.mesh_out.as_ref().unwrap_or_else(|| panic!("{prim:#x}: no layout"));
        assert_eq!(
            (layout.max_vertices, layout.max_primitives, layout.vertex_stride, layout.primitive_stride),
            (32, 32, 16, 4),
            "{prim:#x}"
        );
        assert_eq!(&layout.vertex_at[..], &[0][..], "{prim:#x}");
        let position = signature(&layout.osg1).unwrap();
        assert_eq!(position.len(), 1, "{prim:#x}");
        assert_eq!((position[0].kind, position[0].cols), (3, 4), "{prim:#x}");
        assert!(cs.root_uavs.contains(&SLOT_MESH_OUT), "{prim:#x}: {:?}", cs.root_uavs);
        let c = Container::parse(&cs.dxil).unwrap();
        let outputs = c.part(FourCC::OSG1).map(|p| signature(p.data).unwrap());
        assert!(outputs.as_ref().is_none_or(|o| o.is_empty()), "{prim:#x}: {outputs:?}");
        assert!(c.part(FourCC::PSG1).is_none(), "{prim:#x}");
        validate(&format!("{prim:#x}"), &cs.dxil);
    }
    let cs = triangle_mesh(TRIANGLE).unwrap();
    let vs = mesh_vs_shader(&cs, None);
    let c = Container::parse(&vs.dxil).unwrap();
    let inputs = signature(c.part(FourCC::ISG1).unwrap().data).unwrap();
    assert_eq!(inputs.iter().map(|e| (e.kind, e.comp)).collect::<Vec<_>>(), [(1, 5), (2, 5)]);
    let outputs = signature(c.part(FourCC::OSG1).unwrap().data).unwrap();
    assert_eq!(outputs.iter().map(|e| (e.kind, e.row, e.cols)).collect::<Vec<_>>(), [(3, Some(0), 4)]);
    validate("mesh_vs", &vs.dxil);
    // The same program on a host with mesh shaders stays one.
    lower::TEST_MESH_COMPUTE.set(Some(false));
    let ms = triangle_mesh(TRIANGLE).unwrap();
    assert_eq!(ms.mesh_out, None);
    assert!(!ms.root_uavs.contains(&SLOT_MESH_OUT));
    lower::TEST_MESH_COMPUTE.set(None);
}

/// What calls return in lane `lane` of group `group` of a compute program, or for vertex `lane` of instance `group` of a
/// vertex shader, every load giving `packed` ([`super::bitcode::Module::calls`]).
fn known(lane: u32, group: u32, packed: u32) -> impl Fn(&str, &[Option<u32>]) -> Option<u32> {
    move |name, args| match name {
        "flattenedThreadIdInGroup.i32" => Some(lane),
        "groupId.i32" => Some(group),
        "loadInput.i32" => Some(if args[1]? == 0 { lane } else { group }),
        "rawBufferLoad.f32" => Some(packed),
        "binary.i32" if args[0] == Some(40) => Some(args[1]?.min(args[2]?)), // UMin
        "tertiary.i32" if matches!(args[0], Some(48 | 49)) => Some(args[1]?.wrapping_mul(args[2]?).wrapping_add(args[3]?)), // IMad, UMad
        "tertiary.i32" if args[0] == Some(52) => Some(args[3]? >> args[2]? & ((1 << args[1]?) - 1)), // Ubfe
        _ => None,
    }
}

/// The bytes the calls of `dx.op.<name>` of the shader finished last name, lowest first, each once.
fn places(name: &str, known: &dyn Fn(&str, &[Option<u32>]) -> Option<u32>) -> Vec<u32> {
    let module = shader::FINISHED.take().expect("a finished shader");
    let mut at: Vec<u32> = module.calls(name, known).iter().map(|c| c[2].unwrap_or_else(|| panic!("{name} {c:?}: no place"))).collect();
    shader::FINISHED.set(Some(module));
    at.sort();
    at.dedup();
    at
}

/// A mesh program run as compute keeps each dword of its vertices in a column of its own: the lanes of a wave, side by
/// side, store side by side. (A vertex after the other, each lane stored to a line of memory of its own, far slower on a
/// GTX 1080.) The vertex shader that draws them reads the same places.
#[test]
fn a_mesh_program_as_compute_keeps_each_dword_of_its_vertices_in_a_column() {
    // After the header, for each group: 32 vertices of a position, 32 primitives of an index word.
    let slot = |group: u32| 256 + group * (32 * 16 + 32 * 4);
    let columns = |group: u32, vertex: u32| [0, 128, 256, 384].map(|column| slot(group) + column + 4 * vertex);
    lower::TEST_MESH_COMPUTE.set(Some(true));
    let cs = triangle_mesh(TRIANGLE);
    lower::TEST_MESH_COMPUTE.set(None);
    let cs = cs.unwrap();
    for (group, lane) in [(0, 0), (0, 1), (0, 31), (5, 7)] {
        let [x, y, z, w] = columns(group, lane);
        let stored = places("rawBufferStore.i32", &known(lane, group, 0));
        assert_eq!(stored, [x, y, z, w, slot(group) + 512 + 4 * lane], "lane {lane} of group {group}");
    }
    mesh_vs_shader(&cs, None);
    // Every corner of primitive 9 of group 5, whose vertices are 3, 17 and 30.
    for (corner, vertex) in [(0, 3), (1, 17), (2, 30)] {
        let [x, y, z, w] = columns(5, vertex);
        let read = places("rawBufferLoad.f32", &known(3 * 9 + corner, 5, 3 | 17 << 10 | 30 << 20));
        assert_eq!(read, [x, y, z, w, slot(5) + 512 + 4 * 9], "corner {corner}");
    }
}

/// What a mesh program run as compute gives each primitive lies as its vertices do: a column for each dword, past the one
/// of the index words.
#[test]
fn linked_depth_omits_unused_columns_and_keeps_index_and_position() {
    lower::TEST_MESH_COMPUTE.set(Some(true));
    let full = triangle_mesh_with(TRIANGLE, true).unwrap();
    let layout = full.mesh_out.as_ref().unwrap();
    let full_stores = places("rawBufferStore.i32", &known(9, 2, 0));
    let (vs, reads) = mesh_vs_linked(layout, None).unwrap();
    validate("linked depth vertex", &vs);
    assert!(reads.saves_stores(layout));
    assert!(reads.keeps(true, 0));
    assert!(!reads.keeps(true, 4));
    assert!(!reads.keeps(true, 8));
    for at in [0, 4, 8, 12] { assert!(reads.keeps(false, at)); }
    let lean = lower::with_mesh_reads(reads, || triangle_mesh_with(TRIANGLE, true)).unwrap();
    let lean_stores = places("rawBufferStore.i32", &known(9, 2, 0));
    validate("linked depth compute", &lean.dxil);
    assert_eq!(lean.mesh_out, full.mesh_out);
    assert_eq!(lean_stores, full_stores[..full_stores.len() - 2]);
    let ps = container::build(&[(b"ISG1", &container::signature(&[SigElement { row: Some(1), ..primitive_data() }], false))]);
    let (_, shaded) = mesh_vs_linked(layout, Some(&ps)).unwrap();
    assert!(shaded.keeps(true, 4) && shaded.keeps(true, 8));
    assert!(!shaded.saves_stores(layout));
    let restored = triangle_mesh_with(TRIANGLE, true).unwrap();
    lower::TEST_MESH_COMPUTE.set(None);
    assert_eq!(restored.dxil, full.dxil);
}

#[test]
fn per_primitive_outputs_lie_in_columns_past_the_index_words() {
    let slot = |group: u32| 256 + group * (32 * 16 + 32 * 12);
    let columns = |group: u32, primitive: u32| [512, 640, 768].map(|column| slot(group) + column + 4 * primitive);
    lower::TEST_MESH_COMPUTE.set(Some(true));
    let cs = triangle_mesh_with(TRIANGLE, true);
    lower::TEST_MESH_COMPUTE.set(None);
    let cs = cs.unwrap();
    validate("a mesh program with per-primitive data", &cs.dxil);
    let stored = places("rawBufferStore.i32", &known(9, 2, 0));
    assert_eq!(stored[stored.len() - 3..], columns(2, 9));
    // A pixel shader that reads the data, from register 1.
    let ps = container::build(&[(b"ISG1", &container::signature(&[SigElement { row: Some(1), ..primitive_data() }], false))]);
    let vs = mesh_vs_shader(&cs, Some(&ps));
    validate("its vertex shader", &vs.dxil);
    validate("guarded primitive data", &mesh_vs_fast(cs.mesh_out.as_ref().unwrap(), Some(&ps)).unwrap());
    let read = places("rawBufferLoad.f32", &known(3 * 9 + 1, 2, 3 | 17 << 10 | 30 << 20));
    assert_eq!(read[read.len() - 3..], columns(2, 9));
}

/// The values of the triangle's other vertices, for a pixel shader that weighs them itself, come from those vertices'
/// places in the columns.
#[test]
fn mesh_vs_reads_the_other_vertices_from_their_columns() {
    let slot = 256 + 5 * (32 * 16 + 32 * 4);
    let layout = MeshOut::new(32, 32, &[vs_output("SV_Position", 3, 0)], &[]);
    // The third column of the position of the triangle's second vertex, and the first of its third one's.
    let input = |index, row| SigElement { index, row: Some(row), cols: 1, usage: 1, ..element(VERTEX_INPUT, 0, 0) };
    let inputs = [input(vertex_index(1, 0, 2), 1), input(vertex_index(2, 0, 0), 2)];
    let ps = container::build(&[(b"ISG1", &container::signature(&inputs, false))]);
    validate("mesh_vs with other vertices", &mesh_vs(&layout, Some(&ps)).unwrap());
    let read = places("rawBufferLoad.f32", &known(3 * 9, 5, 3 | 17 << 10 | 30 << 20));
    let own = [0, 128, 256, 384].map(|column| slot + column + 4 * 3);
    let mut want = [&own[..], &[slot + 256 + 4 * 17, slot + 4 * 30, slot + 512 + 4 * 9]].concat();
    want.sort();
    assert_eq!(read, want);
}

#[test]
fn indexed_mesh_passes_are_separate_from_full_compute() {
    use lower::{TEST_MESH_COMPUTE, MeshPass, with_mesh_pass};
    let previous = TEST_MESH_COMPUTE.replace(Some(true));
    for prim in [TRIANGLE, TRIANGLE | EDGE_FLAGS, TRIANGLE | CULL] {
        let vs = with_mesh_pass(MeshPass::Vertex, || triangle_mesh(prim)).unwrap();
        assert!(vs.mesh_out.is_none() && vs.root_uavs.is_empty());
        let c = Container::parse(&vs.dxil).unwrap();
        let inputs = signature(c.part(FourCC::ISG1).unwrap().data).unwrap();
        assert!(inputs.iter().any(|i| i.kind == 1));
        validate("hybrid vertex", &vs.dxil);
        let cs = with_mesh_pass(MeshPass::Indices, || triangle_mesh(prim)).unwrap();
        let m = cs.mesh_out.as_ref().unwrap();
        assert_eq!((m.vertex_stride, m.primitive_stride, m.group_bytes()), (0, 12, 384));
        assert!(cs.root_uavs.contains(&SLOT_MESH_OUT));
        validate("hybrid indices", &cs.dxil);
        // (an index buffer: one triangle after the other, not columns)
        assert_eq!(places("rawBufferStore.i32", &known(7, 5, 0)), [256 + 5 * 384 + 7 * 12]);
        for pass in [MeshPass::SingleWrite, MeshPass::DepthIndices(32 << 20)] {
            let alternative = with_mesh_pass(pass, || triangle_mesh(prim)).unwrap();
            assert_eq!(alternative.mesh_out.as_ref(), Some(m));
            assert_eq!(alternative.root_uavs, cs.root_uavs);
            validate("hybrid index producer", &alternative.dxil);
            if prim == TRIANGLE {
                let module = shader::FINISHED.take().unwrap();
                let known = known(7, 5, 0);
                assert_eq!(module.calls("rawBufferStore.i32", &known).len(), 1);
                if matches!(pass, MeshPass::DepthIndices(_)) {
                    assert_eq!(module.calls("wavePrefixOp", &known).len(), 1);
                    assert_eq!(module.calls("waveAllOp", &known).len(), 1);
                }
                shader::FINISHED.set(Some(module));
            }
        }
        let full = triangle_mesh(prim).unwrap().mesh_out.unwrap();
        let once = with_mesh_pass(MeshPass::FullSingle, || triangle_mesh(prim)).unwrap();
        assert_eq!(once.mesh_out.as_ref(), Some(&full));
        validate("mesh single store", &once.dxil);
        assert_eq!((full.vertex_stride, full.primitive_stride), (16, 4));
    }
    TEST_MESH_COMPUTE.set(previous);
}

/// Whether `dxil` declares the function `name`: the characters of a name are 6-bit VBR
/// operands of one record, at any bit of the stream.
fn declares(dxil: &[u8], name: &str) -> bool {
    let mut want = Vec::new();
    for b in name.bytes() {
        let mut v = u32::from(b);
        while v >= 32 {
            want.extend((0..6).map(|k| (v & 31 | 32) >> k & 1 != 0));
            v >>= 5;
        }
        want.extend((0..6).map(|k| v >> k & 1 != 0));
    }
    let bits: Vec<bool> = dxil.iter().flat_map(|b| (0..8).map(move |k| b >> k & 1 != 0)).collect();
    bits.windows(want.len()).any(|w| w == want)
}

/// The title draws a mesh twice, for its depth and for its colours, with `DepthFunc = EQUAL`
/// the second time: both programs have to reach the same position to the last bit. A mesh
/// shader's output says which arithmetic that is (`Shader::finish`); as compute the position is
/// stored like the rest, so no product and sum of the program may become one operation.
/// (Otherwise the EQUAL depth test drops pixels: flickering black spots.)
#[test]
fn a_mesh_program_as_compute_keeps_its_arithmetic_exact() {
    const FMAD: &str = "dx.op.tertiary.f32";
    assert_ne!(shader_opt() & FAST_FP, 0, "the test needs the fast arithmetic on");
    // What the fast arithmetic does to a product and a sum nothing protects.
    let [e0, e1] = exp_mrt0(2);
    let mad = [0x1006_0100u32, v_add_f32(2, 3, 1), e0, e1, S_ENDPGM]; // v3 = v0 * v0; v2 = v3 + v1
    let control = pixel_without_barycentrics(&mad, PERSP_CENTER).unwrap();
    assert!(declares(&control.dxil, FMAD), "the control is not contracted: the test sees nothing");
    for compute in [false, true] {
        lower::TEST_MESH_COMPUTE.set(Some(compute));
        let mesh = triangle_mesh(TRIANGLE);
        lower::TEST_MESH_COMPUTE.set(None);
        let mesh = mesh.unwrap();
        assert_eq!(mesh.mesh_out.is_some(), compute);
        assert!(declares(&mesh.dxil, if compute { "dx.op.rawBufferStore.i32" } else { "dx.op.storeVertexOutput.f32" }));
        assert!(!declares(&mesh.dxil, FMAD), "as compute: {compute}: the position is contracted");
    }
}

/// `exp mrt0, v<r>, v<r>, v<r>, v<r> done vm`.
fn exp_mrt0(r: u32) -> [u32; 2] {
    [0xF800_180F, r * 0x0101_0101]
}

/// VOP2 `v_add_f32 v<dst>, v<a>, v<b>`.
fn v_add_f32(dst: u32, a: u32, b: u32) -> u32 {
    3 << 25 | dst << 17 | b << 9 | (256 + a)
}

/// Translates a pixel program with the input VGPRs `input_addr` enables
/// and one float4 TEXCOORD0 attribute (attr 0, row 0).
fn pixel(words: &[u32], input_addr: u32) -> Result<HostShader, ShaderError> {
    pixel_with(words, input_addr, vec![], vec![])
}

/// [`pixel`], with the root parameters `layout` and the descriptors `used` of them.
fn pixel_with(words: &[u32], input_addr: u32, layout: Vec<RootParam>, used: Vec<UsedResource>) -> Result<HostShader, ShaderError> {
    let native = NativeProgram {
        stage: HwStage::Ps,
        wave64: false,
        vgprs: 8,
        layout,
        used,
        io: StageIo::Ps {
            inputs: vec![PsInput {
                usage: Usage::Generic,
                row: 0,
                mask: 0b1111,
                attr: 0,
                flat: false,
                fp16: false,
                pack2: false,
                row2: 0,
            }],
            input_addr,
            db_shader_control: 0,
            cb_shader_mask: 0,
            patches: vec![],
        },
        code: words.iter().flat_map(|w| w.to_le_bytes()).collect(),
    };
    let mut target = element("SV_Target", 16, 0);
    target.usage = 15;
    let isg1 = container::signature(&[element("TEXCOORD", 0, 0)], true);
    let osg1 = container::signature(&[target], false);
    let bytes = container::build(&[(b"ISG1", &isg1), (b"OSG1", &osg1)]);
    let c = Container::parse(&bytes).unwrap();
    let p = crate::spill::build(&native)?;
    translate_structured(&c, &native, &p)
}

/// A table of one constant view, whose place is user dword 0, and a root constant, user dword 2.
fn table_of_constants() -> (Vec<RootParam>, Vec<UsedResource>) {
    let table =
        RootParam { root: RootType::Table, table_offset_dwords: 0, sgprs: 1, base_register: 0, user_data: 0, slot: 1 };
    let constant = RootParam { root: RootType::Constants, user_data: 2, slot: 0, ..table };
    let used = UsedResource {
        kind: ResourceType::Cbv,
        root: RootType::Table,
        table_offset_dwords: 0,
        lower_bound: 0,
        stride: 0,
        dwords: 4,
        user_data: 0,
        slot: 1,
    };
    (vec![constant, table], vec![used])
}

/// `s_mov_b32 s1, 0; s_load_dwordx4 s[8:11], s[0:1], 0`, then `s_buffer_load_dwordx4 s[12:15], s[8:11]` at byte
/// `offset`, plus s2 with `computed`, into v0 to v3.
fn reads_constants(offset: u32, computed: bool) -> Vec<u32> {
    let soffset = if computed { 2 } else { 125 };
    let mut words = vec![0xBE81_0380, 0xF408_0200, 125 << 25, 0xF428_0304, soffset << 25 | offset];
    words.extend((0..4).map(|k| 0x7E00_0200 | k << 17 | (12 + k))); // v_mov_b32 v<k>, s<12 + k>
    words
}

/// The raw or structured loads of the shader finished last as (row or byte, byte in the row, mask), and the heap slots
/// of its handles, where the list's word is `word` and user dword 2 is `computed`.
#[allow(clippy::type_complexity)]
fn constant_loads(word: u32, computed: u32) -> (Vec<(Option<u32>, Option<u32>, Option<u32>)>, Vec<Option<u32>>) {
    let known = move |name: &str, args: &[Option<u32>]| match name {
        "rawBufferLoad.i32" => Some(word),
        // (every user dword: the table's place is of no account, its list is `word` alone)
        "cbufferLoadLegacy.i32" => Some(computed),
        "binary.i32" if args[0] == Some(40) => Some(args[1]?.min(args[2]?)), // UMin
        _ => None,
    };
    let module = shader::FINISHED.take().expect("a finished shader");
    let loads = module.calls("rawBufferLoad.f32", &known).iter().map(|c| (c[2], c[3], c[4])).collect();
    let slots = module.calls("createHandleFromHeap", &known).iter().map(|c| c[1]).collect();
    shader::FINISHED.set(Some(module));
    (loads, slots)
}

/// A pixel program of a host without mesh shaders (a GTX 10 card) reads the constants of a table's view as rows, through
/// a structured view of 16-byte elements: the whole heap's at the row the list's word says, or the one the host made
/// beside the raw view the word names. (A GTX 1080 fetches four dwords of such a view in two steps, of a raw one in four,
/// and fetches them for each pixel.)
#[test]
fn a_pixel_program_reads_a_tables_constants_as_rows_without_mesh_shaders() {
    let [e0, e1] = [0xF800_180F, 0x0302_0100]; // exp mrt0 v0, v1, v2, v3 done vm
    let program = |offset, computed| {
        let (layout, used) = table_of_constants();
        let mut words = reads_constants(offset, computed);
        words.extend([e0, e1, S_ENDPGM]);
        pixel_with(&words, PERSP_CENTER, layout, used).unwrap()
    };
    let in_heap = CONSTANTS_IN_HEAP | 0x1234;
    lower::TEST_MESH_COMPUTE.set(Some(true));
    let fixed = program(0x20, false);
    assert_eq!(constant_loads(in_heap, 0), (vec![(Some(0x1234 + 2), Some(0), Some(15))], vec![Some(heap_rows_slot())]));
    assert_eq!(constant_loads(77, 0), (vec![(Some(2), Some(0), Some(15))], vec![Some(78)]));
    validate("constants as rows", &fixed.dxil);
    assert_eq!(fixed.constant_reads, [(1, 0, 0x30, 0)]);
    // At an offset the code computes, a dword at a time: of byte 0x158 + 0x28 = 0x180 on.
    let computed = program(0x28, true);
    let rows = |first: u32| (0..4).map(|k| (Some(first + 0x18), Some(4 * k), Some(1))).collect::<Vec<_>>();
    assert_eq!(constant_loads(in_heap, 0x158), (rows(0x1234), vec![Some(heap_rows_slot())]));
    assert_eq!(constant_loads(77, 0x158), (rows(0), vec![Some(78)]));
    validate("constants as rows at a computed offset", &computed.dxil);
    // A host with mesh shaders reads them as bytes.
    lower::TEST_MESH_COMPUTE.set(Some(false));
    program(0x20, false);
    assert_eq!(constant_loads(in_heap, 0), (vec![(Some(0x1_2340 + 0x20), None, Some(15))], vec![Some(heap_view_slot())]));
    assert_eq!(constant_loads(77, 0), (vec![(Some(0x20), None, Some(15))], vec![Some(77)]));
    lower::TEST_MESH_COMPUTE.set(None);
}

/// An entry the program declares no constant view (which the host gives no view of rows beside the raw one) is read as
/// bytes there too.
#[test]
fn a_pixel_program_reads_an_entry_declared_no_constant_view_as_bytes() {
    let (layout, _) = table_of_constants();
    let mut words = reads_constants(0x20, false);
    words.extend([0xF800_180F, 0x0302_0100, S_ENDPGM]); // exp mrt0 v0, v1, v2, v3 done vm
    lower::TEST_MESH_COMPUTE.set(Some(true));
    let shader = pixel_with(&words, PERSP_CENTER, layout, Vec::new());
    lower::TEST_MESH_COMPUTE.set(None);
    validate("constants of no declared kind", &shader.unwrap().dxil);
    assert_eq!(constant_loads(77, 0), (vec![(Some(0x20), None, Some(15))], vec![Some(77)]));
}

/// A selected view needs the row slot on *both* paths. The first declaration alone
/// cannot determine how to read the selected descriptor.
#[test]
fn a_selected_constant_uses_rows_only_if_both_views_have_them() {
    let selected = |other| {
        let (layout, mut used) = table_of_constants();
        used.push(UsedResource { kind: other, table_offset_dwords: 8, ..used[0] });
        let mut words = reads_constants(0x20, false);
        words.splice(3..3, [
            0xF408_0400, 125 << 25 | 32, // s_load_dwordx4 s[16:19], s[0:1], 32
            0xBF06_8002,                 // s_cmp_eq_u32 s2, 0
            0x8588_1008,                 // s_cselect_b64 s[8:9], s[8:9], s[16:17]
            0x858A_120A,                 // s_cselect_b64 s[10:11], s[10:11], s[18:19]
        ]);
        words.extend([0xF800_180F, 0x0302_0100, S_ENDPGM]);
        lower::TEST_MESH_COMPUTE.set(Some(true));
        let shader = pixel_with(&words, PERSP_CENTER, layout, used);
        lower::TEST_MESH_COMPUTE.set(None);
        let shader = shader.unwrap();
        validate("selected constants", &shader.dxil);
        assert_eq!(shader.constant_reads, [(1, 0, 0x30, 0), (1, 8, 0x30, 0)]);
        constant_loads(77, 1)
    };
    assert_eq!(selected(ResourceType::Cbv), (vec![(Some(2), Some(0), Some(15))], vec![Some(78)]));
    assert_eq!(selected(ResourceType::Srv), (vec![(Some(0x20), None, Some(15))], vec![Some(77)]));
}

/// The stages of a graphics pipeline read rows, a mesh program run as a vertex shader with them; the one that runs as
/// compute does not, nor any stage on a host with mesh shaders.
#[test]
fn the_stages_that_read_constants_as_rows() {
    let reads = |fallback: bool| {
        lower::TEST_MESH_COMPUTE.set(Some(fallback));
        let stages = [(HwStage::Vs, false), (HwStage::Ps, false), (HwStage::Ms, true), (HwStage::Ms, false), (HwStage::Cs, false)];
        let reads = stages.map(|(stage, vertex)| lower::constants_as_rows(stage, vertex));
        lower::TEST_MESH_COMPUTE.set(None);
        reads
    };
    assert_eq!(reads(true), [true, true, true, false, false]);
    assert_eq!(reads(false), [false; 5]);
}

/// A compute program reads a table's constants as bytes on every host: the driver reads them once for a wave there.
#[test]
fn a_compute_program_reads_a_tables_constants_as_bytes() {
    let (layout, mut used) = table_of_constants();
    // (what it stores to: the table's second view)
    used.push(UsedResource { kind: ResourceType::Uav, table_offset_dwords: 8, ..used[0] });
    let mut words = reads_constants(0x20, false);
    // s_load_dwordx4 s[16:19], s[0:1], 32; buffer_store_dword v0, off, s[16:19], 0
    words.extend([0xF408_0400, 125 << 25 | 32, 0x38 << 26 | 0x1C << 18, 0x80 << 24 | 4 << 16, S_ENDPGM]);
    let native = NativeProgram {
        stage: HwStage::Cs,
        wave64: false,
        vgprs: 8,
        layout,
        used,
        io: StageIo::Cs(ComputeIo { rsrc2: 1 << 1, threads: [1, 1, 1] }),
        code: words.iter().flat_map(|w| w.to_le_bytes()).collect(),
    };
    let bytes = container::build(&[]);
    let p = crate::spill::build(&native).unwrap();
    lower::TEST_MESH_COMPUTE.set(Some(true));
    let shader = translate_structured(&Container::parse(&bytes).unwrap(), &native, &p);
    lower::TEST_MESH_COMPUTE.set(None);
    validate("a compute program's constants", &shader.unwrap().dxil);
    let (loads, slots) = constant_loads(CONSTANTS_IN_HEAP | 0x1234, 0);
    assert_eq!(loads, [(Some(0x1_2340 + 0x20), None, Some(1))]);
    assert!(slots.contains(&Some(heap_view_slot())) && !slots.contains(&Some(heap_rows_slot())), "{slots:?}");
}

/// `pixel` as a host without barycentrics translates it.
fn pixel_without_barycentrics(words: &[u32], ena: u32) -> Result<HostShader, ShaderError> {
    let was = lower::TEST_BARYCENTRICS.replace(Some(false));
    let shader = pixel(words, ena);
    lower::TEST_BARYCENTRICS.set(was);
    shader
}

/// The translation's `SFI0` features and `ISG1` rows.
fn parts(shader: &HostShader) -> (u64, Vec<SigElement>) {
    let c = Container::parse(&shader.dxil).unwrap();
    let sfi0 = c.part(FourCC::SFI0).unwrap().data.try_into().unwrap();
    (u64::from_le_bytes(sfi0), signature(c.part(FourCC::ISG1).unwrap().data).unwrap())
}

/// Pixel programs that read barycentrics as values, interpolate with them,
/// compute them or read the attribute's vertices.
fn barycentric_programs() -> Vec<(&'static str, Vec<u32>, u32)> {
    let [e0, e1] = exp_mrt0(2);
    let [f0, f1] = exp_mrt0(4);
    let [g0, g1] = exp_mrt0(3);
    vec![
        ("values", vec![v_add_f32(2, 0, 1), e0, e1, S_ENDPGM], PERSP_CENTER),
        ("two modes", vec![v_add_f32(4, 0, 3), f0, f1, S_ENDPGM], PERSP_CENTER | LINEAR_CENTER),
        (
            "interpolation and a value",
            vec![0xC808_0000, 0xC809_0001, v_add_f32(3, 2, 1), g0, g1, S_ENDPGM],
            PERSP_CENTER,
        ),
        ("computed i", vec![0x1006_00F0, 0xC808_0003, 0xC809_0001, e0, e1, S_ENDPGM], PERSP_CENTER),
        ("constant weights", vec![0x7E06_02F0, 0xC808_0003, 0xC809_0003, e0, e1, S_ENDPGM], PERSP_CENTER),
        (
            "computed and loaded",
            vec![0xC810_0100, 0xC811_0101, 0x1006_02F0, 0xC808_0000, 0xC809_0003, v_add_f32(2, 2, 4), e0, e1, S_ENDPGM],
            PERSP_CENTER,
        ),
        (
            "p10",
            vec![0xC808_0000, 0xC809_0001, 0xC812_0000, v_add_f32(2, 2, 4), e0, e1, S_ENDPGM],
            PERSP_CENTER,
        ),
    ]
}

/// Without host barycentrics every one of those programs declares neither
/// the feature nor `SV_Barycentrics`; it reads `LARP_BARY` and `LARP_VTX`
/// inputs in registers after its own, and the validator accepts it.
#[test]
fn without_host_barycentrics_pixel_programs_read_stand_ins() {
    for (name, words, ena) in barycentric_programs() {
        let shader = pixel_without_barycentrics(&words, ena).unwrap_or_else(|e| panic!("{name}: {e}"));
        let (features, inputs) = parts(&shader);
        assert_eq!(features & 0x2_0000, 0, "{name}: the Barycentrics feature");
        assert!(inputs.iter().all(|e| e.kind != 28), "{name}: {inputs:?}");
        let ours: Vec<_> = inputs.iter().filter(|e| e.name == BARY_INPUT || e.name == VERTEX_INPUT).collect();
        assert!(!ours.is_empty(), "{name}: no stand-ins: {inputs:?}");
        let own = inputs
            .iter()
            .filter(|e| e.name != BARY_INPUT && e.name != VERTEX_INPUT)
            .filter_map(|e| e.row)
            .max();
        for e in &ours {
            assert!(e.row.is_some() && e.row > own, "{name}: {e:?} not after the title's inputs");
            if e.name == VERTEX_INPUT {
                assert_eq!(e.cols, 1, "{name}: {e:?}");
                assert!((1..=2).contains(&vertex_source(e.index).0), "{name}: {e:?}");
            }
        }
        assert!(needs_bary_gs(&shader.dxil), "{name}");
        validate(name, &shader.dxil);
        // With host barycentrics the same program needs no stage.
        let native = {
            let was = lower::TEST_BARYCENTRICS.replace(Some(true));
            let s = pixel(&words, ena);
            lower::TEST_BARYCENTRICS.set(was);
            s.unwrap_or_else(|e| panic!("{name}: {e}"))
        };
        assert!(!needs_bary_gs(&native.dxil), "{name}");
    }
    assert_eq!(vertex_source(vertex_index(2, 31, 3)), (2, 31, 3));
}

/// A float4 output of a vertex shader.
fn vs_output(name: &str, kind: u8, row: u32) -> SigElement {
    let mut e = element(name, kind, row);
    e.usage = 0xF;
    e.interp = if kind == 3 { 4 } else { 2 };
    e
}

#[test]
fn pascal_vertex_fast_path_preserves_live_rows_and_system_values() {
    let mut unused = vs_output("TEXCOORD", 0, 2);
    unused.index = 1;
    let outputs = [vs_output("SV_Position", 3, 0), vs_output("TEXCOORD", 0, 1), unused];
    let layout = MeshOut::new(32, 32, &outputs, &[]);
    let ps = container::build(&[(b"ISG1", &container::signature(&outputs[1..2], true))]);
    for (pixel, expected) in [(None, 1), (Some(ps.as_slice()), 2)] {
        let vs = mesh_vs_fast(&layout, pixel).unwrap();
        let c = Container::parse(&vs).unwrap();
        let written = signature(c.part(FourCC::OSG1).unwrap().data).unwrap();
        assert_eq!(written.len(), expected);
        for (src, dst) in outputs.iter().zip(written.iter()) {
            assert_eq!((&src.name, src.index, src.row, src.cols), (&dst.name, dst.index, dst.row, dst.cols));
        }
        validate("pascal mesh visibility", &vs);
    }
}

#[test]
fn mesh_vs_loads_mixed_width_outputs() {
    let mut outputs = vec![vs_output("SV_Position", 3, 0)];
    for cols in 1..=4u8 {
        let mut e = vs_output("TEXCOORD", 0, u32::from(cols));
        e.index = u32::from(cols - 1);
        e.cols = cols;
        e.usage = (1 << cols) - 1;
        outputs.push(e);
    }
    let layout = MeshOut::new(32, 32, &outputs, &[]);
    let vs = mesh_vs(&layout, None).unwrap();
    let c = Container::parse(&vs).unwrap();
    let written = signature(c.part(FourCC::OSG1).unwrap().data).unwrap();
    assert_eq!(written.iter().map(|e| e.cols).collect::<Vec<_>>(), [4, 1, 2, 3, 4]);
    validate("mixed width mesh outputs", &vs);
}

/// A mesh program run as compute draws through `mesh_vs`, which writes the
/// pixel shader's stand-ins itself: every stand-in the pixel shader reads
/// is a `mesh_vs` output in the same register, and dxil.dll takes it.
#[test]
fn mesh_vs_writes_the_barycentrics_stand_ins() {
    let outputs = [vs_output("SV_Position", 3, 0), vs_output("TEXCOORD", 0, 1)];
    let layout = MeshOut::new(32, 32, &outputs, &[]);
    for (name, words, ena) in barycentric_programs() {
        let ps = pixel_without_barycentrics(&words, ena).unwrap_or_else(|e| panic!("{name}: {e}"));
        let (_, inputs) = parts(&ps);
        validate("guarded barycentrics", &mesh_vs_fast(&layout, Some(&ps.dxil)).unwrap());
        let vs = mesh_vs(&layout, Some(&ps.dxil)).unwrap_or_else(|e| panic!("{name}: mesh_vs: {e}"));
        let c = Container::parse(&vs).unwrap();
        let written = signature(c.part(FourCC::OSG1).unwrap().data).unwrap();
        for e in inputs.iter().filter(|e| e.name == BARY_INPUT || e.name == VERTEX_INPUT) {
            assert!(
                written.iter().any(|o| o.name == e.name && o.index == e.index && o.row == e.row && o.col == e.col),
                "{name}: {e:?} not written: {written:?}"
            );
        }
        validate(name, &vs);
    }
}

/// A vertex shader's container as the geometry stages read it: TEXCOORD0
/// in row 0 (as the test pixel programs read it), the position in row 1.
fn vertex_container() -> Vec<u8> {
    let outputs = [vs_output("TEXCOORD", 0, 0), vs_output("SV_Position", 3, 1)];
    let psv0 = container::psv(&Psv {
        stage: 1,
        flag: true,
        inputs: &[],
        outputs: &outputs,
        prims: &[],
        mesh: None,
        geometry: None,
        bindings: &[],
        threads: [0; 3],
        wave_size: None,
    });
    let osg1 = container::signature(&outputs, false);
    container::build(&[(b"OSG1", &osg1), (b"PSV0", &psv0)])
}

/// The barycentrics geometry stages (of triangles and of rectangles) pass
/// the vertex shader's outputs through and write every stand-in the pixel
/// shader reads, in its register; dxil.dll takes them.
#[test]
fn the_barycentrics_stages_write_the_stand_ins() {
    let vs = vertex_container();
    for (name, words, ena) in barycentric_programs() {
        let ps = pixel_without_barycentrics(&words, ena).unwrap_or_else(|e| panic!("{name}: {e}"));
        let (_, inputs) = parts(&ps);
        for (stage, gs) in [("bary_gs", bary_gs(&vs, &ps.dxil)), ("rect_bary_gs", rect_bary_gs(&vs, &ps.dxil))] {
            let gs = gs.unwrap_or_else(|e| panic!("{name}: {stage}: {e}"));
            let c = Container::parse(&gs).unwrap();
            let written = signature(c.part(FourCC::OSG1).unwrap().data).unwrap();
            for e in inputs.iter() {
                assert!(
                    written.iter().any(|o| o.name == e.name && o.index == e.index && o.row == e.row),
                    "{name}: {stage}: {e:?} not written: {written:?}"
                );
            }
            validate(&format!("{name}: {stage}"), &gs);
        }
    }
}

/// On the host GPU (`LARP_WARP=1`: WARP) the driver takes every pipeline of
/// the fallbacks: the mesh program as a compute pipeline with its root
/// UAV, `mesh_vs` with a stand-in reading pixel shader, and a vertex
/// shader, the barycentrics stage and that pixel shader.
// (`--features host`: vodka keeps the host harness behind that feature.)
#[cfg(all(windows, feature = "host"))]
#[test]
fn the_host_takes_the_fallback_pipelines() {
    use windows::Win32::Graphics::Direct3D12::{D3D12_SHADER_VISIBILITY_ALL, D3D12_SHADER_VISIBILITY_PIXEL, D3D12_SHADER_VISIBILITY_VERTEX};
    let host = match host::Host::new() {
        Ok(host) => host,
        Err(e) => {
            eprintln!("no device: {e}");
            return;
        }
    };
    lower::TEST_MESH_COMPUTE.set(Some(true));
    let cs = triangle_mesh(TRIANGLE).unwrap();
    lower::TEST_MESH_COMPUTE.set(None);
    let root = host.root_signature_for(&[(&cs, D3D12_SHADER_VISIBILITY_ALL)]).unwrap();
    host.compute_pipeline_with(&root, &cs.dxil).unwrap_or_else(|e| panic!("mesh as compute: {e}"));
    let (name, words, ena) = barycentric_programs().swap_remove(2);
    let ps = pixel_without_barycentrics(&words, ena).unwrap_or_else(|e| panic!("{name}: {e}"));
    // mesh_vs has no TEXCOORD for this pixel shader: give the layout one.
    let outputs = [vs_output("SV_Position", 3, 1), vs_output("TEXCOORD", 0, 0)];
    let mut with_texcoord = cs.clone();
    with_texcoord.mesh_out = Some(MeshOut::new(32, 32, &outputs, &[]));
    let vs = mesh_vs_shader(&with_texcoord, Some(&ps.dxil));
    let root = host
        .root_signature_for(&[(&vs, D3D12_SHADER_VISIBILITY_VERTEX), (&ps, D3D12_SHADER_VISIBILITY_PIXEL)])
        .unwrap();
    host.pipeline_with(&root, &vs.dxil, &ps.dxil).unwrap_or_else(|e| panic!("mesh_vs: {e}"));
    // A vertex shader without the stand-ins, then the barycentrics stage.
    let plain = mesh_vs_shader(&with_texcoord, None);
    let gs = bary_gs(&plain.dxil, &ps.dxil).unwrap();
    let root = host
        .root_signature_for(&[(&plain, D3D12_SHADER_VISIBILITY_VERTEX), (&ps, D3D12_SHADER_VISIBILITY_PIXEL)])
        .unwrap();
    host.pipeline_with_gs(&root, &plain.dxil, Some(&gs), &ps.dxil).unwrap_or_else(|e| panic!("bary_gs: {e}"));
    let gs = rect_bary_gs(&plain.dxil, &ps.dxil).unwrap();
    host.pipeline_with_gs(&root, &plain.dxil, Some(&gs), &ps.dxil).unwrap_or_else(|e| panic!("rect_bary_gs: {e}"));
}

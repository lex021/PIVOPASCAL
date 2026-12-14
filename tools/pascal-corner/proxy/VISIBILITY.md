# Pascal visibility changes

The code works on runs of compatible opaque draws in a single direct command list. It keeps existing fallback draws for unsupported state, alpha blending, MSAA, mismatched bindings or unavailable shader variants.

- The title computes its own object bounds and depth pyramid. The Hi-Z transformation consumes the two supported reverse-Z shader replacements. Each of four query sites has up to four groups of four reads. A single valid sample can prove visibility. No partial minimum proves occlusion. Input SHA-256 must match before rewriting. Other shaders keep their original code.
- Three- and six-target world pairs require validated vertex and pixel signatures, original depth and stencil constraints, matching write masks and shared target bindings. Each packet has 64 slots. A longer indirect range uses the same original count and a GPU-clamped count for each subsequent packet. No sorting crosses a write or a command-list boundary.
- The meshlet pass consumes current ID winners after the depth pass. It can reduce material vertex work, not the initial ID vertex work. The remap format covers 2,048 groups per slot. Larger winners and non-remappable slots use an uncompressed prefix. Direct draws clear only the required triangle rows.
- Capture, compute and replay combine consecutive draws of the same PSO with equal pixel-visible roots. A full quad supplies derivatives. Partial or overflow quads retain the source pixel path. Wide capture is restricted to matched single-bank programs. The 16 MiB scratch allocation then holds 16,384 instead of 8,192 quads.

## Source checks

Run node visibility-test.cjs with an optional shader replacement directory. Run node stage4/wide.cjs with the material directory. With these arguments the tools only read existing shaders through dxc -dumpbin. These checks do not validate native compilation or GPU output.

## Next Windows build

Set LARP_HOME to the runtime bin directory and LARP_SHADER_REPLACE to the original shader pack before invoking build.cmd from a Windows SDK x64 developer prompt with dxc, dxcompiler.dll and Node available. The optional generators do not modify those inputs. The build emits the proxy, meshemu/material-wide, shader-replace-hiz and its sibling shader-replace-hiz.json in out. Deploy these together in a fresh runtime. Start-Pascal.ps1 selects the generated pack automatically unless an explicit ShaderPack is supplied. For custom launchers select that pack explicitly. No performance claim until comparing equal scenes, settings and cache conditions.

For validation compare foliage cutouts, vehicle silhouettes, occlusion at doorways, moving cameras, shadows and night lighting. Compare the same camera at fixed internal resolution without frame generation. Check command-list errors, discarded passes and missing geometry before evaluating FPS.

## Pre-Corner filtering

With LARP_HOME pointing to a populated runtime, build.cmd extracts the original count, index and degeneracy checks from cv11 shaders. It builds direct and mapped compute variants plus an indexed VS. Deploy out/meshemu/precorner-v1 alongside the proxy. The runtime reads ready.txt once, queues optional PSOs on first use and keeps the original draw until publication. Set LARP_PRECORNER_WIDE=0 or pass -LegacyPreCorner to the launcher for comparison. No GPU timers are needed.

The generated path requires fixed wave32, 384 slots for vertices, 128 threads, 128 primitive slots, a matching VS hash, compatible pixel inputs and an emulation root UAV. It retains primitive order. One mask bit per triangle lets the scatter skip unwritten records. Each 2,048-group chunk uses its original group IDs. Counted indirect packets subtract the base before clamping to 64 records. Invalid or oversized GPU workloads execute the original active draw range. Dense scene packets may continue to use shared visibility. This test preserves the game's primitive predicate. It cannot infer occlusion for a surface without a depth test and reliable bounds.

Source-only checks from the proxy directory use node precorner/test.cjs and node precorner/generate.cjs <cache-directory> --world with DXC available. Omit --world for a full cache inspection. Neither command assembles shaders. Check the generated-ready log separately from submitted draws and compare camera-matched frames on hardware.

## Native depth query variants on Pascal

For an expanded build, set LARP_HIZ_ROLES to a text file containing one shader key and program name per line (16 lowercase hex digits, space, ungrouped name including hash suffix). Set LARP_HIZ_DUMP to the corresponding local LARP_EMIT_DUMP folder from translate --list. Use the same game build, shader options and heap size as the target runtime, LARP_HOST_MAX_WAVE=32 and LARP_HOST_NVIDIA=1. Use a clean dump folder and the original shader pack as input. The shader container key is the first 16 hex digits of BLAKE3. Do not mix dumps from different launch profiles. The generator rejects explicit wave sizes other than 32.

The generated overlay preserves the title's own visibility decisions. It can stop after a conclusive reverse-Z sample, omit three invalid samples, or read a single texel for coincident coordinates. Unmatched passes, including single-sample terrain, retain the original implementation. The query report counts static sites. Validate the final pack against the same source containers using translate --validate --pipelines --list. Check individual pipeline outcomes, since the command can exit successfully with creation errors.

## TODO — tune distance transitions without losing the HiZ14 speedup

Reported 2026-12-14 on GTX 1070 Ti, Wave32 build, run 18:57:01. Bushes render at a distance, disappear while approaching and return at roughly two metres. Lamp posts and shadows also disappear. Preserve this build as the performance baseline. The last three periodic samples were 18.1–18.6 FPS (53.6–55.3 ms, GPU 99% busy). They are not a controlled benchmark. The later device hang (0x887A0006) needs separate investigation.

- Repeat the same approach and retreat with the camera fixed, then rotate in place. Compare the object and its shadow separately. Record the distance and frame of each transition.
- Freeze dynamic object and grass LOD independently at the current values. Check the handoff between impostor, middle and near meshes for gaps and unstable thresholds. If confirmed, tune overlap and hysteresis separately for vegetation and props.
- If the gap persists, compare the original visibility shaders and the Wave32 depth queries at identical LOD. Check current versus previous depth, conservative bounds, camera movement, and the separate shadow view. Compare generated PreCorner against the legacy path independently.
- Accept only when the same geometry remains visible throughout the approach and retreat, with consistent shadows. Compare frame times on the same route with the same warm cache, resolution and profiling disabled. Keep unrelated optimizations enabled.

## Packet and material changes after Wave9

The ID surface remains scoped to compatible opaque draws in one command list.
A viewport subrectangle uses the intersection of its conservative integer bounds
and scissor. A change to targets, layout, write masks or depth mode ends a run.
The ID pass preserves order, stencil and depth bounds. Replay has no depth or
stencil writes. A read-only EQUAL pass can reuse the application's depth.
Only the material replay may group separated draws with identical pixel roots.
Transparent draws and unknown side effects stay on the original path.

The bulk packing shader handles up to 65535 draw records per dispatch when
PreCorner is unavailable. Raster packets still have 64 slots. A 65-record
tail splits into 63 and 2, and each packet uses its own GPU-clamped count.
Depth-only LESS draws with identical state and zero starts can share the
largest active group prefix. Any malformed live argument triggers fallback.
Short Wave32 scans fuse through 256 groups. Longer ranges retain the scan.

Run node stage4/collect.cjs with the material directory, a separate IR staging
directory and the original IR source directories. It checks matching containers.
Run node scene-test.cjs with the staging directory for the symbolic roundtrip.
Running node stage4/dense.cjs with only that directory inspects the transformations.
LARP_MATERIAL_IR selects the staged inputs for a future build. A sibling
stage4/sources.json next to the proxy directory is also recognized.
Deploy the generated out/meshemu/material-dense directory alongside material-wide.
Each packed pair is keyed by the original compute and replay container hashes.
The compressed layout is internal to the six-target material scratch path.
All render-target formats and the downstream lighting ABI are unchanged.
Both packed PSOs must be usable or the original pair remains selected.

## Pascal register pressure

The dense material generator schedules whole private input vectors into the
straight-line start of visShade. It leaves 24 instructions of prefetch where
possible. Scalar operations and static pixel inputs move only inside their
original block. Texture samples, derivatives, wave operations, stores and
branches keep their order. The generator rejects a candidate if the estimated
peak or summed lifetime of linear scalar SSA intervals increases.
This estimate does not measure physical registers, spills or frame time.

Run node stage4/register-test.cjs with the collected IR directory to compare
both stages before and after scheduling. Run node scene-test.cjs with that
directory for the material channel roundtrip. Neither command compiles shaders.

## Scene coverage after Wave10

Scene-only three-target variants report their own PSO status. Their standalone
path is intentionally absent. They keep the game's pixel discards. Count the
MRT3 and MRT6 slots in Scene coverage for actual submissions. Slots are upper
bounds on work when GPU count buffers are present.

The packer accepts a series of at least four 16-byte draws from one resource
with a constant byte stride, equal roots and identical pipeline state. The
tiled replay can also join two or more slots from different source buffers.
Counted singleton commands remain independent. Scene batching reports joins,
large ranges and reasons for incompatible adjacent calls. Scene material counts
submitted compute runs and covered slots, including the dense and light subsets.
These CPU counters require no timestamp queries or GPU readbacks.

Use LARP_COMPUTE_MATERIAL=1 for the expanded catalog. The previous threshold
was 16. Materials below 16 samples use compute for groups of at least four
slots or direct draws with at least 512 groups. Other draws retain pixel
replay. Distinct mesh programs may share a dispatch only with identical
compute bytecode, layout, capture capacity and pixel-visible bindings.

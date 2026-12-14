# Pascal build status

This experimental LARP branch adds a Pascal-compatible rendering path for NVIDIA GPUs without native mesh-shader support. It is aimed at the GeForce GTX 1070 Ti.

## Integration candidate (LarpCity 7ad8040b)

Keep a separate cache for the first run. Shader code generation changed, so
old compiled translations and PSO blobs cannot be assumed compatible.
The Pascal proxy and its matched mesh conversion assets are required.

* With LARP_MESH_CORNER=1, use packed per-pair barycentric inputs by default.
  An explicit LARP_EMULATE_BARYCENTRICS setting takes precedence.
* Contiguous, uncounted indirect ranges can share ScenePack preparation
  within a 64-slot packet. Root state and draw order remain per record.
  Count buffers stay separate. Cutout packets use only compatible prefilter variants.
* Cull First protects the game's own depth pyramid, terrain, stencil and
  vegetation culling programs. This does not add a separate depth pyramid.
* Adaptations from skuza-oss/vodka (0585b408) cover guarded shader
  simplifications and keeping a complete texture visible during mip changes.
  The fork's entire resource manager is not interchangeable with this branch.

For diagnostics set LARP_VISIBILITY_ADAPTIVE=1, LARP_ROUTE_COST=1 and
LARP_ROUTE_STATS=1. The proxy logs route GPU totals per reporting interval
for instrumented packets. IA_primitives counts input primitives, including
replays. VS, PS and CS count invocations. Mixed packets do not train the
route selector. The reporting thread reads delayed timestamps without a CPU
wait. Missing results and ring wrap can undercount work. Do not equate
these totals with frame time. Leave statistics off for performance runs
because queries consume memory and add command overhead.

## Changes in this branch

- A selected mesh-shader fallback compacts geometry to an index buffer and evaluates compatible vertex data in a synthesized conventional vertex shader.
- Compatible indirect mesh work can share argument/index preparation while preserving command order and resource barriers.
- Shader translation and pipeline handling include Pascal-specific compatibility paths and fixes for generated vertex inputs.
- The Pascal keyboard launchers enable Corner when the compatible external Meshemu proxy is installed and use the previously drawn pipeline set for startup. Experimental Async Compute is off by default.
- Set `LARP_CARD_TIMES=1` for per-pass GPU timings. HLX DLSS and HLX FSR 4 use separately installed HelixSR runtimes.
- PIX marker forwarding and normal PIX attachment remain available. Automatic `CaptureNextFrame` calls and the `LARP_PIX_GPU_CAPTURE` switch are excluded; captures can be initiated manually from PIX.

## Hardware and measurements

- GPU: NVIDIA GeForce GTX 1070 Ti (Pascal)
- CPU: AMD Ryzen 7 3700X
- System memory: 32 GB
- Tested output profile: 1280x720. Some internal render targets in the captured profile are 853x480.

A full saved-frame D3D12 replay at 1280x720 measured 82.52 ms and 86.38 ms of GPU work across the 16 measured graphics submissions in two repeats (about 11.6–12.1 frames/s for that GPU work alone). These intervals exclude game CPU work, Present, and some queue/synchronization overhead. A separate live scene previously measured about 113.5–116.8 ms of GPU work per frame; scenes and runs are not directly comparable.

In a separate offline A/B replay, the selected mesh family measured 89.2 ms on the reference path and 81.8 ms on the index-only path. That is a local-path result, not a whole-frame/gameplay FPS claim; small image differences were observed and the path remains limited to compatible shader programs.

The D3D12 host reported DXR tier 1.0 on the GTX 1070 Ti, so host ray-tracing features remain disabled; the successful audit below covers the selected Pascal mesh PSO, not every title feature. The 20–30 FPS target has **not** been reached. These measurements do not guarantee a particular frame rate or correctness for every title/shader. The repository contains source code only; no game executable, game assets, or PIX capture is included.

## Suggested GitHub repository description

> Experimental LARP Pascal branch for GTX 1070 Ti. 1280x720 offline replay: about 82–86 ms of GPU work per frame; 20–30 FPS not reached.

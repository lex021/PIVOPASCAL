![PIVOPASCAL — Adaptive rendering for Pascal GPUs](docs/visuals/pivopascal.png)

# PIVOPASCAL

A Windows x64 fork of [LarpCity](https://github.com/larpcity/larp) for GeForce GTX 10 series cards without hardware mesh shaders. The reference system uses a **GTX 1070 Ti 8 GB**. Other cards remain unverified.

[Windows download](#windows-download) · [Adaptive rendering](#adaptive-rendering) · [Performance](#results) · [GPU matrix](#gpu-test-matrix) · [Settings](#environment-variables) · [Diagnostics](#corner-diagnostics) · [Build guide](#build-from-source) · [Upstream manual](README.upstream.md)

| Choose a version | What you get |
|---|---|
| **[Beta 1 · Windows ZIP](https://github.com/lex021/PIVOPASCAL/releases/download/v0.1.0-beta.1/PIVOPASCAL-v0.1.0-beta.1-Windows-x64.zip)** | Packaged runtime and interactive launcher. The packaged preview for the Adaptive source line. |
| **[Adaptive · source](#quick-start)** | The public Pascal source line adds GPU timing, automatic route selection, Cull First and updated lighting. These changes are not in the Beta 1 ZIP. |

## Branch and release status

This branch combines the public Adaptive source at [`a817b3a`](https://github.com/lex021/PIVOPASCAL/commit/a817b3a9573dbd4bccf7582267faeb3389f1a21d) with the modular Rust launcher and the built-in **4 → 8 → 16 argument window**. The window applies only to eligible single, uncounted, read-only fallback calls. It is independent of the proxy's Adaptive route selection. The published gameplay numbers below are from the public source build before this merge; the merged branch has no new hardware result.

The newer [Submit20 Ambient Soft release (v0.3.0)](https://github.com/lex021/PIVOPASCAL/releases/tag/v0.3.0) is distributed separately and uses a different runtime. Its launcher, settings and performance are not represented by this branch's build instructions or Adaptive results.

## Windows download

[Download Beta 1 for Windows x64 · 103.5 MiB](https://github.com/lex021/PIVOPASCAL/releases/download/v0.1.0-beta.1/PIVOPASCAL-v0.1.0-beta.1-Windows-x64.zip) · [Release notes and SHA-256](https://github.com/lex021/PIVOPASCAL/releases/tag/v0.1.0-beta.1)

1. Extract the entire Windows ZIP to a writable folder on an SSD.
2. Double-click **Run Game Pascal.cmd**.
3. Paste your game folder or the full path to `game_scarlett_master.exe` and press Enter.

Supply your own compatible game files. The first run builds local shader and pipeline caches. Keep the extracted folder for subsequent runs. Press **F10** for settings.

## Adaptive rendering

The renderer samples eligible GPU work with Direct3D 12 timestamp queries. It groups similar workloads, tries compatible routes and switches only when the measured difference clears a margin. The renderer can choose a different winner for another shader pair, viewport or batch size.

| Route | Work performed |
|---|---|
| **Corner** | Draws the converted geometry directly. Adjacent indirect draws with matching state and no count buffer can share one call. |
| **Hybrid** | Uses compute to prepare indices, then draws through a vertex shader. Counted commands keep their GPU count buffers. |
| **Visibility** | Writes visible IDs and depth before resolving materials. Compatible draws can share an ID surface and a single clear. |

![Estimated GPU cost for one workload on GTX 1070 Ti. Corner 58.37 µs, Hybrid 200.13 µs, Visibility 113.32 µs.](docs/visuals/routes.svg)

The chart shows one routing decision from the December 13 session. Slot 6392 is a temporary workload identifier. Those timings cover a packet of GPU commands and cannot be converted to game FPS.

## Results

**Adaptive · GTX 1070 Ti 8 GB · Ryzen 7 3800X · 32 GB RAM · Windows x64 · Series S**

FSR 3.1.6 started with a maximum render size of **960×544** and a maximum output size of **1920×1080**. Frame generation was off. The figures below describe upscaled rendering.

| Average draws per frame | Reports | Median FPS | Median frame time | P95 of report averages |
|---|---:|---:|---:|---:|
| 6,000–7,999 | 49 | 17.1 | 58.5 ms | 64.9 ms |
| 8,000–9,999 | 51 | 15.2 | 65.6 ms | 72.9 ms |
| 10,000 and up | 19 | 15.6 | 64.0 ms | 90.3 ms |

These 119 reports cover intervals with at least 6,000 draws per frame in one session on December 13, 2026 through 16:53:02 UTC. Each report averages roughly five seconds. P95 describes variation between reports. Draw count alone cannot describe scene complexity. A matched comparison with Beta 1 is still pending.

## What changed

- **Geometry.** Cull First protects recognized depth and meshlet pipelines against intentional skips and waits for compilation. The proxy also gives an in-progress Corner build a bounded retry for compatible indirect draws.
- **Lighting.** Gather shares cell data across 16×8 threads. The air pass reuses lighting for two adjacent slices. Reflections skip the previous image read when its blend weight is zero.
- **Memory.** Cold Skip checks clean 2 MiB regions. Bounded Refill coordinates upload heap growth. The default streaming budget is 3,977 MiB. Use `-StreamBudget 3000` for a smaller pool.
- **Compatibility.** The loader ignores known retired replacements. Direct CPU writes into GPU-local memory were unavailable on the reference system. Async compute and full profiling stay off.

## GPU test matrix

This is a test queue, not a compatibility list. VRAM values identify common or documented boards, not project minimums. Record the exact board and memory type. Results from one card do not transfer to another.

**C** = D3D12 capabilities and device creation. **S** = launch, enter the world, and check image and stability. **A/B** = same-route performance comparison after C and S pass.

### Desktop GeForce 10 Series (Pascal)

| GPU | VRAM / variants | Evidence in this project | Next test |
|---|---|---|---|
| GTX 1080 Ti | 11 GB | Not tested | C, S, A/B |
| GTX 1080 | 8 GB | Not tested | C, S, A/B |
| **GTX 1070 Ti** | **8 GB GDDR5** | Adaptive source gameplay and earlier replay; merged branch not measured | Merged-branch C, S, A/B |
| GTX 1070 | 8 GB | Not tested | C, S, A/B |
| GTX 1060 | 3 / regional 5 / 6 GB; 6 GB GDDR5 or GDDR5X | Not tested | C and S for each variant; separate A/B |
| GTX 1050 Ti | 4 GB | Not tested | C, S; watch VRAM budget and paging |
| GTX 1050 | 2 / 3 GB | Not tested | C, S separately for each variant |
| GT 1030 | 2 GB reference; DDR4 and GDDR5 | Not tested | C first; separate memory variants |
| GT 1010 | Record actual board | Not tested | C first; stop if requirements are missing |

Sources: [NVIDIA desktop SKU list](https://www.nvidia.com/download/driverResults.aspx/263290/en-us/1000/), [GTX 1070 Ti specifications](https://www.nvidia.com/content/nvidiaGDC/zz/en_ZZ/geforce/products/10series/geforce-gtx-1070-ti.html), [GTX 1060 specifications](https://www.nvidia.com/content/nvidiaGDC/zz/en_ZZ/geforce/products/10series/geforce-gtx-1060.html), [regional 1060 5 GB](https://download.nvidia.com/XFree86/Linux-x86_64/390.116/README/supportedchips.html), [GTX 1050 3 GB board](https://www.gigabyte.com/Graphics-Card/GV-N1050OC-3GD/sp), and [GT 1030 variants](https://www.nvidia.com/en-us/geforce/graphics-cards/gt-1030/specifications/).

### Desktop GeForce GTX 900 Series (Maxwell)

| GPU | VRAM / variants | Evidence in this project | Next test |
|---|---|---|---|
| GTX 980 Ti | 6 GB | Not tested | C first; preferred Maxwell entry point |
| GTX 980 | 4 GB reference | Not tested | C, then S if requirements pass |
| GTX 970 | 4 GB | Not tested | C, then S; log residency and frame spikes |
| GTX 960 | 2 / 4 GB boards | Not tested | C separately for both capacities |
| GTX 950 | 2 GB reference | Not tested | C first; no FPS estimate |

Sources: [NVIDIA GTX 900 lineup](https://www.nvidia.com/en-gb/geforce/900-series/) and [GTX 960 4 GB board](https://www.msi.com/Graphics-Card/GTX-960-GAMING-4G-LE/Specification).

### Notebook and TITAN coverage

| Family | Models to track separately | Status |
|---|---|---|
| Pascal notebooks | GTX 1080, 1070, 1060, 1050 Ti and 1050; Max-Q and non-Max-Q configurations separate | Not tested |
| Pascal mobile MX | GeForce MX150, MX230, MX250, MX330 and MX350 | Not tested; capabilities first |
| Pascal TITAN | TITAN X (Pascal) and TITAN Xp, 12 GB | Not tested |
| Maxwell GTX notebooks | GTX 980 notebook, 980M, 970M, 965M, 960M, 950M | Not tested |
| Other 900M notebooks | Maxwell: 945M, 940MX, 940M, 930MX, 930M and 920MX. Older 920M and 910M: track separately by PCI ID. | Not tested; capabilities first |
| Maxwell TITAN | GeForce GTX TITAN X, 12 GB | Not tested |

The broader 900M name does not guarantee Maxwell: for example, NVIDIA lists the 920M as CUDA capability 3.5 (Kepler). Check PCI device ID for low-end notebook and OEM variants. Notebook power limits, driver and active adapter must be recorded. Quadro, Tesla and embedded Pascal products are outside this gaming test matrix. Sources: [NVIDIA architecture tables](https://us.download.nvidia.com/Windows/580.88/580.88-win11-win10-release-notes.pdf#page=33), [900M SKU list](https://www.nvidia.com/en-us/drivers/details/133863/), [NVIDIA Pascal notebooks](https://www.nvidia.com/content/nvidiaGDC/zz/en_ZZ/geforce/products/10series/laptops.html), [legacy GPU capabilities](https://developer.nvidia.com/cuda/gpus/legacy), [TITAN Xp](https://www.nvidia.com/content/nvidiaGDC/zz/en_ZZ/geforce/products/10series/titan-xp.html), [Maxwell GTX TITAN X](https://www.nvidia.com/en-us/geforce/graphics-cards/geforce-gtx-titan-x/specifications/).

## Expected tests

| Stage | Run | Record and acceptance |
|---|---|---|
| C: capabilities | [Caps probe](tools/caps-probe/README.md) with inbox and matching Agility runtimes. | Device ID and LUID, Windows build, driver, runtime, Shader Model, enhanced barriers, binding and mesh tiers, DXR, barycentrics, wave lanes. Target path needs SM 6.6 and enhanced barriers; distinguish failed queries from unsupported features. Stop before gameplay if required capabilities are absent. |
| S: launch and visual check | Starting from a clean configuration, load a fixed save; repeat with a warm cache. Check dense geometry, water, shadows, transparency and UI. | Cache state, time to reach the world, missing geometry, artifacts, DRED/device errors, VRAM and shared-memory peaks. Record proxy version or explicitly note proxy disabled. |
| A/B: frame time | Same card, driver, runtime, save, camera route, resolution, settings and cache. Use 1280×720 Series S on the reference card, upscaling and frame generation off where the scene works. Alternate A/B and B/A, at least three runs per variant. | Warm, uninstrumented runs: median/P95/P99 of new-frame intervals, crashes and VRAM. Separate diagnostic runs: GPU categories and command counters. No claim from one run. |
| Replay and correctness | Replay the same capture or compare exact shader pairs. Save color and depth around the affected draw and compare with repeated baseline runs. | Report the method, sample counts, median and spread. Verify geometry, depth, shadows and transparency before enabling a new path by default. |

Use [frame-report](tools/frame-report/README.md) and [queue-report](tools/queue-report/README.md). Window P95 values are not a full-route P95; use raw frame intervals for the 50 ms target. See [Microsoft's D3D12 enhanced-barrier capability check](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/ns-d3d12-d3d12_feature_data_d3d12_options12).

## Repository structure

| Path | Responsibility |
|---|---|
| [`apps/larp/src/`](apps/larp/src/) | CLI entry point and arguments; launcher code split into `runtime/`, `platform/`, `diagnostics/` and `offline/`. The Pascal audit lives in [`offline/pascal.rs`](apps/larp/src/offline/pascal.rs). |
| [`crates/larp-gpu/`](crates/larp-gpu/) and [`crates/larp-shader/`](crates/larp-shader/) | Host D3D12 graphics, pipeline execution and shader translation. |
| [`crates/`](crates/) | Shared configuration, game formats, PE loading and console API implementations. |
| [`shaders/replace/`](shaders/replace/) and [`third-party/`](third-party/) | Replacement shader sources and vendored dependencies. |
| [`crates/larp-gpu/src/meshemu/`](crates/larp-gpu/src/meshemu/) | Corner job indexing and conversion shaders; the fallback argument window is in [`draw/mesh_window.rs`](crates/larp-gpu/src/draw/mesh_window.rs). |
| [`tools/pascal-corner/`](tools/pascal-corner/) | Adaptive proxy, converter and Windows launcher. |
| [`tools/pascal/`](tools/pascal/) and [`tools/measure/`](tools/measure/) | Pascal archive inspection and performance analysis. |
| [`docs/`](docs/) | Setup, troubleshooting and contributor documentation; Pascal notes are in [`docs/pascal/`](docs/pascal/). |

The root [Cargo workspace](Cargo.toml) keeps shared build configuration in one place. See the [architecture guide](docs/architecture.md) for crate and module boundaries.

## Corner diagnostics

Look under `logs\` in the data root for the newest console log. The proxy writes `meshemu\meshemu.log` beside the executable.

| Log entry | How to read it |
|---|---|
| `GPU route cost sampling=1` | Selective GPU timing is enabled. Full profiling can stay off. |
| `GPU route samples` | Completed samples for each route. These are not draw counts. |
| `cost route` | A winner changed. 0 means Corner, 1 means Hybrid and 2 means Visibility. An unsampled route can show 0.00 µs. |
| `stalePSO` / `staleSig` | The proxy detected recycled object addresses and rejected stale metadata. |
| `incompatible` / `notReady` | Root layouts differed or the Corner pipeline was unavailable. |
| `dropped` | Cumulative skipped calls. Compare readings several seconds apart. |

The Adaptive session reached 15,729,556 direct and 65,732,634 indirect Corner calls with zero proxy drops at the recorded checkpoint. This counter does not rule out missing geometry or lighting artifacts. For troubleshooting, set `LARP_ROUTE_COST` to `0` in the launcher's environment map to use the previous routing rules.

## Quick start

To run Adaptive, start with a separate copy of the Pascal runtime. The source ZIP requires a build. Back up your settings and saves. Close the running game before replacing the runtime files.

1. [Build](#build-from-source) the executable and proxy together. Put both beside the existing `meshemu` directory. Only replace the **app-local** DLL.
2. Copy [Run Game Pascal.cmd](tools/pascal-corner/Run%20Game%20Pascal.cmd) and [Start-Pascal.ps1](tools/pascal-corner/Start-Pascal.ps1) beside `larp.exe`. Double-click the CMD file and enter the game folder or executable path.
3. For the reference picture settings, start with a fresh settings file or choose **default** in F10. The launcher leaves saved picture settings in place. Check the log for the actual render size, upscaler and frame generation state.

To keep an existing data folder and warm cache, pass the directory **containing** `data` and `cache` as `-DataRoot`. Without it the launcher uses the runtime directory. Use PowerShell from the repository root, replacing the example paths.

```powershell
$run = @{
    Runtime  = 'D:\Pascal\bin'
    DataRoot = 'D:\Pascal'
    Game     = 'D:\Games\MyGame'
}
.\tools\pascal-corner\Start-Pascal.ps1 @run -CheckOnly
.\tools\pascal-corner\Start-Pascal.ps1 @run
```

`-CheckOnly` checks the layout without launching. Add `-Measure` to a normal launch for per-pass GPU timings. Detailed profiling can affect frame time and writes reports under `runs`. Keep it off for ordinary play.

## Build from source

Use an **x64 Native Tools Command Prompt for VS 2022** with the Windows SDK, MSVC, MASM, Rust via rustup and `dxc.exe` on PATH. Build the bundled converter separately with `cargo build --manifest-path tools/pascal-corner/conv/Cargo.toml --release --locked` and copy `tools/pascal-corner/conv/target/release/meshemu-conv.exe` to `meshemu/tools/` with the DXC runtime. The toolchain is pinned in [rust-toolchain.toml](rust-toolchain.toml). The proxy regression test also uses Node.js.

```bat
cargo build --locked --release -p larp
call tools\pascal-corner\proxy\build.cmd
call tools\pascal-corner\proxy\test.cmd
```

| Build output | Destination inside your runtime |
|---|---|
| `target\release\larp.exe` | `larp.exe` |
| `tools\pascal-corner\proxy\out\d3d12.dll` | `d3d12.dll` |
| Compatible converter and its dependencies | `meshemu\tools\meshemu-conv.exe` and adjacent libraries |
| Local conversion cache | `meshemu\cache\` |
| Local shader replacements | `shader-replace\` or pass `-ShaderPack` |
| Optional FidelityFX libraries | `fsr\` |

For a fresh runtime, see [LarpCity prerequisites](README.upstream.md#building-from-source) and the [Meshemu converter build](https://github.com/cicicitroen/pascal-gtx10/tree/c9ebe03ae821de851b0ec4f6c7a3b1228426157f/meshemu). Use the proxy built here after preparing the converter. In `meshemu\`, create an empty `corner.txt` and a plain ASCII `batch.txt` containing `64 64`. Keep any existing local `world` and `visibility` conversions. Without matching converted shaders, some passes will fall back or skip. The two build commands alone cannot reproduce the reference shader cache.

### Optional shader pack merge

[Pack preparation](tools/pascal063/README.md) · [Earlier NoMesh integration](docs/pascal-corner-nomesh-070.md) · [Merge script](tools/pascal-corner/merge.cjs)

With Node.js 22+ on Windows, use an existing Pascal pack as the base and a local NoMesh 0.8.5 pack as the donor. Choose a new output directory outside both inputs.

```powershell
node tools/pascal-corner/merge.cjs .\donor .\base .\merged (Get-Command dxc.exe).Source
```

The script compares DXIL resource tables, group sizes, ray-query use and metadata. Its instruction-count heuristic cannot predict GPU speed or guarantee identical pixels. Review `merged\shader-merge.json` before using the merged pack. The reference package had 104 accepted replacements. No precompiled game shaders are distributed here.

## Environment variables

<!-- BEGIN GENERATED ENVIRONMENT TABLES -->

The tables below cover **432 variables and compatibility aliases**. Defaults are the reader's defaults, not launcher presets. Exact behavior can depend on the driver, hardware, title build, features and saved settings.

**For A/B tests:** keep image quality, output and internal resolution, cache state, driver and runtime fixed. Disable capture/validation and do not count generated frames as title FPS. “No isolated result” is not a measurement of zero cost. See [setting precedence](docs/environment-variables.md#2-environment-variables-larp_) and the [supplemental registry](docs/environment-extra.md).

### Pascal and frame-time controls

| Variable | Values | Default | What it does | Performance impact |
|---|---|---|---|---|
| `LARP_RESOLUTION` | `<WxH>`, `4k`/`2160p`, `1440p`, `1080p`, `936p`, `720p` | title default | Selects the output size at startup (`3840x2160`, `2560x1440`, `1920x1080`, `1664x936`, `1280x720`; lowers Series X VRAM usage below 4K while auto-patching the UI pool). | GPU work and memory depend on resolution; keep output and internal sizes fixed in A/B. |
| `LARP_UPSCALER` | `off`, `dlss`, `fsr`, `dittosr` (or `0`..`3`, in that order) | unset: DLSS where ready, else FSR where ready, else the title's own | What answers the title's upscaler (wins over `settings.ini`). | Changes the upscale implementation and its GPU cost, and may change internal resolution or visual output. |
| `LARP_UPSCALER_SCALE` | `native`, `ultra quality`, `quality`, `balanced`, `performance`, `ultra performance`, or `0.33` .. `1.0` | `performance` (`0.5`) | Render size while DLSS, FSR or DittoSR upscales, each side as a part of the output's: `native` 1, `ultra quality` 0.77, `quality` 0.667, `balanced` 0.58, `performance` 0.5, `ultra performance` 0.333 (any case). | Lower internal resolution can reduce pixel shading and render-target traffic, at a quality cost; not all passes follow it. |
| `LARP_TEXTURE_DETAIL` | `full`, `1 level down`, `2 levels down` (or `0`, `1`, `2`) | `full` (`0`) | Streamed textures one or two levels coarser than the title asks for, at every distance — for a card whose memory fills. | Coarser texture mips can reduce VRAM pressure and streaming work at a visible detail cost. |
| `LARP_MESH_CORNER` | `1` | off | Enables the experimental Meshemu corner path for eligible indirect mesh calls, including calls with a GPU count buffer. | Can reduce conversion dispatches on eligible paths; depends on the proxy and command sequence. No universal FPS prediction. |
| `LARP_MESH_SPLIT` | `0`, `1`, or comma-separated mesh shader hashes | `fd08d25a8c755b78` | Selects the experimental index-only path for eligible direct and single-record indirect mesh draws. | Trades geometry export bandwidth for vertex recomputation. Compare compute + draw and image before enabling broadly. |
| `LARP_MESH_PADDED` | Any present value | Unset | Forces padded geometry instead of the eligible indexed-mesh fallback paths. | Can change geometry work, scratch use and frame time. Diagnostic A/B only. |
| `LARP_ASYNC_COMPUTE` | `0`, `1` | `0` | Enables the experimental native compute queue when set to `1`. | Experimental GPU overlap; can improve, regress or destabilize a scene. Compare same-route A/B. |
| `LARP_MESH_AB` | Comma-separated mesh hashes (16 hex digits each) | off | Profiles up to 12 paired draws of the selected Pascal mesh programs. | Runs and compares both paths on selected draws, with extra copies and timing. Not a normal FPS measurement. |
| `LARP_MESH_COUNTS` | 1 | Off | Counts requested, accepted, empty and changed mesh arguments, separating lookahead. | GPU atomics and logging distort timed A/B. |
| `LARP_CARD_TIMES` | `0`, `1` | unset (off) | `1` records GPU timestamps and logs time by kind of work in `play.log`. | Adds GPU timestamps and per-category logging. Reported GPU timings are for attribution, not an uninstrumented FPS run. |
| `LARP_PRELOAD_THREADS` | `low`, `medium`/`med`, `high`, `max`/`full`, `<1..32>` | by processors and memory | Worker thread count for background shader/pipeline compilation. | More workers can shorten cold compilation but raise CPU contention and RAM in play. |
| `LARP_PRELOAD_THREADS_MENU` | `low`, `medium`/`med`, `high`, `max`/`full`, `<1..32>` | same as the menu default, or `LARP_PRELOAD_THREADS` when set | Overrides the compiler worker count while the game is held at its menu, with a floor of the in-game count. | Changes load-time pipeline throughput and peak CPU/RAM while held at the menu; separate from gameplay worker count. |
| `LARP_DEFER_LISTS` | 0/off, 1/on, auto | On when available | Records thin lists for later translation; auto can adapt who translates them. | CPU scheduling and GPU feed may change; verify on the same route. |
| `LARP_THIN_THREADS` | Worker count | By CPU count | Overrides deferred-list translator workers. | Trades translation throughput for CPU contention. |
| `LARP_DSTORAGE_WORKERS` | `<1..64>` (clamped) | logical processors (`available_parallelism()`, 4 if undetermined), capped by installed memory (`4` up to 16 GiB, `6` up to 24 GiB, `12` up to 32 GiB, `16` up to 64 GiB, `24` above, `8` if unknown) | Worker thread count for DirectStorage decompression (unset default shares RAM safely alongside concurrent pipeline compilation and staging buffers; explicit values are not RAM-capped). | Controls streaming throughput versus RAM or CPU contention; check loading and frame-time tails. |
| `LARP_DSTORAGE_STAGING_MB` | `<16..512>` (clamped) | `32` (the title's requested size when unset) | DirectStorage staging buffer size in MiB for fast NVMe drives. | Controls streaming throughput versus RAM or CPU contention; check loading and frame-time tails. |
| `LARP_DSTORAGE_CACHE_GB` | GiB | 256 GiB (disk-space guard also applies) | Sets the persistent decompression cache capacity. | Disk use and warm streaming; no inherent rendering speed-up. |
| `LARP_PIPELINE_BLOBS` | `0`, `1` | `1` | `0` keeps no compiled pipelines on disk (`pipelines\blobs-*`) and loads none from there: every pipeline is compiled anew each run, while the lists of earlier runs' pipelines are kept. | Disabling disk blobs forces recompilation across runs; can increase warm-start time and compilation hitches. |
| `LARP_ALIAS_SHARE` | `0`, `off`, `false`, `no` / `1`, `on`, `true`, `yes` | auto (`1` when DXGI local budget < 10 GiB, else `0`) | Controls whether host copies of the title's render-target alias pool share heap memory. | Shares VRAM for render targets. Upstream notes about 1–1.5 GiB saved on some 8–10 GiB cards; check alias artifacts. |
| `LARP_RESIDENCY_ALIAS_POOL` | `0`, `off`, `false`, `no` to disable (takes effect on restart) | on | On cards with a budget under 10 GiB, also gives the shared alias pool's heap (the title's render targets and depth buffers placed in one heap) the `HIGH` residency priority that committed render targets get. | On eligible low-budget cards, protects the shared target heap from eviction; changes stutter under VRAM pressure. |

### Complete reference by subsystem

<details>
<summary>Input, Mouse &amp; DualSense (18)</summary>

| Variable | Values | Default | What it does | Performance impact |
|---|---|---|---|---|
| `LARP_CONTROLS` | `auto`, `mnk`, `pad` | `auto` | `mnk` forces PC Mouse & Keyboard mode; `pad` disables Raw Input mouse capture; `auto` uses KB+M until a gamepad is used. | Input preference; no direct rendering throughput change expected. |
| `LARP_SDL_PATH` | Folder containing `SDL3.dll` | Folder containing `larp.exe` | Sets where the optional SDL controller backend looks for its DLL. See the [controller guide](docs/controls-and-input.md) for SDL and native DualSense support. | Input preference; no direct rendering throughput change expected. |
| `LARP_CONTROLS_INI` | `<path>` | unset (searched) | Explicit path tried first (surrounding spaces and quotes are dropped). The first readable file wins, including an empty one. If the explicit path is unset or unreadable, LarpCity searches the Larp root, `data\7952987A\` under that root, the folder containing `larp.exe`, the working directory, and the folder containing the title's active `settings.ini`. The last location follows `LARP_DATA_DIR`; duplicate folders are tried once. | Input preference; no direct rendering throughput change expected. |
| `LARP_MOUSE_SENS` | float (e.g. `1.0`, `1.5`) | `1.0` | Mouse look sensitivity multiplier (can also be set in `controls.ini`). | Input preference; no direct rendering throughput change expected. |
| `LARP_MOUSE_INVERT_Y` | `0`, `1` | `0` | Inverts vertical mouse look when `1`. | Input preference; no direct rendering throughput change expected. |
| `LARP_WHEEL_SCROLL_INVERT` | `0`, `1` | `0` | Inverts scroll-wheel weapon/radio cycling direction. | Input preference; no direct rendering throughput change expected. |
| `LARP_VEHICLE_AUTO_CENTER` | `1`/`on`, `auto`, `0`/`off` | `1` (on) | `0` keeps the vehicle camera where you left it (no auto-center); `auto` holds it free for 1.5 s after mouse motion, then auto-centers smoothly (build 1.0.2.1). Also `vehicle_auto_center` in `controls.ini`. | Input preference; no direct rendering throughput change expected. |
| `LARP_KEYBOARD_DRIVING` | `0`, `1` | `1` in Classic PC, `0` otherwise | At the wheel, W / S are gas / brake, A / D steer, Space is the handbrake, and Shift / Ctrl lean (build 1.0.2.1). Also `keyboard_driving` in `controls.ini`. | Input preference; no direct rendering throughput change expected. |
| `LARP_PROMPTS` | `auto`, `playstation`, `nintendo`, `keys`, `xbox` | `auto` | In-game button icon style. `auto` with `LARP_CONTROLS=auto` follows the last device used (key caps for keyboard/mouse, PlayStation symbols for a DualSense/DS4, Nintendo labels for an SDL Switch Pro or paired Joy-Con, otherwise Xbox), switching prompts already on screen; with `LARP_CONTROLS=mnk`/`pad` it is chosen once at start (key caps with `mnk` or when no controller is connected, PlayStation symbols if a DualSense/DS4 is connected, otherwise Xbox); `nintendo` (aliases `switch`, `switch-pro`) forces Nintendo labels; `keys` = PC keyboard key caps. | Input preference; no direct rendering throughput change expected. |
| `LARP_DS_TRIGGERS` | `0`/`off`, `1`/`on`, `2`, `3` | auto (active while a PS pad is connected, including late-connected pads) | `1` forces the title's native PS5 adaptive triggers (`ps5_trigger`), dynamic light bar, R2 vehicle throttle notch, and PS5 rumble curve (build 1.0.2.1); `0` disables all hooks; `2` fixed strong test; `3` PS5 preset demo. Triggers are automatically released (`0x05`) and motors stopped on exit. | Input preference; no direct rendering throughput change expected. |
| `LARP_DS_TRIGGER_STRENGTH` | `strong`, `medium`, `weak`, `off` | `strong` | Live adaptive-trigger force intensity scaling, matching the console trigger effect intensity setting. Also adjustable live in `F10 → Controls`. | Input preference; no direct rendering throughput change expected. |
| `LARP_DS_TRIGGER_RUMBLE` | `wall` | dynamic vibration (`0x26`) | Scalar trigger rumble fallback style: default uses dynamic 28–80 Hz vibration (`0x26`); set `wall` for rigid feedback (`0x21`). | Input preference; no direct rendering throughput change expected. |
| `LARP_DS_LIGHTBAR` | `#RRGGBB`, `off`, `blue`, `red`, `amber`, `magenta`, `white` | dynamic (title-controlled) | Overrides the DualSense LED lightbar with a fixed color (or `off` to disable the LED); leave unset to follow the title's live PS5 light bar (police lights, character colors). Also adjustable live in `F10 → Controls`. | Input preference; no direct rendering throughput change expected. |
| `LARP_DS_TOUCHPAD` | `0`/`off`, `map`, `1`/`on`/`auto`, `split` | `auto` (map pan/pinch + gameplay D-pad swipes) | PlayStation capacitive touchpad features over native HID (DualSense USB `0x01`/BT `0x31` and DualShock 4 USB `0x01`/BT `0x11`). `auto`/`on`: world-map 1-finger pan and 2-finger pinch-zoom (build 1.0.2.1) plus gameplay 4-direction D-pad swipes; `map`: map pan/pinch only; `split`: also maps right-half touchpad clicks to `Menu` while left-half clicks stay `View`; `0`/`off`: disables capacitive gestures (physical click stays `View`). | Input preference; no direct rendering throughput change expected. |
| `LARP_DS_HAPTICS` | `0`/`off`, `1`/`on` | auto (starts when a PS pad is connected, including late-connected pads) | Routes the title's `PadHaptics` mixer submix to channels 3–4 (the actuators) of the 4-channel USB DualSense audio endpoint via WASAPI (build 1.0.2.1). Channels 1–2 are zeroed, so the DualSense built-in speaker stays silent. Also toggleable in `F10 → Controls`. | Audio processing or endpoint behavior; measure audio CPU and underruns, not just FPS. |
| `LARP_HAPTICS_GAIN_DB` | float dB, `-24` to `+24` | `8.0` | Gain in dB applied to the `PadHaptics` USB actuator stream; a value outside the range is clamped to it. Also adjustable live (`0` to `+14 dB`) in `F10 → Controls`. | Audio processing or endpoint behavior; measure audio CPU and underruns, not just FPS. |
| `LARP_HAPTICS_LOG` | `0`, `1` | `0` | Logs `PadHaptics` mixer frame rates, drops, and peak levels every 5 seconds. | Adds tracing, checks or readbacks; keep off for normal performance runs unless required to diagnose. |
| `LARP_PAD_EFFECTS_LOG` | `0`, `1` | `0` | Logs PS5 R2 vehicle throttle notch state transitions. | Adds tracing, checks or readbacks; keep off for normal performance runs unless required to diagnose. |

</details>

<details>
<summary>Display, HDR, Upscaling &amp; Frame Generation (52)</summary>

| Variable | Values | Default | What it does | Performance impact |
|---|---|---|---|---|
| `LARP_RESOLUTION` | `<WxH>`, `4k`/`2160p`, `1440p`, `1080p`, `936p`, `720p` | title default | Selects the output size at startup (`3840x2160`, `2560x1440`, `1920x1080`, `1664x936`, `1280x720`; lowers Series X VRAM usage below 4K while auto-patching the UI pool). On retail build 1.0.2.1, `3440x1440`, `3840x1200`, and `5120x1440` enable native ultrawide output. These sizes are also available under F10 → Picture → Resolution and as `resolution` in `settings.ini`. `LARP_NATIVE_OUTPUT` and `LARP_NATIVE_SIZE` take precedence, in that order. | GPU work and memory depend on resolution; keep output and internal sizes fixed in A/B. |
| `LARP_DISPLAY_MODE` | `windowed`, `borderless` (`fullscreen`/`exclusive`/`borderless-fullscreen` also accepted, all as borderless) | `windowed` | Enters borderless — a frameless window covering its monitor — at startup. `fullscreen` is not a separate exclusive mode: it posts the same borderless switch as `borderless`. | Output mode can affect composition, latency or VRAM; not a universal FPS gain. |
| `LARP_FRAME_RATE` | `30`, `40`, `60`, or `<1..1000>` | unset (title's own) | Frame-rate cap the title aims for (the frame interval it asks for and the least step of its game clock). Wins over `settings.ini`. | Changes the title pacing cap and game-clock step, not rendering capacity. Keep fixed in A/B. |
| `LARP_NO_TEARING` | `1`, `on`, `true` | unset (off) | Disables `DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING` and `DXGI_PRESENT_ALLOW_TEARING` even when the OS/driver supports them. Use when focused borderless/direct-flip presentation shows a tear band; leave unset when relying on VRR. Does not change the frame-rate cap. | Output mode can affect composition, latency or VRAM; not a universal FPS gain. |
| `LARP_DARK_TITLE` | `auto`, `1`, `0` | `auto` | Applies Windows 10/11 dark title bar (`auto` follows system theme). | Appearance adjustment; no isolated performance result. |
| `LARP_SKIP_INTRO` | `0`, `1` | `0` | Skips the intro movie at start (the 3840x2160, 450-frame first movie), straight to the menu. No later movie is skipped. | Skips media work, so it can shorten startup/menu time but is not a gameplay FPS change. |
| `LARP_SKIP_BINK` | `0`, `1`, `all` | `0` | Skips Bink movies: `1` those that play once (logos, intros), `all` the looping ones too (menu backgrounds, which then stay dark). Movies looked up by `GetProcAddress` are not wrapped. | Skips media work, so it can shorten startup/menu time but is not a gameplay FPS change. |
| `LARP_EXPOSURE` | `-2.0` .. `+2.0` | `0.0` | Live brightness offset in EV (also adjustable live in the `F10` menu). The `F10` menu's choices step by `0.25` between `-1.0` and `+1.0` and by `0.5` beyond; the variable takes any value in range, e.g. `0.1`. | Appearance adjustment; no isolated performance result. |
| `LARP_HDR` | `0`, `1` (or `off`, `on`) | `0` | Enables native HDR10 (`DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020`) when Windows HDR is on; the title is told the display's luminance and makes its own HDR picture. Also the `F10` **HDR10 output** row (`hdr` in `settings.ini`); takes effect at the next start. | Output mode can affect composition, latency or VRAM; not a universal FPS gain. |
| `LARP_HDR_MAX_NITS` | `200..10000` | EDID | Overrides display peak luminance reported to the title in HDR10 mode, which its HDR tone mapping aims at. Also the `F10` **HDR peak brightness (nits)** row (`hdr_peak_nits`); takes effect at the next start. | Appearance adjustment; no isolated performance result. |
| `LARP_HDR_PAPER_WHITE` | `80..500` | `150` | SDR HUD / UI brightness in nits when HDR10 is on. Also the `F10` **HDR paper white (nits)** row (`hdr_paper_white`), which changes it while playing. | Appearance adjustment; no isolated performance result. |
| `LARP_MFG_UNLOCKER` | `0`, `1` *(or `true`, `on`)* | `0` | Enables the built-in native MFG unlocker (`2x`–`6x` on RTX 40 Ada with DLSS-G 310.1+/310.7+ / OTA `.bin` and RTX 50 Blackwell) and loads an external `winmm.dll` / `MFGUnlocker.dll` from `<exe>\mfg\`, `<exe>\..\mfg\`, `%LOCALAPPDATA%\larp\{mfg,mfg-unlocker}\`, `%LOCALAPPDATA%\darner\{mfg,mfg-unlocker}\`, or `<exe>\winmm.dll` before D3D12/Streamline init if present (also the `F10` **MFG Unlocker** toggle: **Frames** tab, under *Compatibility mods*). With `LARP_FG_BACKEND` unset, picks `streamline` automatically when both an external unlocker DLL and Streamline files are found; skips loading the external DLL if Streamline files are missing to avoid NGX `0xBAD00001`. On RTX 20/30, an external unlocker's NGX detours can break DLSS SuperSampling (`0xBAD00004`, `#818`/`#1080`) while Streamline FG still works; a one-shot warning is logged. Unset is not `0`: an MFG Unlocker found in larp's own folder (`<exe>\winmm.dll`, `<exe>\mfg\`, `<exe>\..\mfg\`; known by its version resource, not its name) is used as with `1`, and OptiScaler beside `larp.exe` with `FGInput=dlssg` picks the Streamline backend; `0` (`false`, `off`, `no`) keeps an unlocker that was not asked for out. Setup: [setup-and-quickstart.md](docs/setup-and-quickstart.md#6-mfg-unlocker-and-streamline-dlss-frame-generation), [frame-generation.md](docs/frame-generation.md). | Frame-generation/backend choice changes GPU work and presentation; generated frames are not new title frames. |
| `LARP_DLSS_LOG` | `0`, `1` | `0` | For `1`, include NVIDIA NGX library log messages in `play.log` at info level (also works in ordinary release builds). | Adds tracing, checks or readbacks; keep off for normal performance runs unless required to diagnose. |
| `LARP_MFG_UNLOCKER_DLL` | `<path>` | unset | Explicit path to an external MFG Unlocker DLL (`winmm.dll` or `MFGUnlocker.dll`). Setting this alone enables loading even without `LARP_MFG_UNLOCKER=1` and warns if the path is missing. | Frame-generation/backend choice changes GPU work and presentation; generated frames are not new title frames. |
| `LARP_CVV` | `0`, `1`, `off`, `on` | `0` (`off`) | Opt-in NVIDIA NVAPI CPU-Visible VRAM (CVV) for NVIDIA GPUs with Resizable BAR / expanded BAR1 (> 256 MiB) when D3D12 `GPU_UPLOAD` is unavailable (e.g. RTX 20 Turing or Windows 10 / pre-24H2 RTX 30/40/50; also toggleable in `F10` -> `nvapi_cvv`, applies on next start). | Uses CPU-visible VRAM where supported. Changes upload path and VRAM use; not a universal Pascal setting. |
| `LARP_UPSCALER` | `off`, `dlss`, `fsr`, `dittosr` (or `0`..`3`, in that order) | unset: DLSS where ready, else FSR where ready, else the title's own | What answers the title's upscaler (wins over `settings.ini`). `off`/`0` leaves the title's own upscaler unhooked. | Changes the upscale implementation and its GPU cost, and may change internal resolution or visual output. |
| `LARP_UPSCALER_SCALE` | `native`, `ultra quality`, `quality`, `balanced`, `performance`, `ultra performance`, or `0.33` .. `1.0` | `performance` (`0.5`) | Render size while DLSS, FSR or DittoSR upscales, each side as a part of the output's: `native` 1, `ultra quality` 0.77, `quality` 0.667, `balanced` 0.58, `performance` 0.5, `ultra performance` 0.333 (any case). Wins over `upscaler_mode` in `settings.ini` (the `F10` row is then fixed). A value it cannot read is warned about in the log and not used. | Lower internal resolution can reduce pixel shading and render-target traffic, at a quality cost; not all passes follow it. |
| `LARP_SHARPENING` | `off`, or `<0..1>` | `off` (`0`) | Sharpening of the upscaled picture: FSR's own under FSR, NVIDIA Image Scaling's under DLSS, none with the title's own upscaler. | Changes upscaling/quality cost and can change internal resolution or GPU bandwidth; rerun visual A/B. |
| `LARP_FRAME_GENERATION` | `off`, `2x`..`6x` (or `0`..`6`) | `off` | Pictures generated between the title's frames: the numbers map `0` off, `1`/`2` → 2x, `3` → 3x, `4` → 4x, `5` → 5x, `6` → 6x. Needs DLSS, FSR or DittoSR upscaling (and see `LARP_FRAME_GENERATOR` for what generates them). | Frame-generation/backend choice changes GPU work and presentation; generated frames are not new title frames. |
| `LARP_REFLEX` | `off`, `on`, `boost` | `on` | NVIDIA Reflex low-latency mode: the driver starts each frame's game tick as late as the card can take the frame; `boost` also holds the card at its highest clock. (Distinct from `LARP_REFLEX_SLEEP` below.) | Changes latency/queue depth or synchronization; measure intervals and latency independently of FPS. |
| `LARP_TEXTURE_DETAIL` | `full`, `1 level down`, `2 levels down` (or `0`, `1`, `2`) | `full` (`0`) | Streamed textures one or two levels coarser than the title asks for, at every distance — for a card whose memory fills. | Coarser texture mips can reduce VRAM pressure and streaming work at a visible detail cost. |
| `LARP_HUD_PLACEMENT` | `centered`, `screen edges` | `centered` | Experimental radar placement on native ultrawide output. | Appearance adjustment; no isolated performance result. |
| `LARP_HUD_SCALE` | `50%`, `75%`, `100%`, `125%`, `150%` | `100%` | Experimental radar size, anchored at the bottom left. | Appearance adjustment; no isolated performance result. |
| `LARP_FRAME_GENERATOR` | `dlss`, `fsr`, `mvfg`, `ditto` (or `1`..`4`, in that order) | unset: DLSS where it can generate, else FSR | What generates the frames between the title's (also the `F10` **Frame generator** row; the variable wins over it): NVIDIA DLSS frame generation, AMD FSR's, MVFG (the layer's own, any card) or DittoSR's. A generator named here is not replaced when it fails: frame generation then stays off for the run. | Frame-generation/backend choice changes GPU work and presentation; generated frames are not new title frames. |
| `LARP_FG_HUDLESS` | `0`, `off`, `false`, `no` to disable | on | Frame generation excludes the title's interface (DLSS-G `HUDLess` / FSR `HUDLessColor`) by capturing the frame before the UI composite. Set to `0` only if that capture misbehaves; frame generation then works as before it existed. | Frame-generation/backend choice changes GPU work and presentation; generated frames are not new title frames. |
| `LARP_FG_PACE_MADE` | `0` to disable | on | Frame generation paces the shown frames from when the GPU has made the first generated one, not from the title's present. Before, the generated frame reached the screen a generation's GPU time late while the title's own frame kept its slot, so the gaps alternated short and long (judder at an even frame count). `0` restores the old timing. | Frame-generation/backend choice changes GPU work and presentation; generated frames are not new title frames. |
| `LARP_FG_MIDFRAME` | `0`, `1` | on under Wine, off on Windows | Closed-loop GPU-work-midpoint pacing for 2x frame generation on the single graphics queue: when GPU-bound, inserts the waiting title picture halfway through the next frame's graphics command-list submissions and self-calibrates the split point from GPU fence completion intervals so generated and real presents land evenly instead of pairing on single-queue drivers (e.g. RADV `queueCount=1`). `0` disables; `1` opts in on native Windows. | Frame-generation/backend choice changes GPU work and presentation; generated frames are not new title frames. |
| `LARP_FG_BACKEND` | `ngx`, `streamline` (`sl`) | `ngx` | Backend of DLSS frame generation. `ngx` is larp's own path (Windows and Wine alike). `streamline` is opt-in: NVIDIA Streamline (`sl.interposer.dll` + `sl.dlss_g`/`sl.reflex`/`sl.pcl`/`sl.common`, `nvngx_dlssg.dll`) is loaded before the device, the direct queue and swap chain are made through its proxies, and DLSS-G generates and paces frames at each present; Reflex then goes through Streamline. Without it, nothing of Streamline is loaded (except when it is picked for `LARP_MFG_UNLOCKER`, see there; setting this variable, to `ngx` too, always wins over that pick). Anything missing: a warning and the plain present. | Frame-generation/backend choice changes GPU work and presentation; generated frames are not new title frames. |
| `LARP_STREAMLINE_DIR` | `<path>` | first holding `sl.interposer.dll` of `<exe>\streamline`, `<exe>\dlss`, `LARP_DLSS_PATH` | Streamline's folder (`LARP_FG_BACKEND=streamline`, or the automatic pick for `LARP_MFG_UNLOCKER`). | Frame-generation/backend choice changes GPU work and presentation; generated frames are not new title frames. |
| `LARP_STREAMLINE_VERIFY` | `0` to skip | on | Authenticode signature check of `sl.interposer.dll` before it is loaded (Streamline backend only). | Adds tracing, checks or readbacks; keep off for normal performance runs unless required to diagnose. |
| `LARP_STREAMLINE_LOG` | `<folder>` | unset | Streamline's own verbose log in that folder (Streamline backend only). | Adds tracing, checks or readbacks; keep off for normal performance runs unless required to diagnose. |
| `LARP_SL_BUFFERS` | `2..8` | `4` | Back buffers of the swap chain while Streamline owns it (Streamline backend only). | Adds tracing, checks or readbacks; keep off for normal performance runs unless required to diagnose. |
| `LARP_SLFG_NO_CAMERA` | `0`, `1` | `0` | Streamline backend only. `1` gives DLSS-G identity clip-to-clip transforms and a camera at the origin instead of the title's camera, as v1.2.5 to v1.3.0-rc.1 did (#590). For comparing only: with it, a driven car's bumper and wheels can flicker in generated frames (#3838). The log's `Streamline: the first frame with depth and motion vectors tagged` line says `camera=true` when the title's camera is used. | Frame-generation/backend choice changes GPU work and presentation; generated frames are not new title frames. |
| `LARP_DLSS_PATH` | `<folder>` | unset (`dlss\` beside `larp.exe` if present; the launchers set `bin\dlss`) | The model folder: where NGX looks for DLSS's models (`nvngx_dlss.dll`, and `nvngx_dlssg.dll` for DLSS frame generation) after `larp.exe`'s own folder. Also one of the folders Streamline is looked for in (`LARP_STREAMLINE_DIR`). When Streamline is used, this folder is also passed to Streamline as a plugin/NGX search path, so `nvngx_dlss.dll` can stay here rather than being copied into the Streamline folder (#1080, #1250). | Selects an optional backend DLL version/path. Any timing difference is backend-dependent. |
| `LARP_DLSS_PRESET` | `A`..`O` (or `0`..`15`; `0` is NGX's default) | `M` | The DLSS model preset asked of NGX (its render-preset hint), e.g. `K`, `L` or `M` for the transformer models (with a recent `nvngx_dlss.dll`). NVIDIA's SDK header marks `A`..`I`, `N` and `O` as removed, deprecated or reverting to the DLL's default, so `J`..`M` are the useful ones. Applies to every quality mode (DLAA to Ultra Performance). Read once at startup, so a change needs a restart. Unset or blank asks `M`; any other value (an unknown letter, a negative number, a number above `15`) also asks `M`, with one warning in the log naming the value. | Changes upscaling/quality cost and can change internal resolution or GPU bandwidth; rerun visual A/B. |
| `LARP_FSR_PATH` | `<folder>` | unset (`fsr\` beside `larp.exe`) | Folder holding FSR's `amd_fidelityfx_loader_dx12.dll` for AMD FSR upscaling/frame generation. Unset with no `fsr\` folder beside `larp.exe`, FSR is unavailable. | Frame-generation/backend choice changes GPU work and presentation; generated frames are not new title frames. |
| `LARP_FSR_FG_VERSION` | version string or prefix (e.g. `3.1`, `3.1.6`, `4.0`) | unset (runtime newest, with automatic fallback to older offered providers on creation failure) | AMD FidelityFX frame-generation provider override (ignored by DittoSR). Selects the newest offered FG provider whose version equals or starts with `<value>.`, falling back to the unpinned runtime default if the pinned provider fails creation. When unset, if the default provider fails context creation (e.g. `FidelityFX 6` on 4.0.1 under RADV/Proton), larp automatically retries older offered FG providers in descending version order. | Frame-generation/backend choice changes GPU work and presentation; generated frames are not new title frames. |
| `LARP_REFLEX_SLEEP` | `0`, `off`, `false`, `no` to disable | `1` (on) | Controls whether `reflex::tick_begin()` calls the driver's pre-tick Reflex CPU sleep. Setting `0` skips only the pre-tick sleep while keeping Streamline Reflex and PCL frame markers active for DLSS Frame Generation. Not a free throughput switch: skipping the pre-tick sleep can keep ~1 additional frame queued on the host, trading input-to-photon latency for copy/graphics queue overlap (observed under Linux Proton / vkd3d-proton; native Windows untested). | Changes latency/queue depth or synchronization; measure intervals and latency independently of FPS. |
| `LARP_DITTOSR_PATH` | `<folder>` | `dittosr\` beside `larp.exe` | Folder holding DittoSR's `amd_fidelityfx_dx12.dll` (and its `dittosr.ini`): the upscaler `dittosr` and the frame generator `ditto` in the `F10` menu. DittoSR's frame generation is given the frame without the interface and the interface is put back over its frames unmoved (off with `LARP_FG_HUDLESS=0`). | Frame-generation/backend choice changes GPU work and presentation; generated frames are not new title frames. |
| `LARP_MOUSE_CAMERA` | `direct`, `1`, `native` / `stick`, `0`, `off` | `direct` (when MnK is on) | Direct 1:1 mouse camera (no stick deadzone/smoothing, automatic fallback in menus/wheels/non-1.0.2.1 builds), ported from Darner. Set to `stick` or `0` to restore right-stick mouse emulation; `LARP_MOUSE_CAMERA_SENS` sets radians per mouse count (default `0.0015`). | Input preference; no direct rendering throughput change expected. |
| `LARP_WALK_KEY` | key name(s), e.g. `G` | unset | Hold to walk: the left stick is shortened to `LARP_WALK_SCALE`. A `walk` binding wins, and Classic PC (the default profile) has one (`G`), so this is read only with Modern PC or a Custom layout without `walk`. | Input preference; no direct rendering throughput change expected. |
| `LARP_WALK_SCALE` | `0.1`-`0.95` | `0.4` | Left-stick length while the walk key is held (`walk_scale` in `controls.ini`). | Input preference; no direct rendering throughput change expected. |
| `LARP_LMB_MELEE` | `0`, `1` | `0` | On foot and unarmed, LMB also presses X (melee); never with a weapon. Needs build 1.0.2.1 (`lmb_melee`). | Input preference; no direct rendering throughput change expected. |
| `LARP_ADS_SENS` | `0.1`-`2.0` | `1.0` | Look sensitivity multiplier while aiming a weapon on foot, stick and direct camera (`ads_sensitivity`). Needs build 1.0.2.1. | Input preference; no direct rendering throughput change expected. |
| `LARP_STICK_DRAG_RANGE` | `50`-`5000` | `400` | Mouse counts from center to a full stick for the puzzle drag keys (`stick_drag_range`; keys `left_stick_drag` / `right_stick_drag`). | Input preference; no direct rendering throughput change expected. |
| `LARP_FLIGHT_MOUSE` | `1` to enable | off | In an aircraft's pilot seat, with flight keys bound (`flight_*`), the mouse flies pitch / roll instead of turning the camera (`flight_mouse`). Needs build 1.0.2.1. | Input preference; no direct rendering throughput change expected. |
| `LARP_MAP_MOUSE` | `0` to disable, `wheel` for the wheel only | on (mouse & keyboard) | Mouse on the world map: click = waypoint, drag = pan, wheel = zoom, right click = back. `wheel`: the mouse stays captured on the map (no cursor; moving it does nothing there), the map is moved with the keys, each wheel notch zooms as a trigger press does, and the buttons keep their usual pad buttons (LMB / RMB are the triggers, which zoom too). | Input preference; no direct rendering throughput change expected. |
| `LARP_WHEEL_RADIAL_PANELS` | `0`, `1` | `0` (off) | When `1` (or `wheel_radial_panels = 1` in `controls.ini`), scrolling the mouse wheel while the radial wheel is open steps panels (`LB` / `RB`) instead of sending D-pad Left / Right (#5304). | Input preference; no direct rendering throughput change expected. |
| `LARP_FIRST_PERSON` | `0`, `1` | `0` | The title's own first-person view (also the `F10` `first_person` row and `F7` in game). Game build 1.0.2.1 only. | Changes the visible scene or game behavior; not a comparable FPS optimization by itself. |
| `LARP_WEATHER_FIX` | `0`, `1` | `0` (off) | Experimental fix for the title's stuck weather (also the `F10` `weather_fix` row and `weather_fix` in `settings.ini`; the variable wins): clears expired weather holds, lets go of weather locks that scripts leave behind, and sets the season of the story chapter reached. Read once at start; one hook, placed only when every checked byte of the game's code is as expected. Game build 1.0.2.1 only; other builds are left untouched. `0` is the off switch. See [weather.md](docs/weather.md). | Changes the visible scene or game behavior; not a comparable FPS optimization by itself. |
| `LARP_PERF_OVERLAY` | `mini` or `small` (small panel); `1`, `medium` or any other value (medium panel); `0`, `off` or blank (no panel) | off | Shows the performance panel (frame rate/time and the layer's counters) from the start; `F9` toggles it in game. Case and surrounding spaces are ignored. Set and not blank, it fixes the `F10` menu's start panel row; blank, the row's saved choice is used. | Adds tracing, checks or readbacks; keep off for normal performance runs unless required to diagnose. |
| `LARP_STRETCH` | `0`, `1` | `0` (off) | `1` stretches the picture to the window instead of keeping its aspect with black letter/pillar-box bars on non-16:9 windows. | Output mode can affect composition, latency or VRAM; not a universal FPS gain. |

</details>

<details>
<summary>Audio (2)</summary>

| Variable | Values | Default | What it does | Performance impact |
|---|---|---|---|---|
| `LARP_DSP_REVERB` | `0`, `1` | `1` | Set `0` to bypass the CPU convolution reverb. Convolution streams pass their dry input through with the DSP command's gain ramp; useful for comparing audio stutter, but changes the sound. | Off saves CPU convolution work but changes audio. |
| `LARP_XMA_PRIORITY` | `-2` to `2` (Windows thread priority offset; clamped) | `1` (above normal) | Priority of the XMA audio decoder thread. Unset, it runs above normal. `0` keeps it at normal priority, for a CPU with enough cores that the decoder should stay out of the way of everything else. If the thread does not start, `play.log` says so and there is nothing to wake. | Audio processing or endpoint behavior; measure audio CPU and underruns, not just FPS. |

</details>

<details>
<summary>Mods, AMD Workarounds, Performance &amp; Diagnostics (100)</summary>

| Variable | Values | Default | What it does | Performance impact |
|---|---|---|---|---|
| `LARP_GAME_DIR` | `<folder>` | unset | The user's dump of the title. An empty value is as unset. | Settings/path or compatibility choice; timing can change indirectly through runtime, cache or mods. |
| `LARP_ALIAS_SHARE` | `0`, `off`, `false`, `no` / `1`, `on`, `true`, `yes` | auto (`1` when DXGI local budget < 10 GiB, else `0`) | Controls whether host copies of the title's render-target alias pool share heap memory. Sharing saves ~1–1.5 GiB of VRAM on 8–10 GiB cards, but can cause green/red fringes where water meets objects (#5320) or green/yellow blocks in Focus on Series S (#4307). Set `0` to give each alias-pool target its own memory when those artifacts appear. | Shares VRAM for render targets. Upstream notes about 1–1.5 GiB saved on some 8–10 GiB cards; check alias artifacts. |
| `LARP_CACHE_DIR` | `<folder>` | unset (`%LOCALAPPDATA%\larp\cache`) | Root for all derived data (translated shaders, pipeline cache, images). An empty value is as unset; the launchers set it next to `larp.exe`. | Settings/path or compatibility choice; timing can change indirectly through runtime, cache or mods. |
| `LARP_DATA_DIR` | `<folder>` | unset (`%LOCALAPPDATA%\larp\data`; without it `$XDG_DATA_HOME` or `~/.local/share`, then `larp/data`, keeping an existing `<cache base>/larp/data` until the new folder exists) | Root for persistent local storage — what titles write and must keep (saves, settings), kept separate from the cache, which may be deleted at any time. An empty value is as unset; the launchers set it next to `larp.exe`. | Settings/path or compatibility choice; timing can change indirectly through runtime, cache or mods. |
| `LARP_NO_MODS` | `0`, `1` | `0` | Skips loading `.dll`/`.asi` files from `mods\` when `1`. | Settings/path or compatibility choice; timing can change indirectly through runtime, cache or mods. |
| `LARP_PATCH_INSERTQ` | any switch word | on | On a CPU without SSE4a (Intel), each `insertq` the title runs becomes, where it first faults, a call to native code doing its work, instead of an exception emulated at every execution. `0` emulates every execution (for comparison). | CPU work or contention depends on workload; no portable percentage. |
| `LARP_ALLOW_NO_RT` | any switch word | off | Allows startup when DXR tier 0.0 would otherwise cause a ray-query refusal; host RT remains off and unsupported work can be dropped, causing incomplete rendering, stalls or crashes. Tier 1.0 already runs without host ray queries. The eligible Windows NVIDIA portable fallback can also allow non-DXR replacements. This option does not change the separate shader-capability check. | Compatibility override, not a tuning preset. Rendering may be incomplete with no host RT. |
| `LARP_TITLE_MEMORY` | `title`, `process` | `process` | What `XMemGetWorkingSetStatistics` tells the title it uses. `process`: everything the process has committed (larp's own memory included). `title`: only the title's own memory (its `XMemVirtualAlloc` reservations' committed pages, its default-allocator blocks and its physical pages); the `title memory:` info line then shows both. Another value is taken as `process`, with a warning. | Affects memory footprint, GPU residency and/or paging; check peak use, stutter and rendering correctness. |
| `LARP_HOST_NAME` | `<file name>` (e.g. `host.exe`) | unset | From the start of `run --execute` until the mods are loaded (a `winmm.dll` proxy beside `larp.exe`, MFG Unlocker, `mods\`; a library loaded early, such as NVIDIA's, can pull the proxy in on its own), the process' main module goes by this file name, in the same folder, for mods that only start in a host program they know (`GetModuleFileNameW(NULL)` in their `DllMain`). Put back right after, so larp's own path is unchanged. `winmm.dll` is delay-loaded, so a proxy beside `larp.exe` is loaded by full path at that point instead of at process start; the log and the run summary name the `winmm.dll` in use. | Settings/path or compatibility choice; timing can change indirectly through runtime, cache or mods. |
| `LARP_AGILITY` | `0` | unset (Agility SDK 1.620 from `bin\D3D12\`) | `0` runs on Windows' own D3D12 runtime instead of the bundled Agility SDK; buffer views then fall back to by-element. Without a `bin\D3D12\D3D12Core.dll`, or with one of another version, larp also asks Windows for that runtime or version. For bisecting `0x887A0005`. | Settings/path or compatibility choice; timing can change indirectly through runtime, cache or mods. |
| `LARP_TRAINER` | `0`, `1` | `0` | Maps Z-ROX shared controller-hold page at `0x5A52_4F58_0000`. | Settings/path or compatibility choice; timing can change indirectly through runtime, cache or mods. |
| `LARP_AMD_GLASS_PREPASS` | `0`, `1` | `0` | Keeps breakable-glass shader `cad3ecfdcdcf2a7d` on AMD GPUs when `1` (skipped by default on AMD to prevent `amdxc64` crash). | Translation/compatibility change; may affect compiled GPU work and image correctness. No blanket Pascal result. |
| `LARP_LEAVE_OUT` | `<hash1>,<hash2>` (optional `0x` prefix) | unset | Comma-separated 16-hex-char shader hashes whose pipelines should be skipped. Invalid non-empty entries are ignored and logged. | Changes the visible scene or game behavior; not a comparable FPS optimization by itself. |
| `LARP_PRELOAD_THREADS` | `low`, `medium`/`med`, `high`, `max`/`full`, `<1..32>` | by processors and memory | Worker thread count for background shader/pipeline compilation. Unset: 75% of the logical processors (2 to 24), and one per logical processor (2 to 24) while the game is held at its menu for the first compilation; both capped by installed memory (4 workers up to 16 GB, 6 up to 24 GB, 12 up to 32 GB, 16 up to 64 GB, 24 above). The named modes scale with the logical processors: `low` ¼ (min 1), `medium` ½ (min 2), `high` ¾ (clamped 2–24), `max` all (clamped 2–32); a number is clamped 1–32. A value here sets one count for both phases by default and is **not** memory-capped. `LARP_PRELOAD_CPU` is read as a fallback when this is unset. Each worker adds about 0.5 GB to `larp.exe` while compiling. | More workers can shorten cold compilation but raise CPU contention and RAM in play. |
| `LARP_PRELOAD_THREADS_MENU` | `low`, `medium`/`med`, `high`, `max`/`full`, `<1..32>` | same as the menu default, or `LARP_PRELOAD_THREADS` when set | Overrides the compiler worker count while the game is held at its menu, with a floor of the in-game count. For example, on Pascal use `LARP_PRELOAD_THREADS=2` and `LARP_PRELOAD_THREADS_MENU=6` to warm six pipelines at a time before play and leave two workers afterward. This explicit limit is not memory-capped. | Changes load-time pipeline throughput and peak CPU/RAM while held at the menu; separate from gameplay worker count. |
| `LARP_PIPELINE_HOLD_PRIORITY` | `below`, `normal` | `below` | Priority of the compilation workers while the game is held at its menu. `normal` competes with everything else running on the PC for the whole first compilation, for a gain of about 3% in the one measured pair of runs; after the hold the workers are always below normal. | Changes compilation, warm-start time, cache reuse, worker contention or RAM; compare cold and warm runs separately. |
| `LARP_PRELOAD` | `0`, `1` | `0` | Pipeline preload run: makes the pipelines earlier runs listed, saves the list and blobs, then exits before any input, so the next start's menu hold is short. `LARP_PRELOAD_FLUSH_S` (default `120`) is the longest wait for the blob writer before exiting; the run leaves as soon as every blob is written. | Changes compilation, warm-start time, cache reuse, worker contention or RAM; compare cold and warm runs separately. |
| `LARP_QUAD_PREWARM` | `0`, `1` | `0` | Also prewarms the quad sample mask variant (the dithered fade-in) of every pipeline that can take it, not only those an earlier run's draw asked a variant of; an unseen variant is otherwise not ready at its first fade-in draw, which is then drawn whole with its base pipeline until the workers have made it (by default) or waits for it to be compiled on the draw thread (0.3-1.8 s each, `LARP_QUAD_VARIANT_WAIT=1`). The prewarmed variants are kept resident like every quad mask variant made (paused below 4 GiB of Windows commit headroom), so they cost RAM. Opt-in because guessing variants caused real creations on warm starts (#109). | Trades extra startup compile time and RAM for fewer cold quad-variant stalls in play. |
| `LARP_WORKER_STACK_MB` | `0`, `<1..1024>` | `64` under Wine, Rust default elsewhere | Stack size of the pipeline worker threads. Under Wine, vkd3d-proton's DXIL to SPIR-V translation can recurse past the 2 MiB default. Reserved, not committed. `0` = Rust default (2 MiB). | Changes compilation, warm-start time, cache reuse, worker contention or RAM; compare cold and warm runs separately. |
| `LARP_GUARD_HOT` | `<ms>`, `0` | `20` under Wine, `0` elsewhere | A guarded memory block the title writes again within this time of its guarding stays unguarded that long and is re-copied at each refresh instead. Fewer write faults and protection changes, which are far more costly under Wine. `0` = off. | Trades protection faults for re-copying CPU-written pages. Wine behavior differs. |
| `LARP_WINE_NO_SPARSE` | `0`, `1` | `1` under Wine, `0` elsewhere | No reserved (tiled) buffers: ray tracing structure memory, the positions pool and streamed geometry buffers are made whole. Works around an NVIDIA driver GPU VA mapping failure under Proton + vkd3d-proton (`intermapRegisterDmaMapping: Failed to insert new mapping node`) that took the whole PC down. `0` = keep reserved buffers. | Affects memory footprint, GPU residency and/or paging; check peak use, stutter and rendering correctness. |
| `LARP_PIPELINE_CACHE_DIR` | `<folder>` | unset (`pipelines\` under `LARP_CACHE_DIR`) | Folder for the compiled pipeline cache only (`blobs-windows-v1-*`, `created-pipelines.bin`, `created-shaders.bin`, `quad-pipelines.txt`), e.g. on another drive; everything else stays under `LARP_CACHE_DIR`. Created if missing. Also `pipeline_cache_dir = <folder>` in `data\<title id>\settings.ini`; the variable wins over the file. A folder that cannot be created (or is inside the larp source tree) is reported with one warning and the default is used. Moving the folder does not move existing files: copy them, or the pipelines are compiled again. | Settings/path or compatibility choice; timing can change indirectly through runtime, cache or mods. |
| `LARP_CATALOG_MMAP` | `0`, `off`, `false`, `no` to disable | `1` (on) | Reads `created-pipelines.bin` and `created-shaders.bin` through a read-only memory mapping of their length at open, so startup does not copy either catalog into private memory. Records are parsed in place and only the compact key/hash index is kept. A torn last record (a run a kill cut short) is read from a private copy of the valid prefix, because the next save repairs the file by truncating it; a clean catalog is only appended to, which a mapping allows. `0` copies the whole files as before. The startup line `pipelines: those of the title's creations in earlier runs are queued` reports `catalog_bytes`, `catalog_mmap`, `listed`, `queued`, `ms`, and `peak_private_mib`/`peak_working_mib`. | Changes compilation, warm-start time, cache reuse, worker contention or RAM; compare cold and warm runs separately. |
| `LARP_PIPELINE_BLOBS` | `0`, `1` | `1` | `0` keeps no compiled pipelines on disk (`pipelines\blobs-*`) and loads none from there: every pipeline is compiled anew each run, while the lists of earlier runs' pipelines are kept. A workaround for corruption from cached blobs under Wine with Mesa RADV (#732). | Disabling disk blobs forces recompilation across runs; can increase warm-start time and compilation hitches. |
| `LARP_WARM_MANIFEST` | `0`, `off`, `false`, `no` to disable; `verify` | on | Keeps `warm-manifest-v1.bin` beside the compiled pipelines (`pipelines\blobs-*\`): for each pipeline compiled in an earlier run of the same build, the name of its file there, so the next start skips a pipeline whose file is already on disk without translating its shaders first. Only used with the compiled pipelines kept on disk (`LARP_PIPELINE_BLOBS=1` and a folder for them). Another larp build, driver, D3D12 runtime, replacement shaders, translation setting, or any other `LARP_`/`VKD3D_` setting except runtime-only ones (`LARP_LOG`, `LARP_PRELOAD*`, `LARP_KEEP_*`, `LARP_QUAD_PREWARM`, ...) starts a new manifest by itself. `verify` translates each such pipeline anyway, warns of any entry naming a different file, and replaces it. | Changes compilation, warm-start time, cache reuse, worker contention or RAM; compare cold and warm runs separately. |
| `LARP_DRIVER_CACHE_OPEN` | `0`, `off` | `1` | During the startup menu hold, creates graphics PSOs from existing pipeline blobs instead of skipping them, so the NVIDIA driver's per-executable shader cache is filled before play. This can add time to the menu warm; `0` keeps the fast skip-on-disk behavior. | Changes compilation, warm-start time, cache reuse, worker contention or RAM; compare cold and warm runs separately. |
| `LARP_DRIVER_CACHE_TRIM` | `0`, `report`, `1`, or interval seconds | `1` | Every 60 seconds for five checks, finds mapped NVIDIA `DXCache` views and removes their clean file pages from this process's working set. `report` measures without trimming; `0` disables it. It reduces RAM pressure, not GPU frame cost, and pages may be read again if needed. | Changes compilation, warm-start time, cache reuse, worker contention or RAM; compare cold and warm runs separately. |
| `LARP_SMALL_BUFFERS_PLACED` | `0`, `1` | `1` | Places small transient UAV buffers (up to 32 MiB) into reusable D3D12 heaps instead of allocating one committed resource per buffer. The buffer bytes are not zeroed; callers must write everything they later read. Failed/large allocations fall back to committed resources. | Affects memory footprint, GPU residency and/or paging; check peak use, stutter and rendering correctness. |
| `LARP_GEOMETRY_CHUNK_MB` | `1`, `2`, `4` | `1` | Tile-mapping granularity for streamed geometry. A smaller step can reduce unused resident VRAM, at the cost of more mapping operations; choose 2 or 4 MiB if mapping overhead becomes measurable. | Affects memory footprint, GPU residency and/or paging; check peak use, stutter and rendering correctness. |
| `LARP_PIPELINE_COMMIT_GUARD` | `0`, `1` | `1` | While startup holds at the menu, keeps two pipeline workers active when available commit falls below 4 GiB or free physical memory below 2 GiB; the other workers resume at 6 GiB commit and 3 GiB physical headroom. Waiting workers hold no PSO. `0` disables the guard. | Changes compilation, warm-start time, cache reuse, worker contention or RAM; compare cold and warm runs separately. |
| `LARP_PIPELINE_BLOBS_MEMORY_MB` | `<MiB>`, `0` to disable | `1024` | Cap on the compiled pipelines kept in memory for the current run when there is no folder for them on disk (the native adapter or driver identity is unavailable); the oldest are dropped first and compiled again if asked for. `0` keeps none. Has no effect while they are kept on disk. | Changes compilation, warm-start time, cache reuse, worker contention or RAM; compare cold and warm runs separately. |
| `LARP_PIPELINE_WAIT_MS` | `<ms>` (e.g. `8`) | `0` (off) | Opt-in per-frame wait budget (ms) for non-lasting graphics pipelines to eliminate shader-compilation hitches while driving. | Adds a bounded per-frame wait for pipelines. Can trade immediate stalls for seeing fewer skipped or unready draws. |
| `LARP_PIPELINE_HOLD` | `all`, `drawn` | `all` | With at least 200 recorded graphics keys, `drawn` prewarms those graphics pipelines and all compute pipelines. Other graphics pipelines are created on demand. An explicit `LARP_PRELOAD` or a smaller catalog uses the full warm-up. | A drawn-only warm-up can shorten the menu hold, shifting some compilation costs to the first matching draws. |
| `LARP_MESH_SPLIT` | `0`, `1`, or comma-separated mesh shader hashes | `fd08d25a8c755b78` | Selects the experimental index-only path for eligible direct and single-record indirect mesh draws. The default hash is attempted only when the pixel shader is eligible, split translation succeeds and the draw reaches this fallback. `0` disables the path; `1` selects all eligible families. Compute writes indices and the vertex shader evaluates geometry from the title resources. | Trades geometry export bandwidth for vertex recomputation. Compare compute + draw and image before enabling broadly. |
| `LARP_MESH_CORNER` | `1` | off | Enables the experimental Meshemu corner path for eligible indirect mesh calls, including calls with a GPU count buffer. The built-in conversion batches hold up to 512 records; direct preparation supports up to 4,096 when eligible. Requires the matching app-local D3D12 proxy and its meshemu directory. Non-converted, rejected, or ineligible draws use LARP Pascal mesh emulation. | Can reduce conversion dispatches on eligible paths; depends on the proxy and command sequence. No universal FPS prediction. |
| `LARP_ASYNC_COMPUTE` | `0`, `1` | `0` | Enables the experimental native compute queue when set to `1`. Leave it off on Pascal if it causes rendering corruption. | Experimental GPU overlap; can improve, regress or destabilize a scene. Compare same-route A/B. |
| `LARP_DOF` | `0`, `1` | `1` | `0` skips the known in-place depth-of-field composite. Other passes keep their normal behavior. | Changes the visible scene or game behavior; not a comparable FPS optimization by itself. |
| `LARP_HELIXSR_DLSS_PATH` | path | unset | Points to an installed HelixSR runtime for HLX DLSS. | Frame-generation/backend choice changes GPU work and presentation; generated frames are not new title frames. |
| `LARP_HELIXSR_FSR4_PATH` | path | unset | Points to an installed HelixSR runtime for HLX FSR 4. | Frame-generation/backend choice changes GPU work and presentation; generated frames are not new title frames. |
| `LARP_SKIP_SHADOW_MESH` | `far` or `1` | off | Skips emulated mesh draws for the two far cells of the four-cell sun-shadow atlas. Near, light and native mesh draws are kept. Can reduce distant shadow detail. Based on cicicitroen/pascal-gtx10 and darner-nomesh-patch. | Changes the visible scene or game behavior; not a comparable FPS optimization by itself. |
| `LARP_MESH_AB` | Comma-separated mesh hashes (16 hex digits each) | off | Profiles up to 12 paired draws of the selected Pascal mesh programs. For one supported draw per frame it restores color and depth before the reference draw and compares the written attachment bytes. Timings cover compute and draw, with the index-only path timed first. Only single-subresource attachments and draws outside title queries qualify. | Runs and compares both paths on selected draws, with extra copies and timing. Not a normal FPS measurement. |
| `LARP_QUAD_VARIANT_WAIT` | `1` | off | A draw waits for its quad mask variant being made, as before. Off: drawn with its base pipeline until the workers have made it (a few frames, the first time), instead of the title's thread making it (up to seconds). | Can block a draw waiting for shader compilation; better correctness timing may cost frame-time spikes. |
| `LARP_KEEP_WORLD_LOAD` | `0`, `1` | `0` (off) | Opt-in. `1` keeps the pipelines the title creates during its world's load (after the menu's hold, before its render phases are built). Without it, one nothing has asked for yet is made and released, or skipped, and the world's first frames make it again at its draws (139 in the first second of one run, a 1.6 s frame at world entry). Only while larp's detour of the title's render-phase build is placed (it closes the window); the window also closes 10 minutes after the hold. At most 256 are kept, and none once Windows commit headroom falls below 4 GiB (the floor that also pauses `LARP_KEEP_DRAWN_PIPELINES` and the quad mask variants' retention). | Changes compilation, warm-start time, cache reuse, worker contention or RAM; compare cold and warm runs separately. |
| `LARP_KEEP_DRAWN_PIPELINES` | `0`, `off`, `false`, `no` to disable | `1` (on) | Keeps only the graphics pipelines that actual draws asked for in earlier runs (`drawn-pipelines.txt`) resident in RAM at startup to eliminate first-use hitches without requiring 64 GB RAM. Automatically pauses retention if Windows commit headroom falls below 4 GiB, and is disabled during `LARP_PRELOAD=1` runs. | Can reduce demand recompilation and hitches by retaining drawn PSOs, at a RAM cost. |
| `LARP_KEEP_GRAPHICS_PIPELINES` | `0`, `1` | `0` (off) | Keeps warmed graphics pipelines in system RAM to reduce first-use hitches. Enable only with **64 GB or more of installed system RAM** and sufficient Windows commit headroom. The page file and memory committed by other processes affect that headroom. The log reports current commit and the limit at startup, warns below 64 GiB of startup headroom, and checks every 30 seconds for headroom below 8 GiB during play. Set `keep_graphics_pipelines = on` under `[layer]` in `data\<title id>\settings.ini` for a persistent setting. The environment variable takes precedence when set. Restart to apply. | Retains graphics PSOs and uses more RAM to avoid later recompilation. |
| `LARP_LANGUAGE` | `auto`, `en`, `de`, `fr`, `es`, `it`, `pl`, `pt-BR`, `ru`, `tr`, `zh-CN`, `zh-TW` | `auto` (OS UI) | UI/overlay/CLI language (also switchable live in the `F10` menu or via `--lang`). | Input preference; no direct rendering throughput change expected. |
| `LARP_LOG` | `<filter>` (e.g. `larp_loader=trace,info`) | unset (`info` in release builds; `info,larp=debug` in diagnostics builds) | Tracing log filter for `play.log`; falls back to `RUST_LOG` when unset. In a release build the filter is capped at info level however it is set. | Adds tracing, checks or readbacks; keep off for normal performance runs unless required to diagnose. |
| `LARP_CARD_TIMES` | `0`, `1` | unset (off) | `1` records GPU timestamps and logs time by kind of work in `play.log`. The timestamps can increase frame time. Leave this unset when measuring normal FPS. See the [frame-report guide](tools/frame-report/README.md) for comparing captures. | Adds GPU timestamps and per-category logging. Reported GPU timings are for attribution, not an uninstrumented FPS run. |
| `LARP_WAIT_SPIN_US` | Integer microseconds, capped at 200 | `0` (off) | Polls briefly before blocking on title single-object waits with a nonzero timeout. Alertable waits bypass polling. A longer spin uses more CPU and can extend a finite wait. | Changes latency/queue depth or synchronization; measure intervals and latency independently of FPS. |
| `LARP_DSTORAGE_WORKERS` | `<1..64>` (clamped) | logical processors (`available_parallelism()`, 4 if undetermined), capped by installed memory (`4` up to 16 GiB, `6` up to 24 GiB, `12` up to 32 GiB, `16` up to 64 GiB, `24` above, `8` if unknown) | Worker thread count for DirectStorage decompression (unset default shares RAM safely alongside concurrent pipeline compilation and staging buffers; explicit values are not RAM-capped). | Controls streaming throughput versus RAM or CPU contention; check loading and frame-time tails. |
| `LARP_DSTORAGE_STAGING_MB` | `<16..512>` (clamped) | `32` (the title's requested size when unset) | DirectStorage staging buffer size in MiB for fast NVMe drives. | Controls streaming throughput versus RAM or CPU contention; check loading and frame-time tails. |
| `LARP_STALL_S` | Whole seconds (`0`, `1`, `2`, ...; surrounding spaces ignored) | `20` | Seconds without a new frame before the stall watcher logs every thread that is waiting, on what, and the state of larp's locks; logged again, with every thread's stack, at three times that. `0` turns the watcher off. A negative number or anything that is not a whole number means `20`. In every build; it does not start a new warm manifest. | Adds tracing, checks or readbacks; keep off for normal performance runs unless required to diagnose. |
| `LARP_PATCH_WAITS` | `0`, `off`, `false`, `no` to disable | on (only on processors without MONITORX, such as Intel ones) | The title's spin-wait loops use AMD's `monitorx`/`mwaitx`, which fault on processors without them; each fault is emulated, one exception per turn of the loop. On (the default), each such instruction in the title's code is rewritten in place the first time it faults (`monitorx` to a no-op, `mwaitx` to `pause`), so the loop then runs without exceptions. `0` emulates them at every execution, as before, for comparison. Has no effect on processors that have the instructions (AMD Zen). | Changes latency/queue depth or synchronization; measure intervals and latency independently of FPS. |
| `LARP_STACKS_AT_KILL` | `0`, `1` | `0` | `1` prints every thread's stack when the title's 30 s watchdog kills the run (write to address 0, `+0x23cf683`), to name what the frame loop was stuck in. | Adds tracing, checks or readbacks; keep off for normal performance runs unless required to diagnose. |
| `LARP_TITLE_WATCHDOG` | `0` | unset (left alone) | `0` tells the title's 30 s watchdog to quit (1.0.2.1 only), so a long stall is not ended as a crash at `+0x23cf683`. A real hang then stays a hang. | Changes how hangs/stalls are reported, not their execution cost. |
| `LARP_GPU_TIMING` | `0`, `1` (and the other words `LARP_D3D12_DEBUG` takes) | `0` | `1` turns late submission off, in every build: each submission is sent to the card, waited for and copied back before the next one is prepared, which is slower but keeps the title and the card in step (for telling whether a fault needs late submission). In a diagnostics build each list is also run and timed on its own, and slow ones are logged with their commands. `0` and the other off words leave late submission on. | Disables late submission and serializes waits; can substantially slow or change GPU scheduling. |
| `LARP_MEMORY_ORPHANS` | `0`, `1` | `0` | Experimental (#468): releases the host copies of buffers the game has freed that only the address table of memory-reading shaders still holds, once idle for 8 frames, instead of keeping them until all 1,023 numbers are in use. Not yet checked in play; the `memory:` lines in the log (once a minute) show what it lets go. | Affects memory footprint, GPU residency and/or paging; check peak use, stutter and rendering correctness. |
| `LARP_HOST_RAM_FLOOR_MB` | `<MiB>`, `0` | `768` | Least free physical RAM (MiB) for making a new card-side shadow copy; below it copies stay on the host instead. `0` = off. Uploads that return host memory are never gated. | Affects memory footprint, GPU residency and/or paging; check peak use, stutter and rendering correctness. |
| `LARP_NO_ADVISOR` | `0`, `1` | `0` | Silences startup NVIDIA shader heap and XMP/EXPO RAM speed warnings. | Startup warning only; no direct frame-time change. |
| `LARP_D3D12_DEBUG` | `0`, `1` (also `off`/`false`/`no`/empty and `on`/`true`/`yes`; case and surrounding whitespace ignored; any other value turns it on with a warning) | `0` | Enables the Windows D3D12 debug layer (requires Graphics Tools optional feature). The offline translator's own device (`larp translate`, `larp-shader`) still turns the layer on for any value, `0` included, until #1443. | Adds tracing, checks or readbacks; keep off for normal performance runs unless required to diagnose. |
| `LARP_D3D12_DRED` | `0`, `1` (and the other words `LARP_D3D12_DEBUG` takes) | `0` | Device-removed data: on a device removal the log names the command each list stopped at and the faulting GPU address. Small CPU cost. | Enables failure diagnostics. Adds CPU bookkeeping; use a separate run if measuring peak performance. |
| `LARP_NAME_OBJECTS` | `0`, `1` (and the other words `LARP_D3D12_DEBUG` takes) | `0` | Names the host's D3D12 objects, for a report taken outside larp such as NVIDIA Nsight's crash-dump monitor (under vkd3d-proton the names reach the driver only with `debug_utils` in `VKD3D_CONFIG`). `LARP_D3D12_DRED` names them too. | Adds tracing, checks or readbacks; keep off for normal performance runs unless required to diagnose. |
| `LARP_RT_WHOLE` | `0`, `1` (and the other words `LARP_D3D12_DEBUG` takes) | `0` | Makes ray tracing's structure memory and the positions' pool whole buffers even where the device has tiled resources, for a frame capture whose replay maps the buffers itself. Under Wine `LARP_WINE_NO_SPARSE` already does this. | Changes sparse resources to whole allocations, which may increase committed memory for capture compatibility. |
| `LARP_INPUT_SCRIPT` | `<path>` | unset | A text file of timed steps that press pad slot 0's buttons, sticks and triggers, for runs nobody plays (test harnesses). One step a line: `<seconds>s` or `f<frame>`, then `press <button> [<ms>]`, `down <button>`, `up <button>`, `stick l\|r <x> <y>` or `trigger l\|r <v>`; `#` starts a comment. The script's state is added to the host pad in that slot. An unreadable file or a bad line plays none of it. The path is not part of the pipeline warm manifest identity, so a harness that gives each run its own script file reuses the saved manifest. Full format: `crates/larp-hle/src/modules/gameinput/script.rs`. | Adds tracing, checks or readbacks; keep off for normal performance runs unless required to diagnose. |
| `LARP_CAPTURE_WORLD` | `0`, `1` (and the other words `LARP_D3D12_DEBUG` takes) | `0` | With `LARP_CAPTURE=<folder>` (presented frames saved as PNG files): also saves every 16th frame until the first frame of 500 draws or more, then the 2nd, 6th, 30th and 80th frame after it and every 8th (`LARP_CAPTURE_WORLD_EVERY=<n>`: every nth). | Adds tracing, checks or readbacks; keep off for normal performance runs unless required to diagnose. |
| `LARP_DUMP_TARGETS` | `0`, `1` (and the other words `LARP_D3D12_DEBUG` takes) | `0` | Diagnostics builds, with `LARP_CAPTURE=<folder>`: dumps the render targets of every frame `LARP_CAPTURE_FRAMES` lists, not only of a frame asked for with the capture key or a file named `now` in the folder. | Adds tracing, checks or readbacks; keep off for normal performance runs unless required to diagnose. |
| `LARP_PIX` | `0`, `1` (and the other words `LARP_D3D12_DEBUG` takes) | `0` | Loads Microsoft PIX's capture libraries (`WinPixGpuCapturer.dll` and `WinPixTimingCapturer.dll` of the newest version under `%ProgramFiles%\Microsoft PIX`) before the device is made, so PIX can attach to the running process. Compiled pipelines kept on disk are kept apart from those of runs without it. | Adds tracing, checks or readbacks; keep off for normal performance runs unless required to diagnose. |
| `LARP_PIX_DIR` | Absolute directory containing `WinPixGpuCapturer.dll` | unset | With `LARP_PIX=1`, load this copy of PIX before creating the D3D12 device. | Adds tracing, checks or readbacks; keep off for normal performance runs unless required to diagnose. |
| `LARP_PIX_MARKERS` | `0`, `off`, `false`, `no`, `1`, `on`, `true`, `yes`, `log`, `all` (case and surrounding whitespace ignored; unknown values warn and fall back to default) | auto (forwards when PIX is attached via `LARP_PIX` or PIX launch, off otherwise) | Controls decoding and forwarding of Xbox `SetMarker`/`BeginEvent`/`EndEvent`/`InsertGpuMarker` calls to the host D3D12 list/queue. When unset or empty, `LARP_PIX` (or launching under PIX with `WinPixGpuCapturer.dll` / `WinPixTimingCapturer.dll` attached) forwards markers by default. `1`/`on`/`true`/`yes` forces forwarding without PIX attached (useful for RenderDoc/Nsight or manual profiling), `log` logs marker names via `tracing` without forwarding, `all` both forwards and logs, and `0`/`off`/`false`/`no` disables decoding and forwarding even when PIX is attached. Single-atomic check in release builds when off. | Adds tracing, checks or readbacks; keep off for normal performance runs unless required to diagnose. |
| `LARP_BYTE_VIEWS` | `0` | unset (on where supported) | `0` makes every buffer view by element instead of `ID3D12Device15::TryCreateShaderResourceView` byte-offset views. For bisecting `0x887A0005`. | Translation/compatibility change; may affect compiled GPU work and image correctness. No blanket Pascal result. |
| `LARP_SHADER_OPT` | Decimal or `0x` hex bitmask | All passes | Selects cleanup passes on translated shaders. Use `0` to disable all passes when isolating a translation problem. | Translation/compatibility change; may affect compiled GPU work and image correctness. No blanket Pascal result. |
| `LARP_PS_KEEP_WATERFALL` | `1`/`on`/`true` or `0`/`off`/`false` | On on Windows AMD without native `SV_Barycentrics` (RDNA 1), off elsewhere | Keeps the console's own bounded waterfall loops in pixel shaders instead of collapsing `offset_at` loops into `createHandleFromHeap(..., nonUniform=true)` (avoids `amdxc64.dll` WQM waterfall `0x887A0006` hangs on Windows RDNA 1, #417). | Translation/compatibility change; may affect compiled GPU work and image correctness. No blanket Pascal result. |
| `LARP_SHADER_LOOP_LIMIT` | Positive 32-bit integer, decimal or `0x` hex | Per-stage limits | Diagnostics builds can override the translated loop iteration limit. Unset, invalid, `0` or `1048576` selects the stage defaults (128 for pixel, 256 for vertex or mesh, 4096 for compute). | Translation/compatibility change; may affect compiled GPU work and image correctness. No blanket Pascal result. |
| `LARP_LOOP_REPORT` | `1` to enable, `0` to disable | Off | In a diagnostics build, logs the shader hash and loop offset when a translated loop hits its iteration limit. Any set value other than the literal `0` enables it. | Adds tracing, checks or readbacks; keep off for normal performance runs unless required to diagnose. |
| `LARP_MESH_EDGE_FLAGS` | `1` to enable | Off | Reads each mesh primitive corner as a 9-bit vertex index plus an edge flag. By default all 10 bits form the index. | Translation/compatibility change; may affect compiled GPU work and image correctness. No blanket Pascal result. |
| `LARP_DXIL` | Path to `dxil.dll` | Newest installed x64 Windows SDK validator, then DLL search path | Overrides the validator library used by `larp.exe translate <path> --validate`. | Offline validation only; affects validation tooling, not gameplay. |
| `LARP_SHADER_REPLACE` | `<folder>`, `0` | `bin\shader-replace` | Folder of replacement shaders; `0` runs every shader as translated (no folder needed). For bisecting `0x887A0005`. | Translation/compatibility change; may affect compiled GPU work and image correctness. No blanket Pascal result. |
| `LARP_NVIDIA_SHADOW_REPLACE` | `auto`, `1`/`o3`, `od`, `0` | `auto` | Controls `191ecaed66eea3b1` (`CS_ShadowRenderTiledCascades`) on Windows NVIDIA. `auto` uses `-O3` on Ada/Ampere/Turing (`#1201`) and selects the `nvidia-od` `-Od` sidecar on Blackwell `616.00..620.99` to avoid `ptxas` OOM (`#249`/`#1215`); `1`/`o3` forces `-O3`, `od` forces `-Od`, `0` skips the replacement. | Translation/compatibility change; may affect compiled GPU work and image correctness. No blanket Pascal result. |
| `LARP_HOST_FLOAT` | `0`/`off`, `1`/`on`, bitmask `1..7` | `0` (off) | Opt-in NVIDIA-only float lowering fast-paths (`1` / `on` enables `0b111`; bit `0` = native `FMax`/`FMin`, bit `1` = `legacy_mul` normal non-zero constant shortcut, bit `2` = `med3` clamp for two non-NaN constants). Gated strictly to DXGI `VendorId == 0x10de` at runtime (no-op on AMD/Intel) and folded into `shader_cache.rs` `build()` so `=0` and `=1` shader caches stay isolated. | Translation/compatibility change; may affect compiled GPU work and image correctness. No blanket Pascal result. |
| `LARP_HOST_NVIDIA` | `1`/`on`/`true`, `0`/unset | unset (`false`) | Manual CLI-only override for offline `larp translate` (e.g. testing `LARP_HOST_MAX_WAVE=32` with `LARP_HOST_FLOAT=1` without a live GPU). Not a runtime GPU-detection substitute; `larp-gpu` always checks DXGI `VendorId == 0x10de`. | Offline translation only; may change emitted DXIL, not live device selection. |
| `LARP_OWNERLESS_VIEWS` | `<n>`, `0` | `1048576` | How many view-table entries with no resource to free them are kept. A placed view that no longer fits a shape record becomes one, and nothing else frees it: about 15,000 a second once the shapes are full, 16.7 GB after 70 minutes, and the frame time doubles. `0` keeps them all, as before. The oldest past the cap are dropped. A slot still naming a dropped entry reads as no view until the title writes that slot again. Every five minutes the log has a `views' table:` line with the shapes used, these entries kept, and how many placed views found the shapes full since the last line; a warning marks when the shapes first fill and when the cap is first reached. | Caps descriptor growth and its RAM cost, trading retention for possible stale-view drops. |
| `LARP_PACK_COPIES` | `0`, `1` | `1` on an AMD card whose memory budget is under 10 GB on Windows, `0` elsewhere (also under Wine/Proton, where it was not measured) | Host copies of up to 192 KiB are placed four to a heap of 256 KiB of the card's memory, made new (zeroed) for them, instead of each in a committed buffer: buffer objects' copies, and copies of memory the GPU owns that the shared owned-copy heaps do not take. The AMD driver gives each committed buffer at least 256 KiB, so a copy of 64 KiB took four times its size (measured on an 8 GB RX 6600 XT: about 430 MB less of the card's memory in use). If a heap cannot be made the copy is a committed buffer as before. `0` makes every copy a committed buffer; `1` packs them on any card. | Affects memory footprint, GPU residency and/or paging; check peak use, stutter and rendering correctness. |
| `LARP_KEPT_MIPS_MB` | `<MiB>` | one twenty-fourth of the card's target, bounded between 128 and 512 MiB | Overrides the ceiling for unused mip textures. `0` disables the cache. The card's budget can still cause earlier eviction. A smaller cache may reread textures when an area is revisited. | Affects memory footprint, GPU residency and/or paging; check peak use, stutter and rendering correctness. |
| `LARP_FAST_HEAP_TABLES` | `0`/`off` to disable (takes effect on restart) | on | Fast-path `(list.id(), heaps)` cache check in `draw::State::heap_buffers` and `view_shifts`. | Skips repeated heap-table lookups on hits. CPU-side savings depend on reuse. |
| `LARP_OPT_COPY_BATCH` | `0`/`off` to disable (takes effect on restart) | on | Unifies disjoint `pieces_send` + `small_send` + `heapfeed` copies into one `copy_send`, sorts/coalesces contiguous copies, and orders overlapping runs on one `ID3D12GraphicsCommandList7` with a `COPY_DEST` global enhanced barrier. | Can reduce copy-list submissions and redundant ranges. Check ordering, CPU recording and GPU timeline. |
| `LARP_DESCRIPTOR_STRIPES` | `0`, `1`, `2` (restart required) | `0` | Controls the locks that serialize writes to descriptor slots. Mode `0` and unrecognized values keep 64 locks selected by the low slot bits. Both experimental modes hash the slot and scale the lock count with heap size, starting at 64. Mode `1` caps it at 1,024 locks (64 KiB per heap). Mode `2` caps it at 16,384 (1 MiB). These modes may help when different slots contend for the same lock. Access to the same slot still serializes. See the [contention benchmark](tools/benchmarks/descriptor_locks.rs). | More stripe locks can reduce CPU contention between different slots, at higher per-heap memory cost. |
| `LARP_OPT_VIEW_MIRROR` | `0`/`off` to disable (takes effect on restart) | on | Skips redundant `null_for` D3D12 calls via per-slot `null_kind`, shadows `strides` to avoid no-op WC GPU memory flushes, and uses a lock-free `is_buffer` bitset in `HostHeap::note_buffer` (on top of the striped `HostHeap::made`). | Avoids repeated view writes and write-combined memory flushes. CPU-side savings depend on descriptor traffic. |
| `LARP_OPT_LIST_REUSE` | `0`/`off` to disable (takes effect on restart) | on | Skips redundant `HostList::clear()` in `HostList::reset()` on already-released lists, guards empty `own_back()`, and batches `SPARE_STATES`/`IDLE` locks in `list::recycle()`. | Avoids redundant command-list reset work and lock acquisitions. CPU-side only. |
| `LARP_OPT_RELEASE_HELD` | `0`/`off` to disable (takes effect on restart) | on | Skips contending on `RELEASING` during speculative `queue::release_held` calls (`try_lock` + `RECHECK` handoff), and drops completed release-only COM uploads/shadows on a bounded low-priority `larp-reaper` thread. | Reduces contention on release of held transient objects. A busy release worker can still affect CPU timing. |
| `LARP_OPT_FENCE_WAIT` | `0`/`off` to disable (takes effect on restart) | on | Detours the title's busy-wait fence wait (`+0x4FB0AD0`, build 1.0.2.1 BLAKE3 `b99f876b74d4a77f03af5f878223b27bd647b5c35a79d5decd9f716504239e93`) to a 64-iteration spin followed by `WaitOnAddress` (1 ms timeout), woken by `WakeByAddressAll` in `fence::set`. Falls back to the original wait on null `obj`/`desc`, non-zero descriptor `context`, custom comparator, null or unaligned fence address, or `u64::MAX`; skipped on other builds. | Cuts CPU busy spinning by waiting on address after a short spin. Changes latency and CPU contention, not shader cost. |
| `LARP_RESIDENCY_PRIORITY` | `0`, `off`, `false`, `no` to disable (takes effect on restart) | on | Sets tiered WDDM residency priorities (`ID3D12Device1::SetResidencyPriority`): `HIGH` for committed render targets, depth-stencil buffers, frame-generation/sharpening surfaces, and card buffer heaps; elevated (`NORMAL`–`HIGH` midpoint) for committed UAV textures, shader-writable card buffers, and CPU-visible VRAM (`GPU_UPLOAD` / NVAPI CVV); untouched `NORMAL` for read-only streamed textures; `LOW` for system-memory upload/read-back/shared heaps so WDDM evicts cold textures and staging memory before hot frame targets on 6–12 GiB GPUs. | Affects memory footprint, GPU residency and/or paging; check peak use, stutter and rendering correctness. |
| `LARP_RESIDENCY_ALIAS_POOL` | `0`, `off`, `false`, `no` to disable (takes effect on restart) | on | On cards with a budget under 10 GiB, also gives the shared alias pool's heap (the title's render targets and depth buffers placed in one heap) the `HIGH` residency priority that committed render targets get. Without it that heap is at the default priority and is what Windows moves off the card under pressure, after which the game can drop to a few fps until restart (#3789). On an 8 GB card (#4650) a drive fell from 25.9 to 7.7 fps with the wait for the GPU at 98 ms without it, and only to 18-20 fps with the wait at 3-15 ms with it. Has no effect on cards of 10 GiB or more (no shared alias pool there). Needs `LARP_RESIDENCY_PRIORITY` on. `0` restores the earlier behavior for A/B runs. | On eligible low-budget cards, protects the shared target heap from eviction; changes stutter under VRAM pressure. |
| `LARP_SESSION_WATCH` | `0`, `off`, `false`, `no` to disable | on | Writes a `session watch` line to `play.log` once a minute: the world's frame rate and GPU wait beside the run's best minute, and the layer's memory by pool with the change since the last line; a warning when the GPU wait steps to several times the best minute's, with what changed since the last good minute; and a summary across each scene break (a load, menu or cut to black). | Periodic lightweight reporting. Keep settings identical between A and B. |
| `LARP_AUDIO_LOCK` | `1` to enable, `0`/`off` to disable | off | Locks APU heap pages (XMA input and rings) in the process's working set, up to 1 GiB, so a long session that has paged most of larp's committed memory out does not make a burst of new voices wait on those pages and miss the mixer's deadline. | May avoid audio deadline misses under paging pressure, at the cost of locked RAM. |
| `LARP_DXC_JOBS` | `<1..16>` | `min(cores, 4)` | Build-time worker cap for parallel `dxc` replacement shader compilation in `apps/larp/build.rs`. Every source goes through the pool, largest first; each `dxc` peaks near 260 MB, so the default stays near 1 GB. | Build-only: more workers can compile shaders faster and use more RAM. |
| `LARP_FSR_AUTO_EXPOSURE` | `0`, `off`, `false`, `no` to disable | title / FSR default | Experimental AMD FSR-only override: clears `FFX_UPSCALE_ENABLE_AUTO_EXPOSURE` when creating the FSR context. Unset preserves the title's flags. Ignored by DLSS and DittoSR. | Appearance adjustment; no isolated performance result. |
| `LARP_FSR_PRE_EXPOSURE` | positive finite float (e.g. `0.25`) | title default | Experimental AMD FSR-only override for `DispatchUpscale::pre_exposure`. Invalid, zero, negative, NaN and infinite values are ignored. Ignored by DLSS and DittoSR. | Appearance adjustment; no isolated performance result. |
| `LARP_TEXTURE_AT_CACHE` | `1`, `on`, `true`, `yes` to enable | `0` (off) | Caches up to 16,384 canonicalized `(address, desc)` lookups per thread in `resource::texture_at`. Repeated hits avoid the `PLACED_TEXTURES` mutex at a cost of up to ~1 MiB per recording thread. Tested on RTX 5090 under Linux (Proton / vkd3d-proton) and native Windows D3D12. The Windows run showed no consistent 1% low improvement in a GPU-bound scene. [Windows measurements](https://github.com/gamingwithhomie/larp/pull/1279#issuecomment-7464163000) | CPU work or contention depends on workload; no portable percentage. |
| `LARP_COPY_MEMO` | `1`, `on`, `true`, `yes` to enable | `0` (off) | Opt-in per-list 64-slot thread-local weak memo (`Weak<Shadow>`) for repeated `shadow::find` lookups within a command list's `draw::State::bind` scope (invalidated on list close/reset, stage sequence, or frame change, without pinning idle streaming windows above `Arc::strong_count == 1`). Tested only on Linux (Proton / vkd3d-proton) with NVIDIA GeForce RTX 5090; native Windows D3D12, AMD, and Intel are not yet validated. | CPU work or contention depends on workload; no portable percentage. |
| `LARP_HEAP_COALESCE` | `0`, `off`, `false`, `no` to disable | `1` (on) | Temporary rollback switch (scheduled for removal after v1.2.x validation): disables small (`<= 4 KiB`) fed-heap write coalescing before upload staging. | Can reduce staging calls by combining small heap writes. CPU/upload workload; no portable percentage. |

</details>

<details>
<summary>Rendering, streaming and CPU scheduling (55)</summary>

| Variable | Values | Default | What it does | Performance impact |
|---|---|---|---|---|
| `LARP_AMBIENT` | Mode/settings string | No override | Selects the experimental ambient lighting replacement configuration. | May change lighting work and quality; no general FPS estimate. |
| `LARP_AMBIENT_AIR` | Positive factor or 0 | 0 (title behavior) | Caps air scattering as a multiple of ambient light. | Appearance parameter; no isolated timing. |
| `LARP_AMBIENT_ASIDE` | 1 | Off | Creates ambient pipelines on a background thread. | Changes cold-start compile stalls; diagnostic comparison. |
| `LARP_AMBIENT_CALM` | Numeric factor | 0.7 | Sets ambient temporal calming. | Changes lighting response; no isolated timing. |
| `LARP_AMBIENT_CHROMA_SCRUB` | 1 | Off | Controls suppression of colored artifacts in the ambient path. | Changes lighting filtering; no isolated timing. |
| `LARP_AMBIENT_GATHER_ONCE` | 0 disables | On | Gates ambient gather reuse within the frame. | Off can redo ambient GPU work; verify image and timing. |
| `LARP_AMBIENT_HUE` | Numeric factor | 1.6 | Adjusts ambient color weighting. | Appearance parameter; no isolated timing. |
| `LARP_AMBIENT_KNEE` | Numeric factor | 0 | Sets the ambient response knee. | Appearance parameter; no isolated timing. |
| `LARP_AMBIENT_LEAST` | Numeric bound | 0 | Sets the minimum ambient factor override. | Appearance parameter; no isolated timing. |
| `LARP_AMBIENT_LIVE` | File path | Unset | Reads live parameters for ambient experiments. | File monitoring and changed rendering; leave unset in baselines. |
| `LARP_AMBIENT_MOST` | Numeric bound | 0 | Sets the maximum ambient factor override. | Appearance parameter; no isolated timing. |
| `LARP_AMBIENT_NIGHT` | Numeric factor | 0 | Sets the ambient nighttime factor. | Appearance parameter; no isolated timing. |
| `LARP_AMBIENT_ONCE` | 1 | Off | Enables the one-bounce ambient mode. | Diagnostic, not a steady-state throughput switch. |
| `LARP_AMBIENT_RT` | Selector text | Unset | Selects ambient render-target experiments. | Changes target selection/appearance; no isolated timing. |
| `LARP_AMBIENT_SELF` | Numeric factor | 0.7 | Sets ambient self-lighting weight. | Appearance parameter; no isolated timing. |
| `LARP_AMBIENT_SHADE` | Strength,radius | 1.0,0.6 | Adjusts strength and radius of ambient crease shading. | Changes lighting; no isolated timing. |
| `LARP_AMBIENT_SPECULAR` | Mode/settings string | No override | Configures the experimental ambient specular replacement. | Changes render work and visuals; A/B required. |
| `LARP_AMBIENT_SPECULAR_ALPHA` | 0 disables | On | Controls use of alpha in ambient specular processing. | Appearance parameter; no isolated timing. |
| `LARP_AMBIENT_SPECULAR_BOUND` | 1 | Off | Enables an experimental ambient specular bound. | Changes lighting work or output; A/B required. |
| `LARP_ARENA_KEEP` | MiB or 0 | 256 MiB | Keeps returned arena pages committed for reuse. | Trades host commit for fewer commit/decommit operations. |
| `LARP_BCPACK_OLD_BC7` | 1 | Off | Restores the older BC7 dictionary indexing for comparison. | Can change decoded texture output; not a speed preset. |
| `LARP_BORDERLESS_COMPOSED` | On/off | Off | Selects the composed borderless swap-chain path. | Presentation latency and VRR can change; not a renderer throughput fix. |
| `LARP_BORDERLESS_EXACT` | On/off | Off | Requests exact borderless sizing. | Can change swap-chain size and presentation behavior. |
| `LARP_CORES` | fast, title, free | fast | Selects fast-core placement, title placement or no imposed bindings. | CPU scheduling, especially on mixed core types. |
| `LARP_DEFER_LISTS` | 0/off, 1/on, auto | On when available | Records thin lists for later translation; auto can adapt who translates them. | CPU scheduling and GPU feed may change; verify on the same route. |
| `LARP_DLSS_JITTER` | negate | Unset | Negates jitter for the DLSS path. | Visual correctness experiment; no isolated FPS result. |
| `LARP_DSTORAGE_CACHE_GB` | GiB | 256 GiB (disk-space guard also applies) | Sets the persistent decompression cache capacity. | Disk use and warm streaming; no inherent rendering speed-up. |
| `LARP_EXPERIMENTAL_VIRTUAL_HUD` | On/off | Off | Enables experimental virtual HUD layout. | Visual/layout experiment; no isolated FPS result. |
| `LARP_EXPOSURE_SOFT` | 0..1 | 1 | Sets the soft exposure shaping amount. | Changes appearance; no isolated FPS result. |
| `LARP_EXP_AMBIENT_CLEAN` | 1 | Off | Skips ambient work on selected small secondary viewports in the experiment. | May save GPU work, but compare secondary-view correctness. |
| `LARP_HELIXSR_FG_DLL` | File path | Auto | Overrides the HelixSR frame-generation DLL selection. | Backend compatibility and cost may differ by DLL. |
| `LARP_INFLATE` | zlib, zlib-rs or 0 to opt out | libdeflate | Selects the DirectStorage zlib/DEFLATE decoder backend. | CPU decompression time and streaming throughput depend on assets and CPU. |
| `LARP_MESH_COUNTS` | 1 | Off | Counts requested, accepted, empty and changed mesh arguments, separating lookahead. | GPU atomics and logging distort timed A/B. |
| `LARP_MESH_PADDED` | Any present value | Unset | Forces padded geometry instead of the eligible indexed-mesh fallback paths. | Can change geometry work, scratch use and frame time. Diagnostic A/B only. |
| `LARP_MVFG_OFF` | nogap, noedge, noshade, nocore, noboth, nofringe, mvflip | Unset | Disables named MVFG rules or flips motion vectors for isolation. | Changes frame-generation work and output. Not an FPS preset. |
| `LARP_NATIVE_OUTPUT` | Resolution | Unset | First environment override for native output size, ahead of the other size aliases. | GPU load and VRAM depend on output size. |
| `LARP_NATIVE_SIZE` | Resolution | Unset | Second native-output override, ahead of LARP_RESOLUTION. | GPU load and VRAM depend on output size. |
| `LARP_ONE_QUEUE` | 1 or on | Off | Runs the title's compute submissions on the graphics queue. | Removes queue overlap; compare frame time and stability. |
| `LARP_OPT_FEED_UNLOCKED` | 0 disables | On | Uses the unlocked fed-heap upload path; off selects the single-lock path. | Changes CPU lock contention and upload behavior. |
| `LARP_OPT_SKIP_UNTOUCHED_LISTS` | On/off | On | Controls skipping command-list work for untouched lists. | CPU work and synchronization. Use off to bisect, not as a preset. |
| `LARP_PRELOAD_CPU` | Same as LARP_PRELOAD_THREADS | Unset | Legacy fallback for pipeline worker count. | Compilation time, CPU contention and RAM; preferred setting is LARP_PRELOAD_THREADS. |
| `LARP_PRELOAD_FLUSH_S` | Seconds | 120 | Maximum wait for pending pipeline blob writes on preload exit. | Preload shutdown latency and next-run cache completeness. |
| `LARP_PROBE_NEUTRAL` | Value | No override | Overrides probe neutralization level. | Changes ambient appearance, not an FPS preset. |
| `LARP_RAYMISS_KEEP` | 1 | Off | Keeps reflection ray-miss work that is otherwise skipped. | Changes ray-miss handling and possibly GPU work. |
| `LARP_RAYMISS_REPLACED` | 1 | Off | Lets the ambient stand-in omit a kept reflection miss program where it replaces it. | Changes ray-miss handling and possibly GPU work. |
| `LARP_ROOT_CONSTANTS_FIRST` | 0 disables | On for AMD | Places user-data root constants before root views. | AMD binding CPU/GPU cost; not a Pascal tuning knob. |
| `LARP_ROOT_DENY_UNUSED` | 0 disables | On for AMD | Denies unused shader stages access to the root signature. | AMD driver/PSO behavior; no Pascal result. |
| `LARP_RT_POSITIONS_MB` | 1..4095 MiB | 512 MiB | Overrides the host ray-tracing positions pool. | Changes GPU memory; no effect when host RT is unavailable. |
| `LARP_SKIP_PIPELINES` | Hash list | Unset | Drops selected pipelines for diagnosis. | Can reduce measured GPU work by omitting draws; visually non-equivalent. |
| `LARP_STREAM_CATEGORIES` | scale | Unset | Enables the scale mode for streaming allocation categories. | Changes residency composition; recheck quality and stalls. |
| `LARP_STREAM_PAUSE_RECOVER` | On/off | Off | Enables experimental recovery of streaming pressure while paused. | May alter memory pressure and resume stalls. |
| `LARP_STREAM_PAUSE_RESERVE` | 0 disables | On | Keeps the streaming reserve policy during pauses. | Affects memory pressure and resume behavior. |
| `LARP_STREAM_PRESSURE` | On/off | Off | Enables adaptive streaming pressure on eligible small cards. | Experimental VRAM/streaming trade-off; no standalone GTX 1070 Ti result. |
| `LARP_SUBRENDER_WORKERS` | 5..8 (supported builds) | Highest supported count for a known build | Changes the supported title build's subrender thread count; 5 preserves the stock behavior. | CPU scheduling experiment; test contention and low percentiles. |
| `LARP_THIN_THREADS` | Worker count | By CPU count | Overrides deferred-list translator workers. | Trades translation throughput for CPU contention. |

</details>

<details>
<summary>Input, window and overlay additions (12)</summary>

| Variable | Values | Default | What it does | Performance impact |
|---|---|---|---|---|
| `LARP_DUALSENSE` | 0/off disables, 1 also uses PlayStation pads alongside XInput | Auto | Overrides native PlayStation controller backend selection. | Input behavior, no FPS result. |
| `LARP_IME_DETACH` | 0 disables | On | Controls IME detachment from the title window. | Window/input compatibility, not a frame-time tuning knob. |
| `LARP_MAP_DRAG_INVERT` | 1 | Off | Inverts mouse map drag direction. | Input only. |
| `LARP_MAP_DRAG_SENS` | Positive number | 2.5 | Sets the mouse drag rate on the world map. | Input only. |
| `LARP_MAP_WHEEL_INVERT` | 1 | Off | Inverts mouse map zoom direction. | Input only. |
| `LARP_MOUSE_CAMERA_SENS` | Positive radians/count | 0.0015 | Sets direct-camera mouse sensitivity. | Input only. |
| `LARP_PANEL_COLOR` | Panel theme | Saved panel setting | Overrides the performance panel color. | Visual change only while the panel is shown. |
| `LARP_PANEL_CORNER` | Panel corner | Saved panel setting | Positions the performance panel. | Visual change only while the panel is shown. |
| `LARP_PANEL_OPACITY` | Panel opacity | Saved panel setting | Overrides performance panel opacity. | Visual change only while the panel is shown. |
| `LARP_PANEL_PICTURES` | Directory | Unset | Selects the overlay picture asset directory. | May add loading/drawing work when shown. |
| `LARP_PANEL_SCALE` | Panel scale | Saved panel setting | Overrides performance panel scale. | Changes overlay draw area; no isolated timing. |
| `LARP_PANEL_SMALL_DETAIL` | On/off | Saved panel setting | Controls additional detail in the compact performance overlay. | More overlay work when shown; no isolated timing. |

</details>

<details>
<summary>Diagnostics, recording and benchmarks (41)</summary>

| Variable | Values | Default | What it does | Performance impact |
|---|---|---|---|---|
| `LARP_AFTERMATH` | Dump directory | Unset | Enables NVIDIA Aftermath crash-dump collection in a build with the feature. | Diagnostics; not part of baseline timing. |
| `LARP_AFTERMATH_PATH` | Library path | Automatic | Overrides Aftermath runtime lookup. | Diagnostic backend selection. |
| `LARP_ALIAS_POOL_DUMP` | 1 | Off | Dumps alias pool region information. | Extra diagnostic logging. |
| `LARP_ASK_WHY` | 1 | Off | Records reasons behind memory requests. | Extra tracking/logging. |
| `LARP_CAPTURE` | Directory | Unset | Saves selected presented frames and other enabled captures. | GPU readback, image encoding and disk I/O can dominate timing. |
| `LARP_CAPTURE_FRAMES` | Frame list | No explicit frames | Selects frames for capture. | More frames add readback and disk I/O. |
| `LARP_CAPTURE_WORLD_EVERY` | Frame interval | Built-in cadence | Sets the periodic world capture stride. | Smaller intervals increase capture overhead. |
| `LARP_D3D12_GBV` | On/off | Off | Enables D3D12 GPU-based validation when available. | Potentially heavy GPU/CPU overhead; separate from performance tests. |
| `LARP_DSTORAGE_CACHE_CHECK` | 1 | Off | Enables DirectStorage cache verification/checking. | Extra validation work, not a streaming speed option. |
| `LARP_DUMP_DRAW_BYTES` | Selector text | Unset | Dumps resources selected for draw-byte inspection. | GPU readback/logging can slow recording. |
| `LARP_EMIT_DUMP` | Directory | Unset | Writes shader emission diagnostics in offline translation. | Added compiler and disk work, not run-time FPS. |
| `LARP_HEAP_CHECK` | 1 | Off | Enables fed-heap upload checking. | Extra checking can slow CPU processing. |
| `LARP_KEPT_CHECK` | 1 | Off | Checks retained mip/cache state. | Extra checking; keep off for baseline. |
| `LARP_LIST_BENCH_DIR` | Directory | Unset | Selects the pipeline list/catalog benchmark input/output directory. | Changes offline benchmark work and I/O, not normal gameplay. |
| `LARP_LIST_BENCH_MODE` | Mode | full | Selects the pipeline list benchmark operation. | Changes benchmark workload, not normal gameplay. |
| `LARP_MENU_SHOT` | File path | Unset | Requests an F10 menu screenshot. | Readback/file output; not normal performance. |
| `LARP_NOTE_BUFFERS` | 1 | Off | Logs host buffer diagnostics. | Extra bookkeeping/logging. |
| `LARP_RECORD` | Comma-separated 8/16-hex hash prefixes, optional :c | Unset | Records matching passes and optionally textures; :c records constants only. | GPU readback plus CPU/disk work; do not time the game with recording enabled. |
| `LARP_RECORD_BACKLOG_MB` | MiB | 1536 | Caps the writer backlog. | Changes queued RAM and capture throttling. |
| `LARP_RECORD_CHUNK_MB` | MiB | 128 | Sets pass-recorder output chunk size. | Changes capture batching and disk I/O. |
| `LARP_RECORD_CONSTANTS` | Count | 512 | Limits constants recorded. | Changes diagnostic payload and CPU/disk use. |
| `LARP_RECORD_COPIES` | Count | 64 | Limits resource copies for a capture. | Limits capture cost and omissions. |
| `LARP_RECORD_CROP` | x,y,w,h fractions | Unset | Crops captured textures. | Can lower recording transfer and output size. |
| `LARP_RECORD_DEPTH` | 0 disables | On | Includes depth in pass captures. | Extra readback and disk use. |
| `LARP_RECORD_FIRST` | Count | 4 | Number of first matching events recorded by default. | More records increase capture work. |
| `LARP_RECORD_FLASH` | 1 | Off | Enables the recorder's visible flash. | Changes capture presentation, not a throughput toggle. |
| `LARP_RECORD_POOL_MB` | MiB | 1024 | Caps the pass recorder's reusable buffer pool. | Trades memory for reuse while recording. |
| `LARP_RECORD_RING_MB` | MiB | 2048 | Caps the recorder's recent capture ring. | Changes memory and capture retention. |
| `LARP_RECORD_TOGGLE_GB` | GiB | 40 | Caps a toggled recording session. | Changes disk budget and duration. |
| `LARP_SHADER_NAMES` | File path | Unset | Reads shader labels for profiler reports. | Reporting cost only; no shader execution change. |
| `LARP_SHADER_SAVE` | Directory | Unset | Saves original and translated shaders as encountered. | Adds compilation-path disk I/O. |
| `LARP_STACKS` | Comma-separated times in seconds | Unset | Dumps thread stacks at selected times after launch. | Stack capture can slow execution; not a tuning switch. |
| `LARP_STREAMED_FINAL_CHECK` | On/off | Off | Checks final streamed memory copies. | Extra validation and possibly readback. |
| `LARP_SYNTHETIC_CATALOG_MMAP` | Mode | Benchmark default | Selects variants of the synthetic catalog mmap benchmark. | Changes test workload; no gameplay effect. |
| `LARP_TRACY_FINE` | 1 | Off | Enables fine Tracy instrumentation when available. | Adds instrumentation overhead. |
| `LARP_TRACY_WAIT` | Positive seconds | Unset | Waits for a Tracy profiler connection in a Tracy build. | Startup delay, not GPU speed. |
| `LARP_VOICE_LOG` | Value selects voice logging | Unset | Enables voice/audio diagnostics. | Extra logging, can perturb audio timings. |
| `LARP_WATCH_PICKS` | Selector text | Unset | Watches selected descriptor/shader picks. | Extra diagnostics; do not use in baseline timing. |
| `LARP_WCHEAP_FINAL_CHECK` | On/off | Off | Checks final write-combined heap copies. | Extra validation and possibly readback. |
| `LARP_WRITERS` | 1 | Off | Tracks/logs GPU writes. | Extra diagnostics, not a performance switch. |
| `LARP_XMA_DUMP` | Directory | Unset | Dumps XMA diagnostic streams. | Audio-path disk I/O. |

</details>

<details>
<summary>Build, offline tools and external environment (32)</summary>

| Variable | Values | Default | What it does | Performance impact |
|---|---|---|---|---|
| `CARGO_CFG_TARGET_ENV` | Cargo metadata | Target-dependent | Tells build scripts which target linker/ABI conventions apply. | Build selection, not a runtime switch. |
| `CARGO_CFG_TARGET_OS` | Cargo metadata | Target-dependent | Tells build scripts which target OS they are building. | Build selection, not a runtime switch. |
| `CARGO_MANIFEST_DIR` | Cargo metadata | Package root | Locates build inputs and test fixtures. | Build/test location only. |
| `CI` | CI environment marker | Unset locally | Marks an automated test/build environment for test helpers. | No normal frame-time effect. |
| `DXC` | Compiler path/name | SDK or PATH | Selects the replacement-shader compiler. | Compile duration and shader binary can differ by compiler. |
| `HOME` | Directory | User environment | Fallback directory for per-user data/cache discovery. | Path and storage-device effects only. |
| `LANG` | Locale | Unset or environment | Third non-Windows system language fallback. | UI language only. |
| `LARP_BUILD` | Build label | No override | Compile-time build identifier shown in logs. | Metadata only. |
| `LARP_COMMIT` | Commit label | Git commit or unknown | Override the commit identifier embedded by build.rs. | Metadata only. |
| `LARP_COMMIT_BUILT` | Generated label | Derived from LARP_COMMIT/Git | Internal compile-time output for the startup log, not a user switch. | Metadata only. |
| `LARP_DEFLATE_SRC` | Directory | Vendored libdeflate | Build-time override for the libdeflate source directory. | Different source can change decompression behavior and cost. |
| `LARP_HOST_MAX_WAVE` | Wave-size override | Default translation target | Forces an offline host wave size in larp translate. | Changes emitted DXIL, not live device detection. |
| `LARP_VIEW_LIMIT` | Unsigned view index | Unset | Sets offline view-heap limit for translate or pascal-audit. | Changes generated program/validation environment; match the capture. |
| `LARP_WARP` | 1 | Off | Selects software D3D12 for host validation tools. | Software rendering is slow and not a GPU benchmark. |
| `LC_ALL` | Locale | Unset or environment | Highest-priority non-Windows system language fallback. | UI language only. |
| `LC_MESSAGES` | Locale | Unset or environment | Second non-Windows system language fallback. | UI language only. |
| `LLVM_PROFILE_FILE` | Profile output path | Unset | Selects the instrumented PGO build's output file. | Instrumentation can add overhead; final PGO build is separate. |
| `LOCALAPPDATA` | Directory | User environment | Windows fallback root for local larp data and caches. | Path/storage effects only. |
| `OUT_DIR` | Cargo build directory | Cargo-managed | Stores generated build files. | Build-time disk I/O only. |
| `PATH` | Directory list | Shell environment | Used to locate build/runtime helper executables; includes bare DXC lookup. | Only affects performance through the selected tool/library or search. |
| `PATHEXT` | Windows executable extensions | System default | Used along with PATH for build compiler discovery. | Compiler lookup only. |
| `ProgramFiles` | Directory | System environment | Used to locate installed Microsoft PIX libraries. | Tool discovery only when requested. |
| `RUST_LOG` | Tracing filter | Application default filter | Controls tracing verbosity and targets. | Verbose logging increases CPU and I/O. |
| `SystemRoot` | Directory | C:\Windows fallback | Locates the inbox Windows D3D12 runtime. | Runtime lookup only. |
| `TRACY_CLIENT_SYS_CXXFLAGS` | C++ compiler flags | -DTRACY_NO_CALLSTACK | Build flags for the optional Tracy client. | Instrumentation and build cost only by default. |
| `USERPROFILE` | Directory | User environment | Windows user directory fallback. | Path/storage effects only. |
| `XDG_CACHE_HOME` | Directory | XDG defaults | Overrides the per-user cache root. | Storage choice can affect warm startup. |
| `XDG_CONFIG_HOME` | Directory | XDG defaults | Overrides the Linux config root used for linux.env. | No direct FPS effect. |
| `XDG_DATA_HOME` | Directory | XDG defaults | Overrides the per-user data root. | Storage/path effects only. |
| `RUSTFLAGS` | Compiler flags | Linux build supplies target-cpu=x86-64-v3 if unset | Supplies Rust compiler options; the PGO script requires it unset. | Build options can change compatibility and generated CPU code. |
| `RUSTUP_TOOLCHAIN` | Toolchain name | Repository toolchain | Overrides the compiler selected by the Linux build driver. | Can change build time and CPU code-generation results. |
| `CARGO_ENCODED_RUSTFLAGS` | Cargo-encoded compiler flags | Unset outside the build step | Build-Pgo.ps1 generates its own flags rather than accepting an inherited value. | Instrumentation adds overhead; optimize mode consumes the collected profile. |

</details>

<details>
<summary>Linux and Proton launcher (35)</summary>

| Variable | Values | Default | What it does | Performance impact |
|---|---|---|---|---|
| `SteamDeck` | 1 | Unset outside Steam Deck mode | Labels the Wine host as Steam Deck rather than generic Proton. | Platform detection; not a tuning switch. |
| `AMD_VULKAN_ICD` | ICD name | Unset or detected | Overrides AMD Vulkan ICD selection. | Adapter/driver effects, not Pascal. |
| `GAMEID` | Identifier | Launcher value | Selects the Proton/Steam title identifier used for the launch. | Prefix and launcher integration, not a direct FPS control. |
| `LARP_DLSS_SOURCE_DIR` | Directory | Unset | User-supplied DLL source for Linux setup. | Setup and runtime version choice. |
| `LARP_DRM_SYSFS` | Directory | /sys/class/drm | Overrides DRM discovery for launcher/vendor tests. | Internal discovery/testing override, not a speed switch. |
| `LARP_GAME_EXE` | File or directory | Launcher argument, otherwise unset | Selects the title executable for the Linux launcher. | Choice of input/build, not an FPS knob. |
| `LARP_HOME` | Directory | Unset | Single Linux data/cache base when supplied. | Storage choice affects startup and cache I/O. |
| `LARP_LINUX_CACHE` | Directory | XDG cache larp or LARP_HOME/cache | Selects Linux cache storage. | Storage speed and warm cache state matter. |
| `LARP_LINUX_CONFIG` | File | XDG config larp/linux.env | Selects Linux launcher configuration. | Effects come from the selected settings, not the path. |
| `LARP_LINUX_DATA` | Directory | XDG data larp or LARP_HOME | Selects Linux saves, prefix and data folder. | Path/storage effects only. |
| `LARP_LINUX_DLSS_DIR` | Directory | Linux data/dlss | Selects Linux launcher DLSS files directory. | Backend/version effects only. |
| `LARP_LINUX_FSR_DIR` | Directory | Linux data/fsr | Selects Linux launcher FSR files directory. | Backend/version effects only. |
| `LARP_LINUX_GPU` | auto/nvidia/amd | auto | Selects Linux vendor-specific launcher settings. | May select a different adapter/driver path; keep fixed in A/B. |
| `LARP_LINUX_INHIBIT_IDLE` | 0 disables | On | Prevents display blanking during Linux play. | Session behavior; no direct FPS effect. |
| `LARP_LINUX_LOG` | File | Linux data/play.log | Selects launcher log file. | Logging disk I/O; no rendering change. |
| `LARP_NO_NIX_AUTO` | 1 | Off | Prevents the Linux launcher from entering a Nix shell automatically. | Startup tool selection, not a frame-time setting. |
| `LARP_RADV_TRANSFER_QUEUE` | 1 enables | Off | Opts in to the RADV transfer queue policy. | Linux AMD queue overlap only; not a Pascal setting. |
| `LARP_SYSTEM_COMPAT_TOOLS` | Directory | /usr/share/steam/compatibilitytools.d | Adds the system Proton discovery location. | Selected Proton version can affect rendering and timing. |
| `LARP_VULKAN_ICD_DIRS` | Colon-separated paths | System search | Overrides where the launcher looks for Vulkan ICD manifests. | May select a different Vulkan driver/adapter. |
| `LARP_WIN11` | 0 disables | On for the relevant AMD FSR path | Lets the Linux launcher set Windows 11 reporting for larp in the prefix. | May change FSR compatibility; not a setting for Pascal GPU speed. |
| `PROTONPATH` | Directory | Auto-discovered | Selects a Proton installation. | Proton/vkd3d version can affect performance and correctness. |
| `RADV_EXPERIMENTAL` | Mesa flags | Unset or launcher value | Opts into RADV features, including the launcher transfer-queue setting. | AMD/Linux only; support and impact vary. |
| `VKD3D_CONFIG` | vkd3d-proton flags | Vendor preset or unset | Selects vkd3d-proton settings; can affect pipeline cache identity. | Queue/driver/compatibility effects dependent on flags. |
| `VK_DRIVER_FILES` | Manifest list | Loader default or launcher selection | Overrides Vulkan ICD discovery. | Driver selection can change stability and performance. |
| `VK_ICD_FILENAMES` | Manifest list | Loader default or launcher selection | Legacy Vulkan ICD manifest override. | Driver selection can change stability and performance. |
| `WINEPREFIX` | Directory | Linux data/pfx | Selects the Wine prefix. | Prefix and configuration can affect startup/compatibility. |
| `PROTON_FORCE_NVAPI` | Proton switch | 1 on NVIDIA launcher path | Requests NVAPI support in Proton. | Can change available features and backend selection. |
| `PROTON_FSR4_UPGRADE` | Proton switch | 1 when the selected Proton supports it | Requests the launcher’s FSR4 upgrade behavior. | Can alter GPU cost, image quality and available upscaler implementation. |
| `VKD3D_FILTER_DEVICE_NAME` | Device-name filter | NVIDIA on NVIDIA path | Filters vkd3d-proton adapter selection. | Changes which GPU is eligible for D3D12. |
| `DXVK_FILTER_DEVICE_NAME` | Device-name filter | NVIDIA on NVIDIA path | Filters DXVK adapter selection. | Adapter selection only for components using DXVK. |
| `__GL_SHADER_DISK_CACHE` | NVIDIA driver cache switch | 1 on NVIDIA path | Enables the driver shader disk cache. | Warm compilation and shader stutter; disk space use. |
| `__GL_SHADER_DISK_CACHE_PATH` | Directory | Linux cache/gl-shader-cache | Sets driver shader-cache storage. | Disk speed and warm cache state matter. |
| `__GL_SHADER_DISK_CACHE_SKIP_CLEANUP` | NVIDIA driver switch | 1 on NVIDIA path | Requests that the driver skip automatic cache cleanup. | Retains more entries and can increase disk usage. |
| `PRESSURE_VESSEL_FILESYSTEMS_RW` | Colon-separated paths | Inherited plus launcher paths | Passes selected data/cache directories into the Proton container as writable. | Can determine access to existing caches and saves; no direct renderer change. |
| `PROTON_LOG` | 1 enables | Off | Requests a Proton log for diagnostics. | Extra logging and disk I/O. |

</details>

<details>
<summary>Test harnesses and internal launcher state (38)</summary>

| Variable | Values | Default | What it does | Performance impact |
|---|---|---|---|---|
| `LARP_BCPACK_CASES` | Directory path | Required by the ignored test | Selects BCPack decoder fixtures for the comparison test. | Test workload only. |
| `LARP_BCPACK_TABLES` | Directory path | Required by the ignored test | Selects BCPack lookup tables for the decoder comparison test. | Test workload only. |
| `LARP_EXE` | Launcher-derived path | Selected build output | Internal Linux launcher path for larp.exe. | Do not set for FPS. |
| `LARP_EXE_WIN` | Launcher-derived path | Wine path of LARP_EXE | Internal Linux launcher path translated into Wine syntax. | Do not set manually. |
| `LARP_IDLE_HOLDER_PID` | Process ID | Internal | Tracks the Linux idle-inhibition helper process. | No steady-state rendering impact. |
| `LARP_IDLE_XSET_CYCLE` | X11 state | Internal | Stores the previous X11 blanking cycle. | Internal desktop state only. |
| `LARP_IDLE_XSET_DPMS` | X11 state | Internal | Stores previous X11 display power management settings. | Internal desktop state only. |
| `LARP_IDLE_XSET_SAVED` | Marker | Internal | Tracks whether X11 idle settings were saved. | Internal desktop state only. |
| `LARP_IDLE_XSET_TIMEOUT` | X11 state | Internal | Stores the previous X11 idle timeout. | Internal desktop state only. |
| `LARP_IN_NIX_SHELL` | 1 marker | Unset on initial launch | Prevents recursive Linux launcher re-execution inside Nix. | Startup guard only. |
| `LARP_METER_TEST_ALONE` | Child marker | Unset | Isolates the GPU meter test in a child process. | Test harness only. |
| `LARP_METER_TEST_UNCREATED_CHILD` | Child marker | Unset | Runs GPU meter behavior before resources exist in a child process. | Test harness only. |
| `LARP_NIX_FLAKE_FILES` | Script array | flake.nix and flake.lock | Internal list copied for the launcher's cached Nix environment. | Startup setup only; not a user environment switch. |
| `LARP_PAD_SECONDS` | Seconds | 20 | Duration of the manual controller hardware test. | Test duration only. |
| `LARP_RC` | Launcher exit code | Derived from play.log | Internal Linux exit-status reporting. | No frame-time effect. |
| `LARP_RELAUNCHED_FROM` | Parent marker | Unset on normal first launch | Internal title relaunch bookkeeping, set by the launcher code. | Not a performance setting. |
| `LARP_SWITCH_TEST_EXPECT` | Expected result | Unset | Passes expected switch behavior to a child test. | Test harness only. |
| `LARP_SWITCH_TEST_EXPECT_DRED` | Expected result | Unset | Passes expected DRED state to a child test. | Test harness only. |
| `LARP_SWITCH_TEST_EXPECT_NAMES` | Expected result | Unset | Passes expected object naming state to a child test. | Test harness only. |
| `LARP_SWITCH_TEST_WARN_CASE` | Child case | Unset | Selects the switch warning case to run in a child test. | Test harness only. |
| `LARP_TEST_663_UPSCALER_SCALE` | Test scale | Unset | Selects an upscaler scale in the regression test for issue 663. | Test harness only. |
| `LARP_TEST_CAMERA_FRAME_RATE` | Test value | Unset | Passes a frame-rate value to a camera-related test. | Test harness only. |
| `LARP_TEST_CAMERA_NITS` | Test value | Unset | Passes a brightness value to a camera-related test. | Test harness only. |
| `LARP_TEST_CAMERA_SWITCH` | Test value | Unset | Passes a camera switch value to the related test. | Test harness only. |
| `LARP_TEST_DEBUG_LAYER_CHILD` | Child marker | Unset | Isolates D3D12 descriptor/debug-layer tests. | Test harness only. |
| `LARP_TEST_DS_TRIGGERS_CHILD` | Child marker | Unset | Isolates the DualSense trigger setting test. | Test harness only. |
| `LARP_TEST_F10_CONTROLS_CHILD` | Child marker | Unset | Isolates the F10 controls settings test. | Test harness only. |
| `LARP_TEST_GBV` | Present enables | Unset | Enables GPU-based validation in shader buffer tests. | Can slow those tests; no production setting. |
| `LARP_TEST_RESET_CAMERA_EXPECTED` | Expected result | Unset | Passes an expected camera-reset test case to the child. | Test harness only. |
| `LARP_TEST_SAMPLER_LAYER_CHILD` | Child marker | Unset | Isolates the sampler/debug-layer test process. | Test harness only. |
| `LARP_XMA_REFERENCE` | Directory path | Required by the ignored test | Selects XMA reference decodes for the codec test. | Test data only. |
| `LARP_XMA_STREAMS` | Directory path | Required by the ignored test | Selects saved XMA streams for the codec test. | Test data only. |
| `NIX_LOG` | Directory | Set by the test | Records fake Nix invocations in the launcher regression test. | Test harness only. |
| `XGAMESAVE_TEST_CHILD` | Directory | Unset | Selects a child save-test working directory. | Test harness only. |
| `XGAMESAVE_TEST_OP` | Operation | Unset | Selects the child save-test operation. | Test harness only. |
| `XGAMESAVE_TEST_STOP` | Step | Unset | Selects where to interrupt the save test. | Test harness only. |
| `LARP_ROOT` | Script-derived directory | Windows launcher directory | Internal root used by the bundled batch files. | Configuration paths only; not a user switch. |
| `LARP_OLD_CP` | Saved Windows code page | Internal | Saves the old console code page while the launcher reads a path. | No FPS effect. |

</details>

<details>
<summary>Public Pascal renderer and proxy (34)</summary>

| Variable | Values | Default | What it does | Performance impact |
|---|---|---|---|---|
| `LARP_BOUNDED_REFILL` | 0, off to disable | On | Coordinates upload heap growth and retries. | Can reduce competing refills and memory-pressure stalls. |
| `LARP_CARD_CSV` | Directory path | Unset | Writes GPU timing CSVs when card timings are enabled. | Diagnostic only; keep off for acceptance. |
| `LARP_COLD_SKIP` | 0, off to disable | On | Skips known-clean 2 MiB ranges on eligible shadow refreshes. | Reduces CPU scan work on clean large ranges. |
| `LARP_CORNER_DEPTH_PREPASS` | 1 or comma-separated pixel hashes | Off | Enables a depth prepass for allowlisted, compatible Corner pipelines. | Adds a pass; may cut pixel work where overdraw is high. |
| `LARP_CORNER_PIXEL` | 1 | Off | Enables selected compiler optimizations on two Corner pixel shaders. | Can reduce repeated shader work; no isolated result. |
| `LARP_CULL_FIRST` | 0, off to disable | On | Protects recognized culling chains and allows a bounded proxy retry. | Can stall while a pipeline builds; protects geometry and culling correctness. |
| `LARP_DISPLAY_SIZE` | host or WxH | Unset | Overrides the reported display size. | May alter output workload; match actual resolution in tests. |
| `LARP_DSTORAGE_SIDE_BY_SIDE` | 0 to disable | On when eligible | Allows parallel reads for eligible DirectStorage files. | Can change streaming throughput and hitching. |
| `LARP_DYNAMIC_CHUNK` | Slots; 0 disables | 0 | Reserves dynamic descriptor slots in chunks per recording thread. | Trades unused slots for fewer heap locks. |
| `LARP_FAST_ADDRESS` | 1 | Off | Enables selected shader address and binding optimizations. | Can reduce shader address work; shader-dependent. |
| `LARP_GPU_DETILE` | 1 | Off | Enables eligible GPU-side detiling. | Moves work to the GPU; compare transfer and queue time. |
| `LARP_NATIVE_COMPUTE` | 1 | Off | Opts selected heavy compute shaders into targeted compiler optimizations. | Measure the affected dispatches; no general gain established. |
| `LARP_NOMESH085_LIGHT` | 1 | Off | Builds ambient lighting with the NoMesh 0.8.5 preset. | Changes appearance and shader work; compare matching output. |
| `LARP_PASCAL_CONTACT` | 1 | Off | Builds the Pascal contact variant of the ambient shader. | Changes lighting work; no isolated result. |
| `LARP_PROFILE_HYBRID` | Path to mesh/pixel hash pairs | Unset | Relabels matching GPU timing rows as Hybrid. | Diagnostic classification; does not select the render path. |
| `LARP_PROFILE_TUNED` | 1 | Off | Enables guarded reuse and hoisting on selected shader hashes. | May remove repeated shader work; no universal speedup. |
| `LARP_SUBMIT_AHEAD` | 1, true, on | Off | Offloads ordered title submissions when late submission is available. | Can overlap CPU preparation and GPU work; timing mode can disable it. |
| `LARP_TILE_HEAPS` | 0 to disable | On | Uses separate tiled card heaps where applicable. | Affects allocation and residency behavior; monitor VRAM pressure. |
| `LARP_VISIBILITY_BUFFER` | 1 | Off | Enables the visibility buffer integration with the proxy. | Trades additional passes and scratch memory for potential material reuse. |
| `LARP_WAVE_ROUTES` | 1 | Off | Enables wave-based routing for the supported mesh paths. | Depends on shader and device prerequisites. |
| `LARP_VISIBILITY_ADAPTIVE` | 0 to disable | On in proxy | Enables the proxy adaptive path eligibility and routing rules. | Changes path selection; maintain matched image settings. |
| `LARP_ROUTE_COST` | 0 to disable | On when Adaptive is on | Lets the proxy sample GPU times and select among eligible routes. | Switching off changes both route rules and timing overhead. |
| `LARP_PRECORNER` | 0 to disable | On in proxy | Allows compatible preconverted geometry pipeline creation. | Can move work to compact indices and a vertex shader. |
| `LARP_PRECORNER_INDIRECT` | 0, 1, 2, 3 | 1 | Controls the indirect PreCorner path; modes 2 and 3 allow different classes of uncounted singletons. | Changes route coverage; potential gain depends on workload. |
| `LARP_VISIBILITY_MIN_INDICES` | Minimum indices | 65536 | Sets the workload floor for the proxy visibility/material path. | Lower values can add pass and clear overhead for small draws. |
| `LARP_SCENE_VISIBILITY` | 1 | Off | Allows compatible scene packets to share visibility preparation. | Can reduce repeated setup when the packets are compatible. |
| `LARP_CUTOUT_BATCH` | 0 to disable | On in proxy | Enables eligible cutout preconversion with matching assets and states. | Can reduce repeated geometry work; compare alpha edges. |
| `LARP_VISIBILITY_WORLD` | 0 to disable | On in proxy | Allows compatible world shader pairs to use visibility routing. | Changes compute, raster and material workload. |
| `LARP_VISIBILITY_WORLD_INDIRECT_SAMPLES` | Minimum sample count | Maximum u32 | Sets the sample gate for world visibility with unknown indirect workload. | Lower values can expose more indirect draws to extra passes. |
| `LARP_COMPUTE_MATERIAL` | Minimum static texture operations; 0 disables | 0 | Enables the experimental compute material path above a threshold. | Trades raster material work for GPU compute and memory traffic. |
| `LARP_MESHLET_FILTER` | 1–64; unset disables | Off | Sets the meshlet-filter threshold for the supported 32-lane path. | Adds filtering work; may reduce later geometry and raster work. |
| `LARP_MATERIAL_MIN_SLOTS` | Slot count; 0 disables unfiltered path | 16 | Sets the minimum for unfiltered material tile dispatches. | Avoids setup cost for small batches. |
| `LARP_WORLD_COMPACT` | 0 to disable | On in proxy | Initializes world binning and supporting compaction paths. | Uses extra scratch and setup; can reduce downstream material work. |
| `LARP_GPU_PHASES` | 1 | Off unless gpuprof.txt is present | Enables full proxy GPU timing in addition to selective routing samples. | Can perturb frame time; keep off for acceptance. |

</details>

<details>
<summary>Darner compatibility aliases (13)</summary>

| Variable | Values | Default | What it does | Performance impact |
|---|---|---|---|---|
| `DARNER_CONTROLS` | `auto`, `mnk`, `pad` | Unset | Legacy name for `LARP_CONTROLS`. Fallback when the current variable is absent. | Input preference; no direct rendering throughput change expected. |
| `DARNER_DARK_TITLE` | `auto`, `1`, `0` | Unset | Legacy name for `LARP_DARK_TITLE`. Fallback when the current variable is absent. | Appearance adjustment; no isolated performance result. |
| `DARNER_DISPLAY_MODE` | `windowed`, `borderless` (`fullscreen`/`exclusive`/`borderless-fullscreen` also accepted, all as borderless) | Unset | Legacy name for `LARP_DISPLAY_MODE`. Fallback when the current variable is absent. | Output mode can affect composition, latency or VRAM; not a universal FPS gain. |
| `DARNER_DSTORAGE_STAGING_MB` | `<16..512>` (clamped) | Unset | Legacy name for `LARP_DSTORAGE_STAGING_MB`. Fallback when the current variable is absent. | Controls streaming throughput versus RAM or CPU contention; check loading and frame-time tails. |
| `DARNER_DSTORAGE_WORKERS` | `<1..64>` (clamped) | Unset | Legacy name for `LARP_DSTORAGE_WORKERS`. Fallback when the current variable is absent. | Controls streaming throughput versus RAM or CPU contention; check loading and frame-time tails. |
| `DARNER_HDR` | `0`, `1` (or `off`, `on`) | Unset | Legacy name for `LARP_HDR`. Either name can enable it. | Output mode can affect composition, latency or VRAM; not a universal FPS gain. |
| `DARNER_HDR_MAX_NITS` | `200..10000` | Unset | Legacy name for `LARP_HDR_MAX_NITS`. Fallback when the current variable is absent. | Appearance adjustment; no isolated performance result. |
| `DARNER_HDR_PAPER_WHITE` | `80..500` | Unset | Legacy name for `LARP_HDR_PAPER_WHITE`. Fallback when the current variable is absent. | Appearance adjustment; no isolated performance result. |
| `DARNER_MOUSE_INVERT_Y` | `0`, `1` | Unset | Legacy name for `LARP_MOUSE_INVERT_Y`. Fallback when the current variable is absent. | Input preference; no direct rendering throughput change expected. |
| `DARNER_MOUSE_SENS` | float (e.g. `1.0`, `1.5`) | Unset | Legacy name for `LARP_MOUSE_SENS`. Fallback when the current variable is absent. | Input preference; no direct rendering throughput change expected. |
| `DARNER_TRAINER` | `0`, `1` | Unset | Legacy name for `LARP_TRAINER`. Either name can enable it. | Settings/path or compatibility choice; timing can change indirectly through runtime, cache or mods. |
| `DARNER_VEHICLE_AUTO_CENTER` | `1`/`on`, `auto`, `0`/`off` | Unset | Legacy name for `LARP_VEHICLE_AUTO_CENTER`. Fallback when the current variable is absent. | Input preference; no direct rendering throughput change expected. |
| `DARNER_WHEEL_SCROLL_INVERT` | `0`, `1` | Unset | Legacy name for `LARP_WHEEL_SCROLL_INVERT`. Fallback when the current variable is absent. | Input preference; no direct rendering throughput change expected. |

</details>

Shader compiler defines, localization keys, and fixture-only strings are not launch settings. The old Linux example mentions a UMA variable without a runtime reader in this branch; it is not a supported tuning switch.

Maintain this section with `python3 tools/docs/render_environment.py`; use `--check` to validate source-name coverage and catch stale tables.

<!-- END GENERATED ENVIRONMENT TABLES -->

## Further reading

- [Performance audit](docs/pascal/performance-audit.md): historical measurements, code findings and hypotheses.
- [50 ms test plan](docs/pascal/frame-budget-plan.md): 720p route target and diagnostics.
- [Pascal build status](docs/pascal/build-status.md): scope and historical replay.

## Credits and license

Based on [LarpCity](https://github.com/larpcity/larp) with work from [Meshemu / pascal-gtx10](https://github.com/cicicitroen/pascal-gtx10), [NoMesh 0.8.5](https://github.com/cgz12345/larp-nomesh-patch/tree/2a724bba509957cdc76980daaeb6b5ef175f8706) and [Vodka 0.7.0](https://github.com/skuza-oss/vodka/tree/ad61e45734ef790fe2de3f16e425eb566e48fc2d). The preset adapts selected techniques to this fork. It does not run the Vodka executable.

[Project license](LICENSE) · [Proxy license](tools/pascal-corner/proxy/LICENSE) · [Third-party notices](tools/pascal-corner/proxy/THIRD_PARTY_NOTICES.md) · [Upstream credits](README.upstream.md#credits-contributors--license)

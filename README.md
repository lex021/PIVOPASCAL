![PIVOPASCAL — Adaptive rendering for Pascal GPUs](docs/visuals/pivopascal.png)

# PIVOPASCAL

A Windows x64 fork of [LarpCity](https://github.com/larpcity/larp) for GeForce GTX 10 series cards without hardware mesh shaders. The reference system uses a **GTX 1070 Ti 8 GB**. Other cards remain unverified.

[Windows download](#windows-download) · [Adaptive rendering](#adaptive-rendering) · [Performance](#results) · [Diagnostics](#corner-diagnostics) · [Build guide](#build-from-source) · [Upstream manual](README.upstream.md)

| Choose a version | What you get |
|---|---|
| **[Beta 1 · Windows ZIP](https://github.com/lex021/PIVOPASCAL/releases/download/v0.1.0-beta.1/PIVOPASCAL-v0.1.0-beta.1-Windows-x64.zip)** | Packaged runtime and interactive launcher. The easiest way to try the project. |
| **[Adaptive · source](#quick-start)** | The current experimental branch adds GPU timing, automatic route selection, Cull First and updated lighting. These changes are not in the Beta 1 ZIP. |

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

## Credits and license

Based on [LarpCity](https://github.com/larpcity/larp) with work from [Meshemu / pascal-gtx10](https://github.com/cicicitroen/pascal-gtx10), [NoMesh 0.8.5](https://github.com/cgz12345/larp-nomesh-patch/tree/2a724bba509957cdc76980daaeb6b5ef175f8706) and [Vodka 0.7.0](https://github.com/skuza-oss/vodka/tree/ad61e45734ef790fe2de3f16e425eb566e48fc2d). The preset adapts selected techniques to this fork. It does not run the Vodka executable.

[Project license](LICENSE) · [Proxy license](tools/pascal-corner/proxy/LICENSE) · [Third-party notices](tools/pascal-corner/proxy/THIRD_PARTY_NOTICES.md) · [Upstream credits](README.upstream.md#credits-contributors--license)

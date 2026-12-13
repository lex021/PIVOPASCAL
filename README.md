# PIVOPASCAL · GTX 10 series

Experimental Windows x64 fork of [LarpCity](https://github.com/larpcity/larp) for Pascal GPUs without hardware mesh shaders. The reference card is a **GeForce GTX 1070 Ti 8 GB**. This branch builds `larp.exe` and a matching D3D12 proxy.

[Quick start](#quick-start) · [Results](#results) · [Corner diagnostics](#corner-diagnostics) · [Build guide](#build-from-source) · [Upstream manual](README.upstream.md)

## Windows download

[Download PIVOPASCAL v0.1.0-beta.1 for Windows x64](https://github.com/lex021/PIVOPASCAL/releases/download/v0.1.0-beta.1/PIVOPASCAL-v0.1.0-beta.1-Windows-x64.zip) · [Release notes](https://github.com/lex021/PIVOPASCAL/releases/tag/v0.1.0-beta.1)

1. Extract the complete Windows ZIP to a writable folder on an SSD.
2. Double-click **Run Game Pascal.cmd** in the extracted folder.
3. Paste your game folder or the full path to `game_scarlett_master.exe` and press Enter.

The first run builds local shader and pipeline caches. Keep the folder for future runs. The release includes the runtime and replacement shaders. It requires your own compatible game files. Visibility coverage can differ until local conversions are available.

**Building from the source ZIP.** You need your own game files, a compatible Windows runtime and a Pascal conversion setup. The GitHub source ZIP contains no ready-to-play installation, proprietary SDK binaries, saves, generated game shaders or driver caches.

## Quick start

If you already have the Pascal runtime, use a separate copy for this version. Back up your settings and saves. Close the running game before replacing the runtime files.

1. [Build](#build-from-source) the executable and proxy together. Put both beside the existing `meshemu` directory. Only replace the **app-local** DLL.
2. Copy [Start-Pascal.cmd](tools/pascal-corner/Start-Pascal.cmd) and [Start-Pascal.ps1](tools/pascal-corner/Start-Pascal.ps1) beside `larp.exe`. Double-click the CMD file and enter the game folder or executable path.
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

## Results

GTX 1070 Ti 8 GB · Ryzen 7 3800X · 32 GB RAM · Windows x64 · Series S mode. The game created an FSR 3.1.6 context with a **960×544 maximum render size and 1920×1080 output**. Frame generation was off at startup. These figures describe upscaled output. Native 1080p was not measured here.

| Average draws per frame | Log samples | Median FPS | Median frame time | 95th percentile of sample averages |
|---|---:|---:|---:|---:|
| 6,000–7,999 | 84 | 17.2 | 58.2 ms | 68.7 ms |
| 8,000–9,999 | 39 | 15.6 | 64.1 ms | 74.1 ms |
| 10,000 and up | 14 | 14.6 | 68.6 ms | 78.0 ms |

One play session on December 13, 2026, through 14:16:41 UTC. Each sample is a roughly five-second host report. The last column describes variation between reports, not a per-frame percentile. Draw count groups different scenes by workload. There was no matched-camera A/B run, so these numbers cannot isolate the gain from any one change. Other GPUs are unverified.

**Warm start:** the pipeline report recorded 94,473 creations using stored blobs, zero without blobs and 20,769 shader-cache hits. The driver still spent time creating pipeline objects. A large startup queue alone does not mean the cache was lost.

## What changed

| Area | Behavior in this branch |
|---|---|
| Corner | Converts compatible mesh draws to vertex draws. Shared argument preparation preserves indirect order and respects GPU count buffers. |
| Binding lifetime | Checks whether cached mesh metadata still belongs to the live D3D12 object. Distinct root signatures are accepted only when their stored layouts match byte for byte. |
| Visibility | Compatible geometry can share ID passes, material tiles and meshlet filtering. Coverage depends on available local conversions. |
| Lighting | The NoMesh-inspired preset adjusts indirect light, reflections, near-air brightness and the minimum light in dark scenes. |
| Memory | The launcher requests **3,977 MiB** for streaming. The earlier automatic pool filled at 2,430.6 MiB on the reference PC. Use `-StreamBudget 3000` for a smaller pool. This setting is separate from the NVIDIA shader heap. |
| Scheduling | Submit-ahead, deferred lists, GPU detiling and upload reuse are enabled in the preset. Async compute and detailed GPU profiling stay off by default. |

## Corner diagnostics

Read `logs\*-nomesh085-console.log` under the data root and `meshemu\meshemu.log` beside the executable. Check both logs because proxy drops do not necessarily appear in the host counters.

- **stalePSO / staleSig** count recycled object addresses detected by the proxy. The old mesh metadata is rejected.
- **incompatible** counts root layout mismatches. **notReady** counts indirect draws whose Corner pipeline was unavailable.
- **dropped** is cumulative. Compare two lines several seconds apart while in the game world.

The reference session recorded 20,365,886 direct and 92,143,621 indirect Corner calls, 22 stale PSO entries, zero incompatible layouts and **85 dropped calls** with 85 not-ready events. These are command counts, not frame counts. Missing geometry, temporal trails and lighting issues still need visual checks.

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

Based on [LarpCity](https://github.com/larpcity/larp) with work from [Meshemu / pascal-gtx10](https://github.com/cicicitroen/pascal-gtx10), [NoMesh 0.8.5](https://github.com/cgz12345/larp-nomesh-patch/tree/2a724bba509957cdc76980daaeb6b5ef175f8706) and [Vodka](https://github.com/skuza-oss/vodka). The preset adapts selected techniques to this fork. It does not run the Vodka executable.

[Project license](LICENSE) · [Proxy license](tools/pascal-corner/proxy/LICENSE) · [Third-party notices](tools/pascal-corner/proxy/THIRD_PARTY_NOTICES.md) · [Upstream credits](README.upstream.md#credits-contributors--license)

# Pascal compute variants and streaming

Ported from [Vodka b419376](https://github.com/skuza-oss/vodka/tree/b41937665944205050d39aca516887a53b2796c9) under GPL-3.0. Upstream changes c0014e1 and 682ed12 cover submit-ahead and GPU detiling. The five HLSL programs in vodka/ now use the local descriptor layout. The mip preparation workers use bounded channels. Command execution uses the local queue lifetime and held-list model.

## Rebuild in PowerShell 7

Run Pack.ps1 with absolute -BasePack, a fresh -Out directory and -Dxc pointing to the SDK compiler. Then run NoRT.ps1 with -Pack pointing to that output and the same -Dxc. Keep the adjacent generated source tree until both stages finish. Preserve the original pack for comparison. The first stage replaces native half conversion with f32tof16 for packed storage. The second uses the existing NoRayQuery miss behavior when a DXR shader has no supplied fallback. NoRayQuery cannot reproduce traced hits. Real scene lighting needs visual comparison.

Compile check.cpp from an x64 MSVC developer prompt with cl /EHsc check.cpp d3d12.lib dxgi.lib. Supply one text file with one absolute DXIL path per line, choosing no-rt when present for each heap. This tests driver PSO creation with a test root signature. It never submits the lighting programs. It does not check the runtime root signature, title bindings, frame time or image equivalence.

The experimental launcher keeps async compute off. Use -CpuDetile for CPU texture uploads, -OriginalLighting for the previous entire replacement pack, or -SubmitAhead for dedicated queue submission. The last option is opt-in until real gameplay confirms ordering. The original launcher and executable remain separate. The meshemu/cache junction references the original cache. Never recursively clear its contents.

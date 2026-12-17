# Pascal Corner integration

Based on the merged LARP tree 9815e02d. The Pascal conversion batch and indirect dispatch logic follow the working 8d9059ba snapshot. On a Corner run, the translator keeps the earlier mesh prologue where an optional count plan alone would introduce group memory into a mesh shader with no game LDS. Shaders that genuinely require group memory retain it. Keep the proxy, shader replacements and the application together when comparing builds.

## Source credits

The performance changes adapt [cgz12345/larp-nomesh-patch v0.7.0](https://github.com/cgz12345/larp-nomesh-patch/tree/7ee26524a3f9e7cbcf254dc9af7e9bec6d2c4f16) and work credited by that project to [skuza-oss/Vodka v0.5.5](https://github.com/skuza-oss/vodka/tree/8c65543e1b02bdb7c3c84e28a6f285f5685c7121), GPL-3.0-or-later. See [upstream notices](https://github.com/cgz12345/larp-nomesh-patch/blob/v0.7.0/THIRD-PARTY-NOTICES.md), the existing LARP license and the D3D12 Memory Allocator license in the vendored sources.

- Descriptor pages, range filtering and two-way shape cache. Already-created textures use single publication after initialization.
- Interleaved upload batches of 16 or more records can bypass planning for at most eight destinations when writes are provably disjoint. Other batches retain the ordered planner.
- Best-fit buffer placement with adaptive growth, idle heap reclamation and completed staging arena reuse. Main's heap-creation cooldown and residency handling remain in place.
- Exact integer extension and truncation folding, motion-vector interpolation fixes and cadence checks for frame generation.
- The existing AVX2 BCPack decoder, Fat LTO profile, Pascal proxy, Helix integration, non-DXR lighting choices and main's D3D12 barrier model remain in use.

## Validation

The local conversion sample covers 56 unique mesh and pixel pairs from the same timing log. All 56 converted before and after. Corner variants rose from 26 to 55. The 55 remained available after the optimizer changes. Extending the check to three timing logs yielded 105 game pairs and 104 distinct DXIL pairs. 103 game pairs had Corner variants and two used fallback. These counts do not estimate frame rate or draw coverage.

Cache: PARTIAL. The shader code and the Corner setting affect translation identity. Keep existing blobs and manifests. The application may rebuild incompatible entries. No driver, adapter or capture identity checks have been bypassed.

## Two experimental Corner variants

The two fallback cases above now also have offline-generated v11 variants. The converter changes are in tools/pascal-corner. Start from [pascal-gtx10](https://github.com/cicicitroen/pascal-gtx10/tree/c9ebe03ae821de851b0ec4f6c7a3b1228426157f/meshemu/conv) (GPL-3.0-or-later). Apply converter.patch from the conv directory with git apply --ignore-space-change, copy special.rs into its src directory, and build with cargo build --release --locked. The converter needs the matching dxcompiler.dll alongside it.

Use the corner command on an isolated dump containing the two pairs, with a matching v10 input cache, MESHEMU_WAVE_READS=all and an empty --out directory. Check both results and copy the .cv11.dxil files before their .meta11 files. Leave v10 untouched. The proxy checks v11 metadata and bytecode before checking old refusal markers. Use Set-ExtraCorner.ps1 -Root <launch directory> -Disable to hide just those metadata files before launch, or omit -Disable to enable them again.

The cell traversal case takes the original single-cell path per vertex. The quad case re-evaluates read-only producer blocks for four lanes. Neither is proven pixel-equivalent or faster on hardware. DXIL validation and linkage passed for both. Two original program pairs share one translated pair, so the complete sample has 105 game pairs and 104 distinct converted pairs.

## Corner index slice and converter cache

After applying the converter changes above, run Install-Slice.ps1 -Converter <path-to-conv> from tools/pascal-corner, then git apply memo.patch in the converter directory using the absolute patch path. Build with cargo build --release --locked and use the matching dxcompiler.dll. Use a fresh output directory for each offline run. Existing rev 3 entries are deliberately kept intact. CORNER_REFERENCE=1 retains the original vertex code and CORNER_NO_MEMO=1 disables the process-local conversion cache.

The index pass retains stores, branch predicates and their SSA dependencies, including phi and loop dependencies. Paths that cannot reach any primitive store branch to the join. Calls outside the pure operation allowlist retain the old shader. The vertex attribute pass, pixel tests and draw order are unchanged. Cache keys compare all input bytes under fixed process options. Special pair-specific conversions bypass the cache, and each VS/PS linkage is checked separately. check-vs.cpp tests creation with a standalone depth-only PSO, never pixel correctness or gameplay performance.

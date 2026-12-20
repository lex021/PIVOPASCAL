// The entries of `by_hash::PROFILES`: per-shader optimization profiles (`OptProfile`),
// keyed by the program's 16-hex BLAKE3 hash. This file is not in `crate::sources()`: each
// program's cache key takes what applies to it (`crate::emit::rules_for`).
//
// Adapted from @frizzynero (nerofrizzy/Whiskey v0.1.1). Every entry selects only
// semantics-preserving IR CSE/LICM/descriptor/sinking/rematerialization/wide-load
// scope without altering floating-point math or Radeon branch workarounds.
&[
    // --- Compute Shader Profiles ---
    // Keep this selection local to the individual rules_for digest. Passing
    // LARP_SHADER_PROFILES on startup also rekeys unrelated translations.
    #[cfg(feature = "hot6")]
    (0x922e1d0ee1e19a85, OptProfile::RematOnly), // ShadowCascadesAlpha
    #[cfg(not(feature = "hot6"))]
    (0x922e1d0ee1e19a85, OptProfile::NoHoist),
    #[cfg(feature = "compute-algebra")]
    (0x2dc364df5d3278b8, OptProfile::RematWide), // FinalGather_0_1_1_0
    #[cfg(feature = "compute-algebra")]
    (0x940c2635dc1312f4, OptProfile::RematWide), // FinalGather_1_1_1_0
    #[cfg(feature = "compute-algebra")]
    (0x34fb51b8a0312e82, OptProfile::NoHoistWide),
    #[cfg(feature = "compute-algebra")]
    (0x5cf00dc39042edaf, OptProfile::NoHoistWide),
    #[cfg(not(feature = "compute-algebra"))]
    (0x5cf00dc39042edaf, OptProfile::BalancedRemat),
    #[cfg(feature = "hot6")]
    (0xbe6ce5d849d51127, OptProfile::NoHoistRemat), // ShadowCascades
    #[cfg(not(feature = "hot6"))]
    (0xbe6ce5d849d51127, OptProfile::BalancedSinkRemat),
    #[cfg(feature = "hot6")]
    (0x8bbcbda6008eaa37, OptProfile::RematWide), // Gather_Classified_2
    #[cfg(feature = "hot6")]
    (0x915ed81ea580a276, OptProfile::NoHoistWide), // Gather_Classified_3
    #[cfg(feature = "hot6")]
    (0x776d835da5ffa646, OptProfile::NoHoistWide), // Gather_Classified_18
    #[cfg(feature = "hot6")]
    (0x87df99711607dd60, OptProfile::NoHoistWide), // Gather_Classified_19
    #[cfg(feature = "compute-batch")]
    (0x0184869d6e47e5fa, OptProfile::NoHoistWide), // Gather_Classified_8
    #[cfg(feature = "compute-batch")]
    (0x037ba4fa5aecbf89, OptProfile::NoHoistWide), // Gather_Classified_15
    #[cfg(feature = "compute-batch")]
    (0x0a4eca09cad151c0, OptProfile::NoHoistWide), // Gather_Classified_31
    #[cfg(feature = "compute-batch")]
    (0x26cf79a814c4a7c8, OptProfile::NoHoistWide), // Gather_Classified_25
    #[cfg(feature = "compute-batch")]
    (0x2862e80ae0bfbd1f, OptProfile::NoHoistWide), // Gather_Classified_5
    #[cfg(feature = "compute-batch")]
    (0x481d8caa494c661c, OptProfile::NoHoistWide), // Gather_Classified_22
    #[cfg(feature = "compute-batch")]
    (0x5d31643ffcd84085, OptProfile::NoHoistWide), // Gather_Classified_27
    #[cfg(feature = "compute-batch")]
    (0x756fa3f4e4b4e935, OptProfile::NoHoistWide), // Gather_Classified_29
    #[cfg(feature = "compute-batch")]
    (0x7c1419b5888b6d38, OptProfile::NoHoistWide), // Gather_Classified_4
    #[cfg(feature = "compute-batch")]
    (0x84eafa50504bc9ef, OptProfile::NoHoistWide), // Gather_Classified_16
    #[cfg(feature = "compute-batch")]
    (0x85f8e9aba7fde2a6, OptProfile::NoHoistWide), // Gather_Classified_20
    #[cfg(feature = "compute-batch")]
    (0x8a7b68076089f7a8, OptProfile::NoHoistWide), // Gather_Classified_17
    #[cfg(feature = "compute-batch")]
    (0x90f66a7ce8cd6085, OptProfile::NoHoistWide), // Gather_Classified_7
    #[cfg(feature = "compute-batch")]
    (0x9c6637ef8c1f1d96, OptProfile::NoHoistWide), // Gather_Classified_13
    #[cfg(feature = "compute-batch")]
    (0xa76402b7158613cf, OptProfile::NoHoistWide), // Gather_Classified_23
    #[cfg(feature = "compute-batch")]
    (0xb3077d23eaff71b8, OptProfile::NoHoistWide), // Gather_Classified_14
    #[cfg(feature = "compute-batch")]
    (0xb4939788e50c1ed7, OptProfile::NoHoistWide), // Gather_Classified_12
    #[cfg(feature = "compute-batch")]
    (0xbc6ca78d5425c179, OptProfile::NoHoistWide), // Gather_Classified_1
    #[cfg(feature = "compute-batch")]
    (0xc33149466b5352ed, OptProfile::NoHoistWide), // Gather_Classified_28
    #[cfg(feature = "compute-batch")]
    (0xc7feccae4e01e454, OptProfile::NoHoistWide), // Gather_Classified_0
    #[cfg(feature = "compute-batch")]
    (0xce30cb330ef34306, OptProfile::NoHoistWide), // Gather_Classified_10
    #[cfg(feature = "compute-batch")]
    (0xdb18772fff8e2c62, OptProfile::NoHoistWide), // Gather_Classified_21
    #[cfg(feature = "compute-batch")]
    (0xdd1a1a8167ae636e, OptProfile::NoHoistWide), // Gather_Classified_24
    #[cfg(feature = "compute-batch")]
    (0xdf3aef23e6df0b24, OptProfile::NoHoistWide), // Gather_Classified_6
    #[cfg(feature = "compute-batch")]
    (0xe5008781a83e9e6d, OptProfile::NoHoistWide), // Gather_Classified_26
    #[cfg(feature = "compute-batch")]
    (0xede59e0c382bd4d9, OptProfile::NoHoistWide), // Gather_Classified_30
    (0x6bb493a39685ddcc, OptProfile::AggressiveRemat),
    (0x919bafe017d59512, OptProfile::NoHoistWide),
    (0xf133e35efed2a48a, OptProfile::AggressiveSinkRemat),
    #[cfg(feature = "compute-algebra")]
    (0xdf11dcd012cd7382, OptProfile::NoHoistWide),
    #[cfg(not(feature = "compute-algebra"))]
    (0xdf11dcd012cd7382, OptProfile::BalancedRematWide),
    (0x0a5ecfee6b79e13b, OptProfile::AggressiveSinkRemat),
    (0xa3d1a26ad0c8c2cd, OptProfile::NoFixed),
    (0x1c8165626a581de4, OptProfile::NoHoist),
    (0x20b78ee12ecdb57d, OptProfile::BalancedSinkRemat),
    (0xcf7a9d328289d2a8, OptProfile::LoopOnlyDescWide),
    (0x348e1e8c414c7eca, OptProfile::NoFixed),
    (0x9938c251a313fe28, OptProfile::LoopOnlyDescWide),
    (0xab5455fc6abb804f, OptProfile::NoFixed),
    (0x9c15f00bc28065f6, OptProfile::AggressiveSinkRematWide),
    (0x5a51983c7d66607b, OptProfile::WideLoads),
    (0xd6dba265fd10bc2b, OptProfile::AggressiveSinkRematWide),
    (0x7a071f906f98311b, OptProfile::WideLoads),
    (0x407e2119439e40e1, OptProfile::WideLoads),
    (0x9be0368502fe75a0, OptProfile::WideLoads),
    (0xb6df66af105d8b2d, OptProfile::LoopOnlyDescWide),
    (0xbba90b2f0ff2eada, OptProfile::LoopOnlyDescWide),
    (0x5b6eed17c131f881, OptProfile::NoHoistWide),
    (0x231d2daa66789312, OptProfile::LoopOnlyDescWide),
    (0xd9978c76c746d809, OptProfile::WideLoads),
    (0x9a6eb0b35e956927, OptProfile::LoopOnlyDescWide),

    // --- Pixel & Paired Mesh Shader Profiles ---
    (0x48e74d16cbfa45e3, OptProfile::BalancedRematWide),
    (0xa944b2f732760372, OptProfile::BalancedRematWide),
    (0xe5a6ec7657990b89, OptProfile::NoHoistWide),
    (0x21e71a8255a23fba, OptProfile::NoHoist),
    (0x94d281151ca58b4f, OptProfile::LoopOnlyDescWide),
    (0xef5409053e14aa82, OptProfile::LoopOnlyDescWide),
    (0x6695d7f5e3f6d351, OptProfile::WideLoads),
    (0x818a9a0ec6a53abb, OptProfile::AggressiveSinkRemat),
    (0x093c64546c55554e, OptProfile::AggressiveSinkRemat),
    (0x78a7a69c077ecfdc, OptProfile::BalancedSinkRemat),
    (0xb36c288fccc767b0, OptProfile::BalancedSinkRemat),
    (0x3488a0567a9d10df, OptProfile::WideLoads),
    (0x8fc72d8fa74c12f0, OptProfile::WideLoads),
    (0xa0f0a3c97bd2074d, OptProfile::NoHoistWide),
    (0x4ee6e34d8e008c63, OptProfile::NoHoistWide),
    (0x398971d1222d8f95, OptProfile::Aggressive),
    (0x1cd9bc634417a981, OptProfile::BalancedRemat),
    (0x3711fdad456538a1, OptProfile::RematOnly),
    (0xea2eadde55090b27, OptProfile::RematOnly),

    // --- Explicit Standard Pins (prevent Auto Balanced heuristic from hurting hot-loop shaders) ---
    (0xbad01f53f53248e5, OptProfile::Standard),
    (0x117143a278e9a631, OptProfile::Standard),
    (0x6318f669e4f17d65, OptProfile::Standard),
    (0x1af4a50c7fb40c97, OptProfile::Standard),
    #[cfg(feature = "compute-algebra")]
    (0x8cb27ccf2d50c606, OptProfile::WideLoads),
    #[cfg(not(feature = "compute-algebra"))]
    (0x8cb27ccf2d50c606, OptProfile::Standard),
    #[cfg(feature = "compute-algebra")]
    (0x982f3cccd5c04294, OptProfile::WideLoads),
    #[cfg(not(feature = "compute-algebra"))]
    (0x982f3cccd5c04294, OptProfile::Standard),
    (0x488b12f581b37bfc, OptProfile::Standard),
]

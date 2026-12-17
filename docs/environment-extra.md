# Additional environment variables

This companion registry records variables not listed in the [original CLI and environment reference](environment-variables.md), including branch-specific, diagnostic and Linux options. The [README table](../README.md#environment-variables) is generated from both references. Values are applied only in the build or platform that reads them. “Off” also covers an unset opt-in; “unset” means no explicit environment override, not always a disabled feature.

Do not use diagnostics, capture or test switches as FPS presets. Use the same game save, camera route, cache state, runtime, driver, backend and image settings when comparing builds.

### Rendering, streaming and CPU scheduling

| Variable | Values | Default | Description | Performance |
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

### Input, window and overlay additions

| Variable | Values | Default | Description | Performance |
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

### Diagnostics, recording and benchmarks

| Variable | Values | Default | Description | Performance |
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

### Build, offline tools and external environment

| Variable | Values | Default | Description | Performance |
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

### Linux and Proton launcher

| Variable | Values | Default | Description | Performance |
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

### Test harnesses and internal launcher state

| Variable | Values | Default | Description | Performance |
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

### Public Pascal renderer and proxy

| Variable | Values | Default outside preset | What it does | Performance impact |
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

### Darner compatibility aliases

| Legacy variable | Current variable | Precedence |
|---|---|---|
| `DARNER_CONTROLS` | `LARP_CONTROLS` | Fallback when the current variable is absent. |
| `DARNER_DARK_TITLE` | `LARP_DARK_TITLE` | Fallback when the current variable is absent. |
| `DARNER_DISPLAY_MODE` | `LARP_DISPLAY_MODE` | Fallback when the current variable is absent. |
| `DARNER_DSTORAGE_STAGING_MB` | `LARP_DSTORAGE_STAGING_MB` | Fallback when the current variable is absent. |
| `DARNER_DSTORAGE_WORKERS` | `LARP_DSTORAGE_WORKERS` | Fallback when the current variable is absent. |
| `DARNER_HDR` | `LARP_HDR` | Either name can enable it. |
| `DARNER_HDR_MAX_NITS` | `LARP_HDR_MAX_NITS` | Fallback when the current variable is absent. |
| `DARNER_HDR_PAPER_WHITE` | `LARP_HDR_PAPER_WHITE` | Fallback when the current variable is absent. |
| `DARNER_MOUSE_INVERT_Y` | `LARP_MOUSE_INVERT_Y` | Fallback when the current variable is absent. |
| `DARNER_MOUSE_SENS` | `LARP_MOUSE_SENS` | Fallback when the current variable is absent. |
| `DARNER_TRAINER` | `LARP_TRAINER` | Either name can enable it. |
| `DARNER_VEHICLE_AUTO_CENTER` | `LARP_VEHICLE_AUTO_CENTER` | Fallback when the current variable is absent. |
| `DARNER_WHEEL_SCROLL_INVERT` | `LARP_WHEEL_SCROLL_INVERT` | Fallback when the current variable is absent. |

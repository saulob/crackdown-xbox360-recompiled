# ReXGlue patches

Baseline: ReXGlue v0.15.0 (`patches/rexglue-sdk/baseline.env`), the only supported SDK. Only `rexruntime` and `rexgpu-xenos` are rebuilt, and the
result is installed over the stock files in `tools/rexglue`. The game compiles against the stock SDK headers, so a patch
must not move virtual functions or data members of classes the generated game code uses.

`NNNN-name.patch` applies on both platforms, `NNNN-name.windows.patch` only on Windows and `NNNN-name.linux.patch` only on
Linux. Numbers are unique and patches apply in name order; gaps are fine. 111 patches are common, 36 are Windows only and
6 are Linux only, so 147 apply on Windows and 117 apply on Linux. The Vulkan patches are common because the Windows
runtime builds the same Vulkan backend; the launcher still offers only Direct3D 12 on Windows. Patches 0005, 0052, 0095, 0129, 0130, 0131 and 0132
change the code generator and are the reason `tools\codegen.ps1` builds its own `rexglue.exe`; the rest change the runtime
and the GPU plugin.

| # | Platform | Purpose |
|---|----------|---------|
| 0001 | all | `XamReadTileToTexture` ABI fix (achievement icons) |
| 0003 | all | physical heap release order |
| 0004 | all | excluded audio channels |
| 0005 | all | codegen: `vpkd3d128` reads its source in place |
| 0006 | windows | D3D12 occlusion query results written when the submission completes (Agency target indicators) |
| 0007 | all | XMA context synchronisation fixes |
| 0008 | all | stop guest threads on title termination, with a timeout |
| 0009 | all | RenderDoc: detect only when already loaded |
| 0010 | windows | D3D12 adapter preference (high-performance GPU) |
| 0011 | all | Vulkan device preference |
| 0012 | all | log host MSAA 2x support |
| 0013 | linux | SPIR-V texture exponent adjust |
| 0014 | linux | cache the Vulkan swapchain paint pipeline |
| 0015 | all | timer queue blocks instead of spinning |
| 0016 | all | batch performance counter reads |
| 0017 | all | vblank thread sleeps until due |
| 0018 | windows | vblank thread priority |
| 0019 | all | command processor waits instead of polling |
| 0020 | all | WAIT_REG_MEM woken by vblank |
| 0021 | windows | high-resolution sleep |
| 0023 | all | UI repaint once per guest frame |
| 0025 | all | draw path: Xenia defaults for `primitive_processor_cache_min_indices` and `clear_memory_page_state` (the reused request allocation is upstream since v0.15, `merged_ranges_`) |
| 0026 | all | guest critical sections poll briefly before a kernel wait |
| 0027 | linux | idle command thread waits without the alertable flag |
| 0028 | linux | `WaitMultiple` backs off on lock contention instead of spinning |
| 0030 | all | render target transfers cut around rectangles a draw provably overwrites; stencil bits tracked per depth target |
| 0031 | all | per-tile stencil bits and a conservative first row for ownership claims |
| 0032 | all | resolve dumps only EDRAM tiles drawn since the last dump |
| 0033 | all | command processor guest memory writes wake `WaitOnAddress`/futex waiters; `src/gpu_fence_wait.cpp` is the waiter |
| 0034 | windows | early submission only while fewer than three are in flight, `PollBackgroundWork` finishes pending occlusion queries, no `direct_host_resolve` preflight |
| 0035-0037 | windows | D3D12 halves of 0030-0032 |
| 0038-0040 | all | Vulkan halves of 0030-0032, submissions and occlusion queries |
| 0041-0043 | all, windows, all | resolves copied straight into the textures that sample them (`resolve_copy_into_textures`) |
| 0044-0046 | all, windows, all | above Original resolution, a resolve kept only in its texture is written back to memory when needed (`resolve_defer_writeback`) |
| 0047-0049 | all, windows, all | `internal_render_scale` 100/75/50: host render targets below the render resolution |
| 0050 | all | XMA context loop layout acquire loads |
| 0051 | all | audio callbacks paced at the hardware's steady rate (`audio_callback_pacing`) |
| 0052 | all | codegen: bit-exact `vrsqrtefp` estimate instead of an exact 1/sqrt; the helper is emitted into the generated `crackdown_pch.h` because the game compiles against the stock SDK headers; regenerate with `tools\codegen.ps1` |
| 0053 | all | Vulkan occlusion query results, the counterpart of 0006: the guest's begin and end blocks are separate, and the end block stays unfinished until the submission completes |
| 0054 | all | keyboard and mouse binds also reach `XInputGetKeystroke` (menus such as Press Start), with the SDL driver's repeat timing |
| 0055 | all | mouse look sets the right stick from mouse speed (`mnk_mouse_scale`, `mnk_mouse_deadzone`), so slow movement still turns the camera; `mnk_mouse_stick` lets a title switch the mouse-derived stick off for its own mouse look |
| 0056 | all | `readback_resolve_max_bytes`: with `readback_resolve` on, only resolves of at most this many bytes are copied back to guest memory; larger ones stay GPU-only and may defer their writes (`resolve_defer_writeback`) |
| 0057 | windows | D3D12 half of 0056 |
| 0058 | all | Vulkan half of 0056 |
| 0059 | all | a read fault on an uncommitted page in 0x70000000-0x70FFFFFF (save-load) maps one zeroed page, at most 8 pages, each logged as `[SAVE_RECOVERY]`; writes and other ranges are not recovered |
| 0060 | all | `XamEnumerate` sets the item count to zero before any error return and no longer copies an uninitialised value (an unimplemented `XamCreateEnumeratorHandle` made the title walk off its stack) |
| 0061 | all | `KeSaveFloatingPointState` and `KeRestoreFloatingPointState` stubs warn on the first call only (the title calls them every frame) |
| 0062 | all | the "Incorrect resolve sample selected" warning is logged once per sample/depth/MSAA combination; the fallback is unchanged |
| 0063 | all | an unhandled guest fault also logs `[SAVE_CRASH]` with the page's allocation and its place relative to the faulting thread's stack (from the PCR): own stack, guard, the page above, or other memory |
| 0064 | all | upstream since v0.13.0 (530adab logs the invalid texture fetch warning once per signature); not in the v0.13 stack |
| 0065 | all | 0059 recovers only free or reserved pages away from the faulting thread's stack and its guard pages, never a page adjacent to one it already recovered, and nothing when the stack is unknown |
| 0066 | all | a read-only open that finds nothing (`NO_SUCH_FILE`, `OBJECT_NAME_NOT_FOUND`, `OBJECT_PATH_NOT_FOUND`, which v0.14 returns for a missing folder or mount), a directory create that finds the directory already there and a path to no mount log at debug instead of warning/error; other `NtCreateFile` failures still warn, once per operation, status and path (`RepeatedFailureFilter`, a fixed table with a summary at powers of two) |
| 0067 | linux | when SDL video cannot start, stderr also gets the SDL error and the graphical-session hint (DISPLAY for X11, WAYLAND_DISPLAY for Wayland) before the normal failure exit |
| 0068 | all | the guest time base is read without a lock: it runs at one ratio from the last ratio change, so reading it no longer takes the clock mutex on every `mftb` |
| 0069 | all | the command processor also wakes `WaitOnAddress`/futex waiters after its read pointer and scratch register writebacks (the Direct3D ring waits in `src/gpu_fence_wait.cpp`) |
| 0070 | all | on Windows a missing host file is not searched for again by listing its folder after the exact name was not found (names are case-insensitive); `NtQueryFullAttributesFile` translates its path once |
| 0073 | windows | an occlusion query index is reused only after the pending query that held it has its result |
| 0078 | all | `gpu_invalidation_expand_pages` (16; 64 is the original whole block) limits the pages a CPU write drops to an aligned group, unless `exact_write_invalidation` is on (the lock-free valid-page return is upstream since v0.15, `AreAllPagesValidUnlocked`) |
| 0080 | all | `gpu_draw_state_memo`: an update claiming the same render target ranges as the previous one, with the ownership unchanged since, skips the ownership walk |
| 0081 | windows | `d3d12_async_submission`: a "D3D12 Submission" thread replays, executes and signals the recorded submissions in order, and a swap waits for it to drain; `d3d12_async_submission_draws` (2000) also ends a submission between draws outside occlusion queries. The thread is joined in the command processor's destructor and a repeated start does not create a second worker |
| 0082 | windows | D3D12 half of 0080: draws without transfers or clears skip the transfer pass, and sampler parameters are recomputed only when the shader, a fetch constant or `anisotropic_override` changed |
| 0083 | windows | `gpu_host_threads_avoid_cpu0`: the command processor and submission threads run on the process's CPUs except 0 and 1 when it has at least 8 in one processor group |
| 0084 | all | the ImGui drawer applies the cursor shape ImGui asked for through `SDL_SetCursor`, which nothing did otherwise (`imgui_drawer.cpp`), so launcher hyperlinks show the hand cursor |
| 0085 | all | `DetachFileSink` removes and closes the rotating file sink without destroying loggers, so a controlled hard exit can delete the session log without freeing logger state other threads may still use |
| 0086 | all | `XamLoaderLaunchTitle` keeps the expanded launch path in an owning `std::string`; a `std::string_view` pointed into the temporary from `utf8_join_guest_paths()` for a relative XEX name (`-Wdangling-assignment-gsl`) |
| 0087 | all | `RtlCompareStringN` compares up to the shorter real length (0xFFFF = `strlen`) and then orders by length, as `RtlCompareString`; before, "abc" and "abcd" compared equal |
| 0088 | windows | D3D12 texture load: `host_slice_size_base` starts at 0 (a `-Wuninitialized` false positive; the conditional lvalue write is not tracked, and every read follows a write) |
| 0089 | all | draw extent estimate: a negative scissor edge no longer counts as the 8192 "no scissor" case (signed comparison against `int32_t(xenos::kTexture2DCubeMaxWidthHeight)`); non-negative scissors are unchanged |
| 0090 | windows | D3D12 render target cache: the direct resolve success/fallback counters that 0034 left unused are removed (the class is private to the GPU plugin) |
| 0091 | all | warning cleanup without behaviour change except `MakePacketType0`, which now sets its one-register bit (its only caller passes false): `void*` casts for the deliberate texture-key `memcpy`/`memset`, unused parameter names, initializer lists in declaration order, unsigned `-1` sentinels, no pessimizing `std::move`, range-loop references, `= {}` for `X_SLIST_HEADER`, and an unused lambda capture |
| 0092 | windows | Windows half of 0091 and 0093: full `D3D12_HEAP_PROPERTIES` initializers, a missing `override`, explicit `GetProcAddress` casts, an unused lambda capture and an unused local |
| 0093 | all | unused locals removed where their initializer has no side effect; guest-memory reads, FidelityFX-only locals and the only use of a parameter keep their evaluation with `[[maybe_unused]]` |
| 0094 | all | a passive input-activity callback reports each device's changed state from `InputSystem::GetState`; the cursor policy reads it without altering gamepad state, merging or device assignment |
| 0095 | all | codegen: `vmaddfp`/`vnmsubfp` (and the 128 forms) round once like the hardware, and `vmsum3fp128`/`vmsum4fp128` sum in double and round once (Xenia's order) instead of `dpps`; with two roundings a unit length could round above 1.0. The helpers are emitted into the generated `crackdown_pch.h`: with `-mfma` or on ARM64 they use the native fused multiply-add, otherwise x64 checks the CPU once and uses `vfmadd213ps` on FMA3 hosts and the exact round-to-odd emulation elsewhere, with the same bits, so FMA3 is not required |
| 0096 | all | XMA `Work()`: a partly delivered frame keeps draining after the input runs out, an input-starved context sets its output write offset to the read offset, and output is invalidated only when the ring is full, so voices no longer stall for good after a long host hitch |
| 0097 | windows | `rex::bit_scan_forward` is inline in `math.h` instead of defined in the runtime DLL: the GPU plugin calls it in its per-draw loops (constant maps, render target and texture bindings), and every call went through the import table. The runtime no longer exports it; nothing outside the SDK calls it. The Linux counterpart is 0153 |
| 0098 | windows | the GPU plugin builds with ThinLTO in Release (`/opt:lldlto=3`), so the command processor's per-draw path (render target, texture and pipeline caches, shared memory, register file) inlines across its translation units |
| 0099 | windows | `gpu_skip_unchanged_constant_writes` (on): when the game rewrites float, bool, loop or fetch constants with the values they already have, the D3D12 command processor keeps the uploaded constant buffers, the texture bindings and the sampler memo instead of rebuilding them for the next draw. Vertex buffer residency is still reset on every fetch constant write, since the game may have rewritten the vertex data at the same address |
| 0100 | windows | the texture cache indexes its textures by base page, so `FindResolveCopyTargets` looks at the textures on the resolve's page instead of scanning all of them on every resolve. The Linux counterpart is 0154 |
| 0101 | windows | D3D12 per-draw loops: vertex buffer residency is invalidated a 64-bit mask at a time instead of a bit at a time, the used float constants are copied a run of consecutive constants per `memcpy`, and the stencil tile bits are read and added in up to two contiguous runs that vectorize instead of a byte at a time with wrapping |
| 0102 | windows | profile-guided optimization of the GPU plugin in Release: `REXGPU_PGO_USE` names a merged profile to optimize it with, and `tools\rexruntime-patch.ps1` sets it to `patches\rexglue-sdk-pgo\rexgpu-xenos.profdata` when that file exists (see [build-workflow.md](build-workflow.md#profile-guided-optimization-of-the-gpu-plugin)) |
| 0103 | windows | `d3d12_present_latency_wait` (on, restart): the swap chain has a frame-latency waitable object (at most 2 frames queued) and painting waits on it before recording, so a V-Sync forced by the driver no longer makes `Present` wait for a back buffer on the direct queue the GPU emulation submits to; `ResizeBuffers` keeps the same flags and the handle is closed with the swap chain |
| 0104 | all | `xex_patch` (runtime option): the guest path of the XEX patch applied to the main module, instead of the `.xexp` next to the XEX. The Title Update 6 guest sets it to `update:\Default.xexp` with `--update_data_root` pointing at the installed update, so the patch never sits in the game folder the base build reads. A patch file is not given a patch of its own; with the option set, a missing file fails the load. Unset, nothing changes |
| 0105 | all | self-suspend (`XThread::Suspend` on self, `XThread::SelfSuspend`) and `XObject::SignalAndWait` participate in `GuestWait` and `CheckTitleTermination` so a self-suspended guest thread does not stall title shutdown |
| 0106 | all | `xeKeKfAcquireSpinLock` checks `XThread::CheckTitleTermination` in its spin loop so guest threads spinning on a held lock exit on title termination while host workers keep spinning |
| 0107 | all | `UserModule` stores the manifest key it was wired under in `LoadUserModule`, and `UnloadUserModule` unregisters and unloads using that key instead of the absolute VFS path |
| 0108 | all | `BaseHeap::Release` bounds-checks the address and logs the failing address and heap base |
| 0109 | all | `XexModule::ReadImage` no longer resets the whole `0x80000000` heap, preserving page-table regions of already-loaded XEX modules |
| 0110 | all | keep host FP exception masks set in `FPSCRRegister::setcsr`/`loadFromHost`, `FunctionDispatcher::Execute`/`ExecuteInterrupt`, and `XHostThread::Execute` |
| 0111 | all | validate `PhysicalHeap::Protect` ranges before clearing write watches, combine all guest pages in a larger host page for watch enable/unprotect, use `size_t` page-run lengths, and verify host granularity matches `PhysicalHostOffset` on `Memory::Initialize` |
| 0112 | all | fix kernel object leaks and invalid handle paths (`xam_net`, `xboxkrnl_io`, `XSocket::Close`), implement `ObReferenceObject` safely for registered guest objects, guard null `ObDereferenceObject`, and skip redundant recursive lock in `XObject::GetNativeObject` |
| 0113 | all | `include/rex/graphics/device_loss.h` atomic first-fault GPU device-loss monitor, D3D12/Vulkan error classification, recursion-guarded diagnostics, bounded Vulkan VRAM fallback helper, idempotent `CommandProcessor::Shutdown`, and preserved fatal diagnostic in `GraphicsSystem::OnHostGpuLossFromAnyThread` |
| 0114 | all | `PipelineCache::StorageWriteThread` (D3D12 and Vulkan) no longer waits on the request condition while a shader or pipeline flush is pending |
| 0115 | windows | D3D12 `d3d12_crash_tracking` (DRED before device creation), bounded DRED breadcrumbs and page-fault allocation logging, HRESULT checks on command allocator/list Reset, Close, and fence Signal, bounded fence waits and `UINT64_MAX` detection, safe async submission teardown on device loss, and presenter `DEVICE_HUNG`/`DRIVER_INTERNAL_ERROR` handling |
| 0116 | windows | D3D12 empty fetch backing in tiled shared memory, and 3D-as-2D scaled resolve wrappers sized to the scaled slice (the size-0 `kInvalidVertex` 4 KiB request is in 0118's shared `GatherVertexFetchRanges`) |
| 0117 | all | Vulkan optional `VK_EXT_device_fault` enablement (ABI-preserving), null-device memory fallback, bounded VRAM allocation fallback on `VK_ERROR_OUT_OF_DEVICE_MEMORY`, and bounded submission tracker fence waits |
| 0118 | all | Vulkan atomic `device_lost_`, dynamic `vkGetDeviceFaultInfoEXT` diagnostics, bounded fence waits, submission blocking and safe teardown on device loss, size-0 `kInvalidVertex` backing for both backends in `draw_range_gather.h`, and scaled 3D-as-2D wrapper dimensions (since v0.14 both translators read 0 for fetch words outside the buffer upstream, c7a1a0a and 5888ccf) |
| 0119 | all | SDL audio callback restores the queue semaphore credit when `SDL_PutAudioStreamData` fails, preventing permanent queue shrinkage |
| 0120 | all | `audio_sdl_device_sample_frames` (default 0, 0-8192, restart) configures `SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES` and logs the negotiated device period in frames |
| 0121 | all | `RaiseAudioThreadPriority` raises the audio callback worker and XMA decoder threads to time-critical priority on Windows, and `XThread::SetPriority` raises guest audio mix threads (priority 15/16) to `kHighest` |
| 0122 | all | `CallbackPacer` per-client monotonic pacing, `UnregisterClient` bounded wait for active callbacks, safe `RegisterClient`/`SubmitFrame`/`Shutdown` teardown outside locks, and `SDLAudioSystem::~SDLAudioSystem` shutdown |
| 0123 | all | XMA stream packet continuity: split-header frame counting in `GetPacketInfo`, cross-buffer interleaved packet resolution (`LocateStreamPacket`/`AdvanceStream`), carried `pending_packet_`, and waiting for unrefilled continuation buffers |
| 0124 | linux | POSIX `PosixConditionBase::WaitMultiple` event-driven wait on shared epoch and condition variable (notified by `Event`, `Semaphore`, `Mutant`, `Timer`, and `Thread`), replacing 1 ms polling with a 20 ms fallback cap |
| 0125 | all | `MMIOHandler::ExceptionCallback` dispatches non-MMIO write faults to `access_violation_callback_` before `QueryProtect`, and `Memory::AccessViolationCallback` checks host page access before stale-write recovery |
| 0126 | all | `AcquireGlobalCriticalRegionPolling` polls `global_critical_region::mutex()` for up to 20 us before blocking on write-watch faults in `MMIOHandler::ExceptionCallback` |
| 0127 | all | `CommandProcessor::Shutdown` signals `guest_progress_event_` and `ExecutePacketType3_WAIT_REG_MEM` checks `worker_running_` in the short-wait (`wait < 0x100`) branch |
| 0128 | linux | `CreateFileMappingHandle` 5-argument overload unlinks the POSIX `/dev/shm` name immediately after opening in `Memory::Initialize`, preventing leaked guest-memory objects after crashes |
| 0129 | all | codegen: `vcmpbfp`/`vcmpbfp.` sets both bounds bits (`0xC0000000`) on NaN via `andnot(cmple/cmpge)` and clears `CR6.lt` (upstream `ab61f2e6`) |
| 0130 | all | codegen: `srad`/`sraw` sets `XER.ca` from the sign bit when shift count >= 64/32 shifts out every bit (upstream `02a002f8`) |
| 0131 | all | codegen: `fctid`/`fctidz` saturates to `LLONG_MAX` at `>= 0x1p63` instead of `> double(LLONG_MAX)` (upstream `c9f19382`) |
| 0132 | all | codegen (`pch_h.inja`): per-thread `thread_local` guest interrupt lock depth (`REX_CHECK_GLOBAL_LOCK` lock-free) and 20 us short-poll before blocking in `REX_ENTER_GLOBAL_LOCK`, preserving `global_critical_region::mutex()` exclusion and stock SDK ABI |
| 0133 | windows | D3D12 index buffer view memoization: aligned guest DMA index draws bind the whole shared memory buffer and use `StartIndexLocation`, skipping redundant `IASetIndexBuffer` calls within a submission |
| 0134 | windows | D3D12 per-draw vertex buffer residency: deduplicates vertex buffer requests within one draw only, passing an empty in-sync bitmap to `GatherVertexFetchRanges`, so in-place CPU vertex rewrites always re-validate |
| 0135 | all | `gpu_stream_dynamic_pages` (default false, opt-in) and `gpu_stream_skip_unchanged` (default true): streams vertex/index pages that fault in two consecutive frames without write-protecting them, with 64-upload/frame demotion, 600-frame periodic reset and CPU-side shadow comparison |
| 0136 | windows | D3D12 half of 0135: uploads through `CopyPagesForUpload`, calls `OnGuestFrameEnd()` on swap and passes `allow_streamed = true` for vertex buffer fetches |
| 0137 | all | Vulkan half of 0134: per-draw vertex buffer residency deduplication |
| 0138 | all | Vulkan half of 0135: `CopyPagesForUpload`, `OnGuestFrameEnd()` on swap and streamed vertex buffer fetches |
| 0139 | all | Vulkan half of 0099: `gpu_skip_unchanged_constant_writes` (default true) with branchless `StoreSwappedRegisters` |
| 0140 | all | Vulkan half of 0101: `CopyUsedFloatConstants` copies contiguous runs of used float constants per `memcpy` |
| 0141 | all | Vulkan half of 0133: index buffer binding memoization with whole-buffer binding and `firstIndex` |
| 0142 | linux | Linux half of 0098: builds `rexgpu-xenos` with ThinLTO (`-flto=thin`) in Release on Clang |
| 0143 | all | guest texture mip layout fixes from Xenia Canary (packed level 0 tail at `base_address`, separate base page with `mip_base_map`, 2x1 horizontal packing, 4-slice 2D array mip alignment, volume per-level depth, real-level 1x1 Z packing) |
| 0144 | windows | D3D12 scaled texture load and resolve destination guards for the 2 GB scratch buffer limit and `2^27` typed UAV/SRV element limit |
| 0145 | windows | D3D12 resolution-scaled texture load footprints cover both mip-first and scale-first extents, and non-packed `CopyTextureRegion` clamps the source box to destination mip dimensions |
| 0146 | windows | D3D12 `SetupContext` checks `fxaa_extreme_pipeline_` instead of `fxaa_pipeline_` after creating the extreme FXAA compute pipeline |
| 0147 | all | `SDLInputDriver`: ignore duplicate `SDL_EVENT_GAMEPAD_ADDED` events, log and return instead of asserting on failed `SDL_OpenGamepad`, gate and deduplicate `SetDeviceVibration`, and stop active rumble on focus loss, device removal and shutdown |
| 0148 | all | `XamUserWriteProfileSettings` guards zero-size BINARY/CONTENT `memcpy`, `XamUserReadProfileSettingsEx` validates `setting_ids` and always reports required buffer size on `X_ERROR_INSUFFICIENT_BUFFER`, and `UserProfile::Setting` has a virtual destructor |
| 0149 | all | atomic write-flush-replace for `UserProfile::SaveSetting`, `ContentManager::WriteContentHeaderFile`, and `AchievementManager::SaveUnlockState`; safe `ftell`/short-read checks; path-traversal rejection in `ContentManager`; resilient per-entry TOML parsing in `AchievementManager::LoadUnlockState` |
| 0150 | all | `XdbfWrapper` overflow-safe bounds validation on headers, entry/free tables, blocks, string tables, achievement tables, and `XSTC` default language |
| 0151 | all | configurable local user display names (`local_player_1_name`..`4`) via `UserProfile::display_name`, keeping `UserProfile::profile_id` (`User`) unchanged for persistent save/profile paths |
| 0152 | all | offline Xbox Live services: `XamUserCreateStatsEnumerator` initializes outputs and returns `X_ERROR_NOT_LOGGED_ON`; `XamShowMarketplaceUI` logs once, broadcasts `XN_SYS_UI(0)` and returns `X_ERROR_FUNCTION_FAILED`; `XamShowFriendsUI`, `XamShowGamerCardUIForXUID`, `XamUserGetMembershipTierFromXUID` and `XamUserGetOnlineCountryFromXUID` return clean offline results |
| 0153 | linux | Linux counterpart of 0097: defines `rex::bit_scan_forward` inline in `include/rex/math.h` and removes the out-of-line definition in `src/core/math_gcc.cpp` |
| 0154 | linux | Linux counterpart of 0100: indexes textures by base page (`textures_by_base_page_`) so `FindResolveCopyTargets` scans only textures on the resolve's page |
| 0155 | all | Vulkan counterpart of 0082 and 0101: skips `VulkanRenderTargetCache::PerformTransfersAndResolveClears` when `IsDrawStateMemoEnabled()` and there are no transfers or resolve clears, and reads/updates stencil tile bits in up to two contiguous runs |
| 0181 | all | in-game ImGui loads a system vector font (Segoe UI or Arial; Noto Sans, DejaVu Sans or Liberation Sans on Linux; the bundled `fonts/LiberationSans-Regular.ttf` last), merges the bundled Noto Sans CJK subset for Japanese, Korean and Chinese on both platforms, and sets `io.DisplayFramebufferScale` to the content scale so glyphs bake at the framebuffer density; the logical size is 14 px (it was 12); the bitmap font stays as the fallback |
| 0182 | all | `NATIVE_UI_HD` session log lines from shared GPU code: each distinct resolve (guest region, surface pitch, samples, draw resolution scale, host copy size, destination) up to 48, and each distinct 2D texture the draws bind (size, format, filters, tiling) up to 96 |
| 0183 | all | `WSAWaitForMultipleEvents` waits for any event when the guest does not ask for all of them (the flag was passed as the kernel wait type, which inverts it); the native co-op connection thread waits on the stream and VDP events this way |
| 0184 | all | `StfsCreateDevice` uses the host folder Crackdown mounts at `\Device\cache0` as the title's cache device and keeps its files when the title formats it; upstream (dd8edce) refused the call because the name was already mounted |
| 0172 | all | content, device and file request diagnostics: `XamContentCreate`, `XamContentClose`, `XamContentDelete` and `XamShowDeviceSelectorUI` log their outcome; `NtReadFile`, `NtReadFileScatter` and `NtWriteFile` log a request that fails (not a success, a pending request or the end of the file), once per request, status and path through the same `RepeatedFailureFilter`, so a repeating failure cannot hide a different one |
| 0185 | all | `FileSystem::OpenFrom` checks that a file is still on disk against the parent that holds its node, not the folder of the requested path; a link to a file of another mount no longer loses the target's backings and opens like it stats |
| 0186 | all | a command processor stopped by `Shutdown` is not an error: a `WAIT_REG_MEM` the shutdown abandons logs once what it polled, marks the packet cancelled (`packet_cancelled_`), the primary ring, indirect buffer and single packet loops classify the outcome with `ClassifyPacketOutcome` and log a cancellation as information without the assert, and no further packet runs after it; a failure without a cancelled wait keeps the error and the assert |
| 0187 | all | `gpu.xenos.async_shader_wait_ms` (default 0; Crackdown sets 4-16 ms from the frame rate): a frame waits up to that total for pipelines still being created before it skips their draws, on a condition variable the Vulkan creation threads signal; `gpu.xenos.performance_summary` (default off) logs every 10 seconds frame times (average, p99, longest), draws, resolves and submissions per frame, the command processor's blocked time on the GPU, the submission thread, guest register waits and idle, pipeline waits (drawn, timed out, skipped without budget, failed), device local memory and budget, the limiting side (a frame time on a whole number of vertical blanks with the guest holding the command processor is `FRAME LIMIT`), and the most used render targets and resolves with the first draw as a share of each frame's own draws; p99 never exceeds the longest frame |
| 0188 | windows | D3D12 side of 0187 (wait budget in `IssueDraw`, `creation_done` signal, fence/submission waits, `QueryVideoMemoryInfo`); the stored pipeline loader's creation and translation threads follow `pipeline_creation_threads` instead of one per logical processor less one |
| 0189 | all | a resolve or memory export readback buffer evicted over the 256 entry cap could still have its copy pending; eviction moves to `readback_eviction.h` and Vulkan releases the buffers behind the submission fence |
| 0190 | windows | D3D12 side of 0189: evicted readback buffers go to `resources_for_deletion_` |
| 0191 | all | the v0.15 section digest check at title load reads the title update named by `xex_patch`, which the loader applies, instead of only an update beside the executable; Title Update 6 sets `xex_patch` to `update:\Default.xexp` |
| 0192 | all | the LOD bias of the four surface layers (fetch constants 1, 4, 6, 7) in Crackdown's two terrain blend pixel shaders (`DECE9F41F6DC20A1`, `7E3433904A3C2D16`) is limited to -0.5 while they are translated; the authored -2 and -1.125 made distant and inclined ground shimmer (issue #41). Every other shader and fetch keeps its bias, and no store version changes because translations are not persisted |
| 0193 | all | SPIR-V: the filter between the layers of a stacked texture is the minification one above one layer per pixel, as in the DXBC translator; the comparison was reversed |
| 0194 | all | Vulkan side of 0143: the base map filter samples the base level when the fetch constant starts its mip range above it; both backends use `SamplerMinLevel` |

Patches 0054 to 0058, 0078 to 0083, 0095, 0096 and 0103 and the hooks in `src/audio_guest_sync.cpp` and
`src/vehicle_action_step.cpp` are adapted from Unowa001/crackdown-recomp (BSD 3-Clause, notice in
[THIRD-PARTY-LICENSES.txt](../packaging/licenses/THIRD-PARTY-LICENSES.txt)).

The AppImage runtime has its own pin and patch in `patches/appimage-runtime` (see [linux.md](linux.md)).

ThinLTO (`CMakeLists.txt`) covers Release and RelWithDebInfo; the LTO cache is `<build dir>/lto-cache`.

## Hooks in `config/overrides.toml`

The XAudio worker rendezvous in `sub_82A50000` has no kernel wait; on title termination a codegen `[[midasm_hook]]` lets it
return (`crackdown_audio_barrier_escape`). The `crackdown_variable_step_frame_ms` hooks give the title's inline 16 ms
frame-time sites the host-paced frame time above 60 FPS. `crackdown_audio_wave_timeout_tick` at `0x8225B254` advances a
wave's safety timeout at 30 Hz at any frame rate, so speech is not stopped early above 30 FPS.
`crackdown_audio_pcm_firewall` sanitizes the mixed audio frame before it is submitted.

The Havok vehicle action (`sub_824A1708`, hooked in `src/vehicle_action_step.cpp`) loses speed per physics step, so above
30 FPS cars pulled away 7-12% slower. Each car's action runs once per 1/30 s of physics time with the time accumulated
since its last run; steps of 25 ms or more, so every step at 30 FPS, run unchanged. Co-op at 60 FPS runs it on every second
shared frame number instead, so both PCs run it on the same ticks; co-op at 30 FPS runs the title's own step.

The character hooks in `src/character_step_fixes.cpp` turn per-step terms the title tuned for 1/30 s into per-second ones
above 30 FPS, and change nothing at 30: the ledge and slope snap-down pull (`0x822B5634`, shorter steps only), the
speed a slope adds to a character following it (`0x822AA924`, `0x822ABEA8`, shorter steps only), the
vertical visual smoothing (`0x822A2DB8`, `0x822A2E28`), the first gravity increment after a grounded step (`0x822AA8F4`),
the hit-reaction and ragdoll tick windows (`0x822E191C`, `0x822BA48C`), the pose step of a restarted ragdoll
(`0x822BA2E8`) and the projectile impact ray (`0x823672B0`). `crackdown_crowd_anim_step` (`0x823308DC`) and
`crackdown_cosmetic_timer_step` (`0x823FF534`) scale two per-update constants, the crowd animation clock's 1/30 and a
0.033 s timer, to the update's length. Title Update 6 adds two routines with no base counterpart:
`crackdown_tu6_update_step` (`0x8254F810`) scales the 1/30 an update counts a timer down with and passes on as its dt,
and `crackdown_tu6_tick_fade` (`0x825676E8`) runs a 30-tick height fade in original steps so it lasts one second at any
rate. The third Title Update 6 use of 1/30 (`0x8221E8B0`) is a look-ahead recomputed every update from the current
speeds, so it is the same decision at any rate and stays as the title has it. `crackdown_crowd_move_step` (`0x8233871C`, Title Update 6 `0x8236D92C`) scales
the ambient crowd's per-update displacement, so walking, running and panicked pedestrians do not gain world speed from
the frame rate. `crackdown_crowd_smoothing_step` (`0x82338850`) and `crackdown_crowd_integrate_step` (`0x823311C0`) keep
a velocity ratio and an arrival-count remainder per pedestrian; `crackdown_crowd_ped_spawn` (`0x82331650`, Title Update 6
`0x82366814`) drops that state where the crowd pool hands a slot to a new pedestrian, and lockstep drops it on entering,
on leaving and when the shared rate is agreed. At co-op's 30 FPS the three hooks stand aside.

The title's frame timer (`sub_823263D8`, hooked in `src/frame_pacing.cpp`) keeps the fixed step's minimum frame, so with
the fixed step off it published 0 ms at `0x82D99128` on almost every other 60 FPS frame; a camera mode change on such a
frame divided by it, and the camera, the player and the audio listener went NaN. With the fixed step off the hook
publishes the port's own frame time instead, never 0.

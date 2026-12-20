# ReXGlue SDK v0.14.0 -> v0.15.0 Migration Ledger

- **Previous baseline**: ReXGlue `v0.14.0` (`54dc932a01b044847f022810a6abbb9d4f8ca4d4`), stack `patches/rexglue-sdk-v0.14`
- **Target baseline**: ReXGlue `v0.15.0` (`0a5135fadf3befbf7782a7417cef68c730c5b443`, 72 upstream commits), stack
  `patches/rexglue-sdk-v0.15`, now `patches/rexglue-sdk` (see Consolidation to one SDK)
- **Release downloads**: `rexglue-sdk-0.15.0-win-amd64.zip` SHA-256
  `4E0677A3057A93F0F83DFD71CA0A084DAA671329BEF5B97E3E9D013215D277C0`, `rexglue-sdk-0.15.0-linux-amd64.zip` SHA-256
  `D017BC343F212B590623A155C4ACEEC1E26A05D34E4F8667AE23F47C40425FC9`; both match the digests GitHub publishes for the
  release. Every runtime file hash in `baseline.env` comes from these two archives.
- **Original inventory**: `151` patches (`145` Windows, `115` Linux)
- **Final inventory**: `153` patches (`147` Windows, `117` Linux): 0191 (see Patches added during the migration) and
  0192-0194 (see Patches added after the migration)
- **Layout**: during the migration `patches/rexglue-sdk-stack.env` selected `rexglue-sdk-v0.15` and the earlier stacks
  stayed in the tree. The consolidation below removed the selector and the earlier stacks; the stack names in this ledger
  are historical.

## Classification summary

| Classification | Count |
| :--- | ---: |
| Fully absorbed | 2 |
| Partially absorbed | 7 |
| Still required without changes | 121 |
| Still required with adaptation | 21 |
| Obsolete with evidence | 0 |
| **Total** | **151** |

"Without changes" means the added and removed lines of the patch are identical to the v0.14 patch: only the hunk positions,
the surrounding context or the file a hunk lives in moved. Each series was rebuilt commit by commit on the pinned tag, the
Windows series first, the Linux series from the same resolved commits plus the Linux-only patches. Both exported series
apply with `git apply --check --whitespace=error` to a pristine `v0.15.0` checkout (Windows 142 and the two submodule
patches, Linux 114), and the trees they give are identical to the resolved branches. 0164 and 0165 patch submodules whose
pins did not change, and are copied unchanged.

## Method

1. The v0.14 series was replayed on `v0.15.0` one patch per commit. A conflict was resolved against the upstream commit that
   caused it, read in full. A similar upstream commit was taken as equivalent only after its behavior was compared.
2. The overlaps named for review were compared hunk by hunk with the upstream commits: 0078 with 695e887 and 0cb389b; 0024
   and 0079 with d3c0c71; 0080, 0082 and 0155 with e7f7b1d; 0030, 0035 and 0039 with e7f7b1d and 71a2d5c; 0003 with
   0cb389b; 0007, 0050, 0096 and 0123 with 7e3ecfa and 7098dd8; 0107 with the module unload path; 0187 and 0188 with 71a2d5c
   and a76ac54.
3. Interface versions were checked across the series (`REX_DECLARE_INTERFACE`): a patched interface differs from stock
   v0.15.0 and from the patched v0.14 install.
4. Every Crackdown translation unit was checked with `clang -fsyntax-only` and the production flags against the patched
   v0.15 headers.
5. Codegen was not rerun: its command is in Codegen and generated code.

## Per-patch decisions

| v0.14 patch | Platform | Classification | v0.15 replacement | Upstream evidence and notes |
| :--- | :--- | :--- | :--- | :--- |
| `0001-xam-tile-to-texture.patch` | shared | Still required without changes | `0001-xam-tile-to-texture.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0003-physical-release-order.patch` | shared | Still required without changes | `0003-physical-release-order.patch` | 0cb389b adds `unprotect` and `invalidate_unwatched` to `TriggerCallbacksLocked`; upstream `Release` still frees the parent pages before the view, so 0003's order (callbacks, view, `ObservePhysicalHeap`, parent) is still needed |
| `0004-excluded-audio-channels.patch` | shared | Still required without changes | `0004-excluded-audio-channels.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0005-vpkd3d128-in-place-source.patch` | shared | Still required without changes | `0005-vpkd3d128-in-place-source.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0006-d3d12-occlusion-query-results.windows.patch` | windows | Still required without changes | `0006-d3d12-occlusion-query-results.windows.patch` | The D3D12 declarations follow 71a2d5c's GPU timing declarations; patch lines unchanged |
| `0007-xma-context-sync-fixes.patch` | shared | Partially absorbed | `0007-xma-context-sync-fixes.patch` | 7e3ecfa drops `output_buffer_read_offset` from the context merge, which 0007 already left out, and fixes the drain; the word-masked merge and the allocated-and-enabled check under the lock stay |
| `0010-d3d12-adapter-preference.windows.patch` | windows | Still required with adaptation | `0010-d3d12-adapter-preference.windows.patch` | Only position: the adapter helper follows 71a2d5c's `PublishAdapterRunInfo`, and one blank line is gone |
| `0011-vulkan-device-preference.patch` | shared | Still required without changes | `0011-vulkan-device-preference.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0012-msaa-2x-host-log.patch` | shared | Still required without changes | `0012-msaa-2x-host-log.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0016-perf-counter-batching.patch` | shared | Still required without changes | `0016-perf-counter-batching.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0017-vblank-thread-sleep-until-due.patch` | shared | Still required without changes | `0017-vblank-thread-sleep-until-due.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0018-vblank-thread-priority.windows.patch` | windows | Still required without changes | `0018-vblank-thread-priority.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0019-command-processor-waits.patch` | shared | Still required without changes | `0019-command-processor-waits.patch` | The idle yield sits next to 71a2d5c's idle timer; `PollBackgroundWork` follows d3c0c71's read pointer publish in `WAIT_REG_MEM` |
| `0020-wait-reg-mem-vblank-wake.patch` | shared | Still required without changes | `0020-wait-reg-mem-vblank-wake.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0023-ui-repaint-with-guest-frames.patch` | shared | Still required without changes | `0023-ui-repaint-with-guest-frames.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0024-gpu-register-write-bulk-path.patch` | shared | Fully absorbed | none | d3c0c71 (`WriteRegistersFromMem`, per-register masks) copies each run of registers between the ones that need a handler with `copy_and_swap`; the per-register set is the scratch registers, `COHER_STATUS_HOST`, `DC_LUT` and the float, fetch, bool and loop constants. The context range 0x2000-0x3FFF holds none of them, so 0024's whole-run copy is a subset of the upstream path. Difference: upstream logs an unknown register once. Proven by the strict replay without 0024 and the final-tree check that the D3D12 and Vulkan register overrides still see every constant write; Windows and Linux alike |
| `0025-gpu-draw-path.patch` | shared | Partially absorbed | `0025-gpu-draw-path.patch` | 695e887's `merged_ranges_` is 0025's member range buffer, so that part is gone; the `primitive_processor_cache_min_indices` (4096) and `clear_memory_page_state` (false) defaults stay |
| `0026-critical-section-idle-spin.patch` | shared | Still required without changes | `0026-critical-section-idle-spin.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0027-linux-command-thread-wait.linux.patch` | linux | Still required without changes | `0027-linux-command-thread-wait.linux.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0030-render-target-transfer-performance.patch` | shared | Still required without changes | `0030-render-target-transfer-performance.patch` | `GetDrawOverwrittenRenderTargets` is a pure helper; e7f7b1d's reuse does not touch it |
| `0031-render-target-stencil-regions.patch` | shared | Still required without changes | `0031-render-target-stencil-regions.patch` | e7f7b1d gave `last_update_used_render_targets_` an initializer; the tile arrays follow it |
| `0032-edram-dump-dirty-tiles.patch` | shared | Still required with adaptation | `0032-edram-dump-dirty-tiles.patch` | Only position: `edram_dirty_tiles_` follows e7f7b1d's `ForEachEDRAMOwner`, and one blank line is gone |
| `0033-guest-fence-wake.patch` | shared | Still required without changes | `0033-guest-fence-wake.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0034-d3d12-submissions.windows.patch` | windows | Still required without changes | `0034-d3d12-submissions.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0035-d3d12-render-target-transfers.windows.patch` | windows | Still required without changes | `0035-d3d12-render-target-transfers.windows.patch` | The transfer signature keeps the upstream profile scope line |
| `0036-d3d12-stencil-regions.windows.patch` | windows | Still required with adaptation | `0036-d3d12-stencil-regions.windows.patch` | e7f7b1d reuses an idle render target under a new key (another EDRAM base). The per-tile stencil bit map is cleared in `RenderTargetReused` (D3D12 clears the reused target to 0 there), with `<cstring>` |
| `0037-d3d12-edram-dump-dirty-tiles.windows.patch` | windows | Still required without changes | `0037-d3d12-edram-dump-dirty-tiles.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0038-vulkan-submissions-and-occlusion.patch` | shared | Still required without changes | `0038-vulkan-submissions-and-occlusion.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0039-vulkan-render-target-transfers.patch` | shared | Still required with adaptation | `0039-vulkan-render-target-transfers.patch` | As 0036 on Vulkan: `ResetStencilBits` fills the map with ones in `RenderTargetReused` (contents undefined, as the constructor assumes); the transfer signature keeps the upstream profile scope |
| `0040-vulkan-edram-dump-dirty-tiles.patch` | shared | Still required without changes | `0040-vulkan-edram-dump-dirty-tiles.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0041-resolve-copy-into-textures.patch` | shared | Still required with adaptation | `0041-resolve-copy-into-textures.patch` | 510311a rechecks only outdated in-sync bindings instead of resetting all of them. `textures_updated` and `old_host_swizzles` live in the new loop with the swizzle fixup after the commits, and `EndResolveCopyIntoTexture` clears the in-sync bit of bindings on a texture whose red/blue state changes (the copy leaves the texture valid, so the new recheck would keep the old swizzle). A reload of the base level that clears the swap goes through the same `SetTextureRedBlueSwapped`, so a second binding of the texture does not keep the swapped swizzle |
| `0042-d3d12-resolve-copy-into-textures.windows.patch` | windows | Still required without changes | `0042-d3d12-resolve-copy-into-textures.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0043-vulkan-resolve-copy-into-textures.patch` | shared | Still required without changes | `0043-vulkan-resolve-copy-into-textures.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0044-resolve-deferred-writeback.patch` | shared | Still required without changes | `0044-resolve-deferred-writeback.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0045-d3d12-resolve-deferred-writeback.windows.patch` | windows | Still required without changes | `0045-d3d12-resolve-deferred-writeback.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0046-vulkan-resolve-deferred-writeback.patch` | shared | Still required with adaptation | `0046-vulkan-resolve-deferred-writeback.patch` | b20cd66 binds the texture cache's whole shared memory descriptor set as the unscaled resolve destination; 0046 moved the dispatch into `DispatchResolveCopy`, so the same change is made there. The deferred flush passes no shared memory only when scaled, where upstream also allocates a transient set |
| `0047-internal-render-scale.patch` | shared | Still required with adaptation | `0047-internal-render-scale.patch` | 7d94ffa moved the viewport math into `ComputeHostViewport` and added `HostViewportCache` keyed by the integer scale. The quarter-scale math lives in `ComputeHostViewport`, `GetHostViewport` passes the scale times four, and `HostViewportCache::GetAtHostScale` keys by quarters with a `kHostScaleQuarters` flag so the two key spaces never match |
| `0048-d3d12-internal-render-scale.windows.patch` | windows | Still required with adaptation | `0048-d3d12-internal-render-scale.windows.patch` | `IssueDraw` uses `host_viewport_cache_.GetAtHostScale` with the host scale quarters (7d94ffa replaced the local cache key, which had no scale). 84f1c44's dynamic depth bias scales the slope by the host scale quarters times 0.25, as the baked `SlopeScaledDepthBias` does, so dynamic and baked pipelines give the same bias at fractional scales |
| `0049-vulkan-internal-render-scale.patch` | shared | Still required with adaptation | `0049-vulkan-internal-render-scale.patch` | `IssueDraw` uses `GetAtHostScale`; a76ac54 translates Vulkan shaders on several threads that each call `CreateShaderTranslator`, so `SetHostScaleQuarters` moved into `CreateShaderTranslator` (v0.14 set it on the one shared translator) |
| `0050-xma-context-loop-layout-acquire-loads.patch` | shared | Still required without changes | `0050-xma-context-loop-layout-acquire-loads.patch` | 7e3ecfa and 7098dd8 change neither the loop layout loads nor their acquire order |
| `0051-audio-callback-pacing.patch` | shared | Still required without changes | `0051-audio-callback-pacing.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0052-vrsqrtefp-bit-exact-estimate.patch` | shared | Still required without changes | `0052-vrsqrtefp-bit-exact-estimate.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0053-vulkan-occlusion-query-results.patch` | shared | Still required without changes | `0053-vulkan-occlusion-query-results.patch` | The declaration follows 71a2d5c's GPU timing declarations |
| `0054-input-mnk-keystrokes-from-keybinds.patch` | shared | Still required without changes | `0054-input-mnk-keystrokes-from-keybinds.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0055-input-mnk-mouse-look-speed.patch` | shared | Still required without changes | `0055-input-mnk-mouse-look-speed.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0056-readback-resolve-max-bytes.patch` | shared | Still required without changes | `0056-readback-resolve-max-bytes.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0057-d3d12-readback-resolve-max-bytes.windows.patch` | windows | Still required without changes | `0057-d3d12-readback-resolve-max-bytes.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0058-vulkan-readback-resolve-max-bytes.patch` | shared | Still required without changes | `0058-vulkan-readback-resolve-max-bytes.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0059-save-recovery-lazy-zero-page.patch` | shared | Still required without changes | `0059-save-recovery-lazy-zero-page.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0062-resolve-sample-select-log-once.patch` | shared | Still required without changes | `0062-resolve-sample-select-log-once.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0063-guest-fault-region-diagnostic.patch` | shared | Still required without changes | `0063-guest-fault-region-diagnostic.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0065-guest-recovery-refuses-stack-faults.patch` | shared | Still required without changes | `0065-guest-recovery-refuses-stack-faults.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0066-quiet-expected-file-probe-misses.patch` | shared | Still required without changes | `0066-quiet-expected-file-probe-misses.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0067-sdl-video-failure-guidance.linux.patch` | linux | Still required without changes | `0067-sdl-video-failure-guidance.linux.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0069-command-processor-progress-wake.patch` | shared | Still required with adaptation | `0069-command-processor-progress-wake.patch` | d3c0c71 stores the read pointer through `PublishReadPointer` (after each primary buffer, every `RB_BLKSZ` dwords, before a `WAIT_REG_MEM` sleeps and with write-back); the wake moved into `PublishReadPointer` so every publish wakes a guest waiting on the word |
| `0070-vfs-host-lookup-work.patch` | shared | Still required without changes | `0070-vfs-host-lookup-work.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0073-d3d12-occlusion-query-index-reuse.windows.patch` | windows | Still required without changes | `0073-d3d12-occlusion-query-index-reuse.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0078-gpu-shared-memory-lock-free-validity.patch` | shared | Partially absorbed | `0078-gpu-shared-memory-lock-free-validity.patch` | The lock-free `RequestRange(s)` fast path is replaced by 695e887 `AreAllPagesValidUnlocked`, which also allocates sparse memory first (0078 refused unallocated ranges); a miss retakes the lock in both. `gpu_invalidation_expand_pages` (default 16) stays: 0cb389b's `exact_write_invalidation` is the one-page case and a restart-only switch, so the expansion now applies inside the upstream `!exact_write_invalidation_` branch and the stores use upstream `StoreBits`. The runner now requires `AreAllPagesValidUnlocked` for v0.15 and `AreRangesValidLockFree` before it |
| `0079-gpu-side-effect-free-register-ranges.patch` | shared | Fully absorbed | none | d3c0c71: the 0079 exclusion set (constants `000_X` to `LOOP_31`, scratch, `COHER_STATUS_HOST`, `DC_LUT`) is the upstream per-register set, and upstream also splits mixed runs. The backend `WriteRegister` overrides of 0082, 0099, 0134, 0137 and 0139 hook only float, bool, loop and fetch constants, all per-register upstream, and their `WriteRegistersFromMem` overrides take the constant ranges before the base bulk path. Proven as 0024; Windows and Linux alike |
| `0080-gpu-draw-state-memo.patch` | shared | Still required without changes | `0080-gpu-draw-state-memo.patch` | No upstream memo of the transfer pass. e7f7b1d re-keys only render targets that are neither bound nor EDRAM owners, and the memo compares owner keys and `ownership_generation_`, so a reused target cannot hit a stale entry |
| `0081-d3d12-async-submission.windows.patch` | windows | Still required with adaptation | `0081-d3d12-async-submission.windows.patch` | 71a2d5c wraps the direct `Execute` in timestamp queries; the synchronous branch keeps them, asynchronous submissions are untimed (`GPUTimestampRing` ignores a submission without a slot) and `gpu_submissions` counts both |
| `0082-d3d12-draw-state-memo.windows.patch` | windows | Still required without changes | `0082-d3d12-draw-state-memo.windows.patch` | As 0080 on D3D12 |
| `0083-d3d12-host-threads-avoid-cpu0.windows.patch` | windows | Still required without changes | `0083-d3d12-host-threads-avoid-cpu0.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0084-imgui-mouse-cursors.patch` | shared | Still required without changes | `0084-imgui-mouse-cursors.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0085-logging-detach-file-sink.patch` | shared | Still required without changes | `0085-logging-detach-file-sink.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0087-rtl-compare-string-n-lengths.patch` | shared | Still required without changes | `0087-rtl-compare-string-n-lengths.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0090-d3d12-render-target-cache-unused-counters.windows.patch` | windows | Still required without changes | `0090-d3d12-render-target-cache-unused-counters.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0094-input-activity-callback.patch` | shared | Still required without changes | `0094-input-activity-callback.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0095-fused-vector-multiply-add.patch` | shared | Still required without changes | `0095-fused-vector-multiply-add.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0096-xma-context-stall-guards.patch` | shared | Partially absorbed | `0096-xma-context-stall-guards.patch` | 7e3ecfa drains a partly delivered frame after the input runs out and clears `output_buffer_valid` only when the work wrote and the ring is full, which covers 0096's rule and the negative-remaining case; the upstream rule is taken. Draining on error 4 while subframes remain, the no-progress stall guard and the input-starved write offset reset stay |
| `0097-inline-bit-scan-forward.windows.patch` | windows | Still required without changes | `0097-inline-bit-scan-forward.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0098-gpu-plugin-thinlto.windows.patch` | windows | Still required without changes | `0098-gpu-plugin-thinlto.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0099-d3d12-unchanged-constant-writes.windows.patch` | windows | Still required without changes | `0099-d3d12-unchanged-constant-writes.windows.patch` | d3c0c71: the backend `WriteRegistersFromMem` override takes the constant ranges before the base bulk path, and single constant writes still reach `WriteRegister` through the per-register mask |
| `0100-texture-cache-resolve-target-index.windows.patch` | windows | Still required without changes | `0100-texture-cache-resolve-target-index.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0101-d3d12-per-draw-loops.windows.patch` | windows | Still required without changes | `0101-d3d12-per-draw-loops.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0102-gpu-plugin-pgo.windows.patch` | windows | Still required without changes | `0102-gpu-plugin-pgo.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0103-d3d12-present-latency-wait.windows.patch` | windows | Still required without changes | `0103-d3d12-present-latency-wait.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0104-xex-patch-path.patch` | shared | Still required without changes | `0104-xex-patch-path.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0107-recompiled-module-unload-key.patch` | shared | Still required without changes | `0107-recompiled-module-unload-key.patch` | Upstream `UnloadUserModule` still reads `recompiled_key` without `recompiled_mutex_` |
| `0108-heap-release-failure-address.patch` | shared | Still required without changes | `0108-heap-release-failure-address.patch` | `BaseHeap::ReleaseLocked` still lacks the bounds check |
| `0110-host-fp-exception-mask.patch` | shared | Still required without changes | `0110-host-fp-exception-mask.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0113-gpu-device-loss-monitor.patch` | shared | Still required without changes | `0113-gpu-device-loss-monitor.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0115-d3d12-device-lost-and-dred.windows.patch` | windows | Still required with adaptation | `0115-d3d12-device-lost-and-dred.windows.patch` | 71a2d5c times the fence waits (`gpu_wait_us`) and the direct `Execute`; the device-loss polling wait is a timed `wait_for_fence_event` lambda and the checked `Reset`/`Close` keep the timestamp queries |
| `0116-d3d12-vertex-fetch-and-3d-wrapper-safety.windows.patch` | windows | Partially absorbed | `0116-d3d12-vertex-fetch-and-3d-wrapper-safety.windows.patch` | 695e887 moved both backends' vertex fetch loops into `draw_range_gather.h` (`GatherVertexFetchRanges`); the 4096-byte request for a zero-size invalid fetch constant moved there with 0118, so 0116 keeps the empty fetch backing and the scaled 3D-as-2D wrapper in `texture_cache.cpp` |
| `0117-vulkan-vram-fallback-and-device-fault.patch` | shared | Still required without changes | `0117-vulkan-vram-fallback-and-device-fault.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0118-vulkan-device-lost-and-crash-guards.patch` | shared | Partially absorbed | `0118-vulkan-device-lost-and-crash-guards.patch` | Same split as 0116: the 4096-byte guard now sits in `GatherVertexFetchRanges` and serves both backends. The sliced device-loss fence wait sits inside 71a2d5c's timing block, and `EndSubmission` keeps the timestamp writes around the checked `vkEndCommandBuffer` |
| `0119-sdl-audio-return-credit-on-failed-write.patch` | shared | Still required without changes | `0119-sdl-audio-return-credit-on-failed-write.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0120-audio-sdl-device-sample-frames.patch` | shared | Still required without changes | `0120-audio-sdl-device-sample-frames.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0121-audio-thread-priority.patch` | shared | Still required without changes | `0121-audio-thread-priority.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0122-audio-unregister-and-shutdown-hardening.patch` | shared | Still required without changes | `0122-audio-unregister-and-shutdown-hardening.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0123-xma-stream-packet-continuity.patch` | shared | Partially absorbed | `0123-xma-stream-packet-continuity.patch` | 7098dd8 counts an XMA1 frame whose 15-bit header spans into the next packet, the same `current_frame` and `frame_count` as 0123's loop change (for XMA2 the header count already includes it); the upstream form is taken. Cross-buffer packet location, the carried pending packet and the wait for unrefilled continuation buffers stay |
| `0125-mmio-write-fault-callback-first.patch` | shared | Still required without changes | `0125-mmio-write-fault-callback-first.patch` | 0cb389b's new `TriggerCallbacksLocked` parameters default to the old meaning, so the `(addr, 1, true, false)` call is unchanged |
| `0126-write-watch-fault-poll-for-global-lock.patch` | shared | Still required without changes | `0126-write-watch-fault-poll-for-global-lock.patch` | The spin try-lock is untouched upstream |
| `0127-command-processor-wait-reg-mem-shutdown.patch` | shared | Still required without changes | `0127-command-processor-wait-reg-mem-shutdown.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0128-posix-private-guest-memory-unlink.linux.patch` | linux | Still required without changes | `0128-posix-private-guest-memory-unlink.linux.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0132-guest-interrupt-lock-thread-state.patch` | shared | Still required without changes | `0132-guest-interrupt-lock-thread-state.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0133-d3d12-index-buffer-view-memo.windows.patch` | windows | Still required without changes | `0133-d3d12-index-buffer-view-memo.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0134-d3d12-per-draw-vertex-buffer-residency.windows.patch` | windows | Still required with adaptation | `0134-d3d12-per-draw-vertex-buffer-residency.windows.patch` | 695e887 kept the cross-draw `vertex_buffers_in_sync_` bitmap (cleared only by fetch constant writes and swaps), so in-place CPU rewrites still need this patch: `IssueDraw` passes an empty bitmap to `GatherVertexFetchRanges` and never adds to the member; the batched `RequestRanges` call and the removed invalidations stay |
| `0135-gpu-streamed-dynamic-pages.patch` | shared | Still required with adaptation | `0135-gpu-streamed-dynamic-pages.patch` | `allow_streamed` runs through upstream `RequestRanges` (`merged_ranges_`; the `AreAllPagesValidUnlocked` early return is safe because a streamed page never becomes valid) and `RequestRange`. The unchanged-page drop runs before the upload counters, and `MarkPageFaulted` stays ahead of the expansion block, which also checks `exact_write_invalidation_` |
| `0136-d3d12-streamed-dynamic-pages.windows.patch` | windows | Still required with adaptation | `0136-d3d12-streamed-dynamic-pages.windows.patch` | Vertex fetch ranges go through `RequestRanges(..., true)` and memexport ranges through a second call without streaming (upstream batches them together); an empty memexport tail returns at once |
| `0137-vulkan-per-draw-vertex-buffer-residency.patch` | shared | Still required with adaptation | `0137-vulkan-per-draw-vertex-buffer-residency.patch` | As 0134 on Vulkan |
| `0138-vulkan-streamed-dynamic-pages.patch` | shared | Still required with adaptation | `0138-vulkan-streamed-dynamic-pages.patch` | As 0136 on Vulkan |
| `0139-vulkan-unchanged-constant-writes.patch` | shared | Still required without changes | `0139-vulkan-unchanged-constant-writes.patch` | As 0099 on Vulkan |
| `0140-vulkan-float-constant-runs.patch` | shared | Still required without changes | `0140-vulkan-float-constant-runs.patch` | The run copy stays inside b20cd66's `set_constant_buffer` descriptor reuse |
| `0141-vulkan-index-buffer-binding-memo.patch` | shared | Still required without changes | `0141-vulkan-index-buffer-binding-memo.patch` | The index buffer memo reset sits next to b20cd66's kept texture descriptor reset in `BeginSubmission` |
| `0142-gpu-plugin-thinlto.linux.patch` | linux | Still required without changes | `0142-gpu-plugin-thinlto.linux.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0143-texture-mip-layout.patch` | shared | Still required without changes | `0143-texture-mip-layout.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0144-d3d12-scaled-buffer-and-view-size-guards.windows.patch` | windows | Still required without changes | `0144-d3d12-scaled-buffer-and-view-size-guards.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0145-d3d12-scaled-mip-copy-extent.windows.patch` | windows | Still required without changes | `0145-d3d12-scaled-mip-copy-extent.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0147-sdl-input-hotplug-and-rumble-safety.patch` | shared | Still required without changes | `0147-sdl-input-hotplug-and-rumble-safety.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0148-xam-zero-size-profile-settings.patch` | shared | Still required without changes | `0148-xam-zero-size-profile-settings.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0149-profile-and-content-atomic-io.patch` | shared | Still required without changes | `0149-profile-and-content-atomic-io.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0150-xdbf-bounds-validation.patch` | shared | Still required without changes | `0150-xdbf-bounds-validation.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0151-local-user-display-names.patch` | shared | Still required without changes | `0151-local-user-display-names.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0152-xam-offline-live-services.patch` | shared | Still required without changes | `0152-xam-offline-live-services.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0153-inline-bit-scan-forward.linux.patch` | linux | Still required without changes | `0153-inline-bit-scan-forward.linux.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0154-texture-cache-resolve-target-index.linux.patch` | linux | Still required without changes | `0154-texture-cache-resolve-target-index.linux.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0155-vulkan-draw-state-memo.patch` | shared | Still required without changes | `0155-vulkan-draw-state-memo.patch` | As 0080 on Vulkan |
| `0156-settings-legacy-aliases.patch` | shared | Still required without changes | `0156-settings-legacy-aliases.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0157-d3d12-settings-legacy-aliases.windows.patch` | windows | Still required without changes | `0157-d3d12-settings-legacy-aliases.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0158-hid-mouse-lock-suspend.patch` | shared | Still required without changes | `0158-hid-mouse-lock-suspend.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0160-ui-export-image-decode.patch` | shared | Still required without changes | `0160-ui-export-image-decode.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0161-filesystem-open-xex-title-xdbf.patch` | shared | Still required with adaptation | `0161-filesystem-open-xex-title-xdbf.patch` | Stock v0.15 `IFileSystemFactory` is already 4 (`ReadImageDigest`, 2737103), so the patched interface with `OpenXEXTitleXDBF` is 5; include lists merged |
| `0162-ui-window-state-getters.patch` | shared | Still required without changes | `0162-ui-window-state-getters.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0163-host-provider-reserved-device-names.patch` | shared | Still required without changes | `0163-host-provider-reserved-device-names.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0164-sdl3-skip-elf-linker-options-for-msvc-targets.windows.patch` | windows | Still required without changes | `0164-sdl3-skip-elf-linker-options-for-msvc-targets.windows.patch` | Submodule patch; the `thirdparty/sdl3` pin (147a8ee) is the v0.14 one, the file is byte-identical |
| `0165-glslang-find-python3.windows.patch` | windows | Still required without changes | `0165-glslang-find-python3.windows.patch` | Submodule patch; the `thirdparty/glslang` pin (f4f1d8a) is the v0.14 one, the file is byte-identical |
| `0166-xam-content-create-opens-undeletable-content.patch` | shared | Still required without changes | `0166-xam-content-create-opens-undeletable-content.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0167-content-delete-logs-refusal-reason.patch` | shared | Still required without changes | `0167-content-delete-logs-refusal-reason.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0168-ui-serve-posts-dispatches-window-events.patch` | shared | Still required without changes | `0168-ui-serve-posts-dispatches-window-events.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0169-nt-file-io-writes-status-block-on-error.patch` | shared | Still required without changes | `0169-nt-file-io-writes-status-block-on-error.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0170-sdl3-input-pump-does-not-wait-for-ui-thread.patch` | shared | Still required without changes | `0170-sdl3-input-pump-does-not-wait-for-ui-thread.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0171-present-thread-redraws-overlays-without-title-frames.patch` | shared | Still required without changes | `0171-present-thread-redraws-overlays-without-title-frames.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0172-content-and-file-request-diagnostics.patch` | shared | Still required without changes | `0172-content-and-file-request-diagnostics.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0173-nt-file-io-reports-pending-on-async-handles.patch` | shared | Still required without changes | `0173-nt-file-io-reports-pending-on-async-handles.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0174-single-sample-surfaces.patch` | shared | Still required without changes | `0174-single-sample-surfaces.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0175-d3d12-single-sample-surfaces.windows.patch` | windows | Still required without changes | `0175-d3d12-single-sample-surfaces.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0177-vulkan-single-sample-surfaces.patch` | shared | Still required without changes | `0177-vulkan-single-sample-surfaces.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0178-ui-no-sdk-developer-overlays.patch` | shared | Still required without changes | `0178-ui-no-sdk-developer-overlays.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0179-input-mnk-wheel-pulses-and-keyboard-layer.patch` | shared | Still required without changes | `0179-input-mnk-wheel-pulses-and-keyboard-layer.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0180-ui-achievement-toast-heading.patch` | shared | Still required without changes | `0180-ui-achievement-toast-heading.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0181-ui-vector-font-and-framebuffer-scale.patch` | shared | Still required without changes | `0181-ui-vector-font-and-framebuffer-scale.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0182-native-ui-hd-telemetry.patch` | shared | Still required with adaptation | `0182-native-ui-hd-telemetry.patch` | The texture telemetry moved into 510311a's binding refresh loop, which visits the same re-evaluated bindings as before; include lists merged |
| `0183-xam-wsa-wait-all-maps-to-wait-type.patch` | shared | Still required without changes | `0183-xam-wsa-wait-all-maps-to-wait-type.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0184-stfs-create-device-keeps-project-cache-mount.patch` | shared | Still required without changes | `0184-stfs-create-device-keeps-project-cache-mount.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0185-filesystem-open-checks-the-nodes-own-parent.patch` | shared | Still required without changes | `0185-filesystem-open-checks-the-nodes-own-parent.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0186-command-processor-wait-cancellation.patch` | shared | Still required without changes | `0186-command-processor-wait-cancellation.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0187-gpu-pipeline-wait-and-performance-summary.patch` | shared | Still required with adaptation | `0187-gpu-pipeline-wait-and-performance-summary.patch` | Replayed from the v0.14 series commit. The summary's idle clock sits next to 71a2d5c's `cp_idle_us`, and `WAIT_REG_MEM` keeps the read pointer publish before the summary wait starts. Vulkan: the bounded pipeline wait sits in the v0.15 placeholder branch and the perf skip counter counts only skipped draws; the summary GPU wait wraps the sliced fence wait; only `WaitForPipeline` is added to `pipeline_cache.cpp`, since v0.15 removed `CreateQueuedPipelinesOnProcessorThread` and `ProcessDeferredPipelineDestructions` there |
| `0188-d3d12-pipeline-wait-loader-threads-and-video-memory.windows.patch` | windows | Still required with adaptation | `0188-d3d12-pipeline-wait-loader-threads-and-video-memory.windows.patch` | The summary GPU wait clock is inside 0115's `wait_for_fence_event` lambda (both blocking fence sites). `CreateQueuedPipelinesOnProcessorThread` keeps the v0.15 created-count return and sets `creation_done` on every path; GPU-thread creation keeps 71a2d5c's counter |
| `0189-gpu-readback-eviction-fence.patch` | shared | Still required without changes | `0189-gpu-readback-eviction-fence.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0190-d3d12-readback-eviction-fence.windows.patch` | windows | Still required without changes | `0190-d3d12-readback-eviction-fence.windows.patch` | No upstream change to the patched lines; rebased onto the new context |

## Patches added during the migration

| Patch | Platform | Purpose |
| :--- | :--- | :--- |
| `0191-title-digest-follows-xex-patch.patch` | shared | v0.15 (f490093, 2737103) compares the section digest of `game:\<entry>` with the digest the recompiled code was built from and refuses to load on a difference. `ReadImageDigest` applied only an update beside the executable, while the loader applies `xex_patch` in its place. Crackdown TU6 sets `xex_patch` to `update:\Default.xexp`, so the TU6 code would have been compared with the base executable's digest and refused. The mount table overload takes the update path (empty: the sibling, as before) and `TitleState::Load` passes `xex_patch`. A unit test in the SDK covers the base digest, the applied update and a missing update; `IFileSystemFactory` stays at 5 |

## Patches added after the migration

| Patch | Platform | Purpose |
| :--- | :--- | :--- |
| `0192-terrain-texture-lod-bias.patch` | shared | Limits the authored LOD bias of the surface layers in Crackdown's two terrain blend pixel shaders to -0.5 (issue #41) |
| `0193-spirv-stacked-texture-layer-filter.patch` | shared | The SPIR-V translator picks the minification filter between layers above one layer per pixel, as the DXBC one does |
| `0194-vulkan-base-map-min-mip-level.patch` | shared | The Vulkan sampler gets the base map minimum level that 0143 gave only Direct3D 12 |

## API and ABI

### Interface versions

| Interface | v0.14 patched install | v0.15.0 stock | v0.15 patched | Changed by |
| :--- | ---: | ---: | ---: | :--- |
| `IInputSystem` | 11 | 9 | 11 | upstream only adds the `REX_INPUT()` accessor; 0158 to 10; 0179 to 11 |
| `IUISystem` | 7 | 6 | 7 | upstream only adds the `REX_UI()` accessor; 0162 to 7 |
| `IFileSystemFactory` | 4 | 4 | 5 | upstream to 4 (2737103, `ReadImageDigest`); 0161 to 5; 0191 changes the mount table `ReadImageDigest` within 5 |
| `IModule` | 2 | 4 | 4 | upstream (fcc64b3, 7c22a5c); no patch changes it |
| `IRecompiledImage` | none | 2 | 2 | upstream (f490093, 576ec3d) |
| `ITitleEvents` | none | 1 | 1 | upstream (e371fe6) |

The other interfaces keep their versions. `IFileSystemFactory` 4 is a different layout in the patched v0.14 install
(`OpenXEXTitleXDBF`) and in stock v0.15 (`ReadImageDigest`); the patched v0.15 number 5 differs from both, so a module of
either kind is refused by the handshake. As before, the exact SDK version check in `cmake/rexglue_pregenerated.cmake` and
`tests/CMakeLists.txt`, the install check against `baseline.env`, the runtime stamp and the DLL comparison in `build.ps1`
keep a v0.14 binary away from a v0.15 build. No compatibility wrapper was added. No Crackdown class implements a changed
interface.

### Other v0.15 changes that reach Crackdown

| Change | Upstream | Crackdown impact |
| :--- | :--- | :--- |
| `TitleApp` is built from a `kernel::RecompiledModule&` (or the span of variants); codegen emits `GetRecompiledModule()`, a function-local static | f490093, 576ec3d | `CrackdownApp` takes the selected guest's module; `GuestImage::module` points at the guest's renamed `GetRecompiledModule`, which `cmake/crackdown_guests.cmake` adds to the per-guest macro list. Only the selected guest's module is ever constructed. `GuestImage::image` stays for the fault log |
| Section digest check at title load, `TitleRuntime::SetImageSelector` | f490093, 2737103 | `TitleApp`'s selector returns the one module; the digest check passes for the base XEX (pinned by SHA-256 in `game_files.cpp`) and, with 0191, for TU6 |
| `TitleRuntime()` with no argument, `TitleRuntime::Unload(TitleUnloadReason)`, and a `Shutdown` that stops the guest and audio threads before it clears the process runtime (v0.14 cleared it first) | f490093, 8328622 | The runtime tests build a `kernel::RecompiledModule` over their test image, declared before the runtime, and select it through `tests/title_runtime_support.h`; they unload with `kTitleExit`. `tools/dump_image/main.cpp` loads in tool mode with `TitleRuntime()`. `crackdown_guest_memory_shutdown_tests` can no longer open the null-runtime window it hooked into, so it checks the PCM firewall on every round and that nothing mixes after the teardown |
| `rex::Module`, `REX_MODULE_NAME`, `REX_SERVES`, `REX_NEEDS`, `REX_INIT_AFTER`, `REX_AFTER_MODULE` | fcc64b3, 7c22a5c | Not used: Crackdown declares no module |
| `ITitleEvents`, `OnTitleLaunch`, `OnTitleUnload`, `OnTitleStopped`, `TitleUnloadReason`, `AttachTitle`/`DetachTitle` | e371fe6, 8328622 | `CrackdownApp::OnTitleLaunch` keeps its signature. Its `OnTitleExit` stops the online network and records the exit, neither of which reads guest memory, and the base now ignores an exit that arrives while the title unloads or after it stopped |
| `OnRegisterCoreModules`, `RequestReload`, `RequestTitleRestart` | a40b628, 737aed2 | Not used. `RequestReload` keeps the process, the core modules and the settings values; Crackdown's bounded relaunch (`RelaunchSelf`, `relaunch_guard_`) starts a new process so that the guest chosen before the app is built and the settings read at start change. No equivalence has been shown, so the relaunch stays |
| Variants: one codegen per manifest variant, `rex_variants.h`, `<project>_addresses.h` from `named_addresses` | 576ec3d | Evaluated, not adopted; see Base and TU6 |
| `gpu.xenos.exact_write_invalidation` (default off) | 0cb389b | Left off. It is the one-page case of 0078's `gpu_invalidation_expand_pages`, whose default 16 stays; enabling it needs a measured A/B |
| Bulk register runs, unlocked page validity, vertex fetch gather, host viewport cache, idle render target reuse, texture binding recheck, Vulkan descriptor reuse, threaded Vulkan translation, dynamic depth bias, XMA fixes | d3c0c71, 695e887, 7d94ffa, e7f7b1d, 510311a, b20cd66, a76ac54, 84f1c44, 7e3ecfa, 7098dd8 | Taken; the patches that met them are adapted above |
| Perf counters and GPU timing (`REXGLUE_ENABLE_PERF_COUNTERS`, `GPUTimestampRing`) | 71a2d5c | Composed with 0187/0188; the counters cost nothing in a build without the option |

## Base and TU6

Crackdown keeps one executable with both guests, renamed per guest by `cmake/crackdown_guests.cmake`, and selects the guest
before the app is built (`SelectStartup`, `SelectGuest`). The official variants were evaluated and not adopted: they need
one codegen of a manifest that lists both XEX images, a new generated layout and a section-digest selection that has not
been run against Crackdown's media, saves, DLC and per-build hooks. Without that run there is no proof of parity, so the
proven layout stays. Hooks, named addresses (read only after load), guest globals, saves and DLC are unchanged, and no new
user file is required. The section digest check is new protection on top: a guest only starts on the executable it was
recompiled from.

## Settings

No setting is retired or renamed in v0.15 for Crackdown. `gpu.xenos.exact_write_invalidation` is new upstream and keeps
its default (off). The new core settings `counters_csv`, `exit_after_frames`, `exit_after_seconds` and `gpu_timing` are
off by default (empty, 0, 0.0, false) and Crackdown sets none of them.

### Shader caches and the portable layout

The cache root and the portable layout (`user_data` beside the executable) are unchanged, and no cache file is moved,
renamed or deleted by Crackdown. Upstream bumps the pipeline storage version: D3D12 from `0x20261207` to `0x20261208` (DXBC
modification), Vulkan from `0x20260228` to `0x20261208` (pipeline description). A store of another version is truncated
to a fresh header without reading any description, so stored pipelines are rebuilt once on the first v0.15 run. The
shader storage header and its record layout are unchanged, so stored shaders are kept. The `rexglue-active-candidate`
check verifies both rules in the final trees, and fails on the v0.14 trees.

## Codegen and generated code

| Stack | Codegen patches | Identity |
| :--- | :--- | :--- |
| `rexglue-sdk-v0.15` (active) | 0052, 0095, 0132 | `patched-a5381ce3cc67` |
| `rexglue-sdk-v0.14` | 0052, 0095, 0132 | `patched-6cd1a4661350` |

Codegen was not rerun. The identity changed with the pinned commit, so `generated/` is stale for the v0.15 stack and
`tools/build.ps1` and `tools/check-guest-code.sh` stop until it is regenerated with `tools\codegen.ps1` and
`tools\codegen-tu6.ps1` (both manifests now say `sdk_version = "0.15.0"`). The v0.15 codegen adds
`GetRecompiledModule`, `section_digest` in `kPPCImageConfig` and `rex_variants.h` (count 1, the non-variant hook path).
The manifest and override keys Crackdown uses are all known to the v0.15 configuration parser.

## Runtime fingerprints

| Configuration | v0.15 patched fingerprint (computed) | v0.14 patched fingerprint (computed) |
| :--- | :--- | :--- |
| Debug | `F38D458EB696` | `DE63AC1F7B80` |
| RelWithDebInfo | `03023E8AE463` | `14A5D55FB8AB` |
| Release | `4AA985C5F844` | `E3CFFEC75B62` |

These are computed from the stack, the baseline and the toolchain. No v0.15 runtime is built yet: the first
`tools\build.ps1` builds it.

## Windows and Linux

- Both series apply to a pristine `v0.15.0` checkout: Windows 142 patches and the two submodule patches, Linux 114.
- The Linux scripts read the selector and `baseline.env`; no version is hardcoded in them.
- Windows keeps Clang 22 or newer. Linux keeps `clang++-20`, Ubuntu 20.04, the glibc 2.31 floor, `-march=x86-64-v2`, the
  RPATH and the AppImage packaging.

## Vertex fetch assertions of the GPU tests

`lote2_gpu_hardening_tests` and `lote6_gpu_performance_tests` read the v0.14 text of 0116, 0118, 0134 and 0137
(`vfetch_request_size = 4096;`, `u64 vertex_buffers_resident[2] = {};`, a `RequestRange(..., vfetch_request_size, ...)` call) and
failed on six of those lines against the v0.15 stack. None of them was a lost protection: 695e887 moved the per-fetch loop into
`GatherVertexFetchRanges` (`src/gpu/xenos/draw_range_gather.h`) and the `RequestRanges` call of both backends.

| Behavior | v0.14 | v0.15 | Checked by |
| :--- | :--- | :--- | :--- |
| Size-0 `kInvalidVertex` fetch gets a 4096-byte backing at its own address | `vfetch_request_size = 4096` in each backend (0116, 0118) | `size = 4096 >> 2` in the shared gather, from 0118 | A test that compiles the real header: absent stream, offset address, sized stream, valid size-0, largest range, refusal without `allow_invalid_fetch_constants`, non-vertex type |
| Residency is per draw, never remembered between draws | Local `vertex_buffers_resident` bitmap (0134, 0137) | Empty `kNoVertexBuffersInSync` bitmap passed to the gather; the `Invalidate*` calls and the `vertex_buffers_in_sync_` updates are removed | Both patches' removed lines, and the patched D3D12 and Vulkan sources (no `vertex_buffers_in_sync_`, no `Invalidate*VertexBufferResidency`) |
| Vertex ranges may be served by streamed pages, memexport ranges may not; a refused request fails the draw | Per-fetch `RequestRange(..., allow_streamed)` | `RequestRanges(vertex, true)` then `RequestRanges(memexport)`, `REXGPU_FAIL` on refusal | The patched sources of both backends |
| Address and size validation, no shared-memory lock on the valid path | `RequestRange` checks `start > kBufferSize`; 0078's lock-free validity pass | `RequestRanges` rejects out-of-range starts and lengths, and `AreAllPagesValidUnlocked` replaces 0078's pass | Upstream (not patched) |

The assertions check the v0.15 form only. No runtime patch changed: no rebuild is needed for this fix.

## Compact test run

`tools\test.ps1` and `tools/test.sh` show one progress area and a compact report by default and keep the whole output in
`out\logs\validation\run_NNN` (see docs/build-workflow.md). The framework is ported from Dragon's Crown Pro PC
(`tools\_validation.ps1`, `tools\_validation.sh`) with the ETA and predicted finish time added. `tools/test.sh` now passes
`CRACKDOWN_SDK_SRC_DIR` from the active stack: it used to reuse the path cached by the build folder, so a folder configured
for v0.13 kept reading the v0.13 source after the upgrade and skipped every test that reads the SDK source.

## Benchmarks

The SDK's own headless benchmarks (`rextest_benchmark_all`, CPU only: no GPU, title, window or audio) run outside every
test group, in the patched SDK source workspace, with the runtime's build flags. A run never changes the installed runtime
in `tools\rexglue`.

1. `.\tools\run-sdk-benchmarks.ps1` measures the pinned v0.15.0 and validates the CSV. A workspace that is missing, not
   patched or not configured is reported BLOCKED (exit 2); `tools\build.ps1` prepares it.
2. `-Baseline <csv>` compares the new CSV with an earlier one (for example the v0.15 run before a patch);
   `-Compare a.csv,b.csv` compares two existing CSV files without running anything. A benchmark is faster or slower only
   when the confidence intervals of the two means do not overlap; runs of other machines or configurations are flagged,
   and cases that exist in one run only are listed, not compared. Schema 1 (the kept v0.14 CSV) and schema 2 are read.
3. `.\tools\test.ps1 -Benchmark [-BenchmarkBaseline <csv>]` runs the same thing; no test group runs benchmarks.

A run counts only when it wrote a new CSV that is Release, carries the pinned SDK version and commit, has positive
numbers inside their intervals and was written after the run started; an earlier CSV is never reused. The comparison report
is written beside the newer CSV as `comparison-<time>.md` and the terminal lists the biggest changes and the cases of one
run only. No microbenchmark figure is turned into a frame rate.

`unit_tests` links the object files of several modules into one program. Two things broke that link. Both `rexxam` and
`rexui` compile `stb_image`, so every `stbi_*` symbol was defined twice. The module objects are compiled for their DLLs, so
`REX_KERNEL_API` and `REX_APP_API` are `dllimport` in `rexapp`, `rexcodegen` and `rexglue`, and the same program defines
them: 43 LNK4217 warnings in the v0.15 link (`rexapp` 10 and `rexglue` 4 from kernel, `rexcodegen` 21 from kernel and 8
from app). `tests/sdk_internal/unit_tests_objects.cmake`, added through `CMAKE_PROJECT_INCLUDE`, links test-only copies of
those object libraries instead. Each copy has the same sources, properties and per-source properties, and is compiled as
the owner of the modules it imports from (`REX_BUILDING_KERNEL`, `REX_BUILDING_APP`); the rexui copy also makes
`image_decode.cpp` file-local (`STB_IMAGE_STATIC`). The shipped objects and DLLs and their exports are unchanged, and no
`/FORCE:MULTIPLE`, `/IGNORE:4217` or `--allow-multiple-definition` is used. `tools/run-sdk-internal-test.ps1` and `.sh`
use the same copies (`tests/sdk_internal/monolithic_objects.cmake`) and fail on any warning.

Linux: `bash tools/run-sdk-benchmarks.sh [--verbose] [CATCH2_FILTER]`, or `tools/test.sh --benchmark [CATCH2_FILTER]`.

### v0.14 and v0.15 runs of 2026-12-17

`out\benchmarks\rexglue-sdk-v0.14-rextest-benchmark-54dc932-Release-20261217T215514Z.csv` (115 cases) and
`rexglue-sdk-v0.15-rextest-benchmark-0a5135f-Release-20261217T215710Z.csv` (198) share 114 cases: 54 faster, 26 slower, 34
unchanged (95% intervals). Both ran on the same i9-14900 (hybrid P/E cores, no affinity), Clang 22.1.3, `-O3
-march=x86-64-v2`, two minutes apart, with Catch2's random order under different seeds (3636626833 and 1158294299). One
run per side gives no between-run variance, and 114 interval tests give some non-overlaps by chance.

| Slower case (v0.15 vs v0.14) | Code under test | Classification |
| :--- | :--- | :--- |
| Workspace heap, empty-loop baseline +196% | Identical test body; the real Allocate/Free rows are faster | Harness/code layout, not runtime |
| "N threads released and joined" baselines +76% to +134% (CS handoff, CS 4/8 threads, IRQL) | `benchmark_pool.h` identical; OS wake latency of pre-spawned threads; the 8-thread baseline is 17% faster | Scheduler/environment |
| Guest clock, 4-thread no-op baseline +76%, ScaleGuestDurationMillis 8 threads +55%, GetGuestTickFrequency 8 threads +19%, QueryGuestTickCount/SystemTime 8 threads +6% to +8% | `clock.cpp`, `chrono.h`, `clock_test.cpp` identical; relaxed loads; the no-op baseline rose most; 8-thread rounds overlapped about 56%; the 1-thread QueryGuestSystemTime is faster | Scheduler/environment |
| Shader already analyzed, empty-loop baseline +84% (0.21 to 0.39 ns), old path +1.9% | The `new: IsUcodeAnalyzed()` path the runtime uses is unchanged (0.437 to 0.438 ns) | Sub-ns layout; reference path only |
| Guest event: empty-call baseline +27%, KeSetEvent signaled +24%, KeResetEvent clear +12%, zero-timeout poll baseline +19% | Event path identical; the no-work baseline moved by the same proportion; KeSetEvent+KeResetEvent together is faster (334.5 to 301.2 ns) | Run-level shift/environment |
| Disabled `REXLOG_CAT_TRACE` +6% (0.11 ns) | `log_category.h` identical; `logger.h` only gained the non-virtual `IsFileOpen()` | Code layout |
| KeDelayExecutionThread(0) normal priority +5.9% | `xboxkrnl_threading.cpp`, `kernel_thread.cpp` identical; the thread count moved from thread start to `Thread::Create` | Scheduler (Sleep(0)) |
| Read/write lock baseline +5.3%, RequestRange empty-call baseline +5% (0.01 ns) | Baselines without the operation | Layout/environment |
| NtQueryVirtualMemory +4.2% to +4.5%, MmQueryAddressProtect +2% | `QueryRegionInfo`, `QueryProtect`, `xboxkrnl_memory.cpp` identical | Layout/environment |
| ResolveObject one thread +2.4% | `object_table.cpp` identical | Layout/environment |
| ModuleGroup Find +2.2% to +2.9% (about 2.6 ns per lookup) | Upstream added `std::shared_lock` to `ModuleGroup::Find`; interfaces are looked up when an object is built, not per frame | Real, upstream, justified by thread safety |
| PhysicalHeap::Decommit +0.4% | Upstream now calls the watch listeners for the whole range (a page read only when it became valid has no armed watch) | Real, upstream, justified by correctness |

No Crackdown patch lost an optimization and no case was a proven code regression, so no runtime patch changed. A
confirming measurement repeats paired runs (`-Baseline`) on P-cores only; no figure here is turned into a frame rate.

### The 1.64x run-wide slowdown of 2026-12-17

`rexglue-sdk-v0.15-...-20261217T215710Z.csv` (baseline) and `rexglue-sdk-v0.15.0-...-20261217T234855Z.csv` (candidate) come
from one SDK commit (`0a5135f`) and one patch series: the series was only moved from `patches/rexglue-sdk-v0.15` to
`patches/rexglue-sdk`, byte for byte. The report listed 198 benchmarks in both runs, 8 faster, 186 slower and 4 without a
difference, with HostAlloc 8 threads x3.9, `KeDelayExecutionThread(0)` x6.1 and a thread-create baseline x44.

| Evidence | Reading |
| :--- | :--- |
| The median candidate/baseline ratio is 1.644 and 186 of 198 cases moved the same way | A run-wide shift, not a set of regressions |
| The 49 empty `baseline:` benchmarks, which run no SDK code, have a median ratio of 1.632 | The shift is in the machine or the timing, not in the SDK |
| The ratio is the same from 1 ns to seconds, and flat across the run (1.54 to 1.75 in each sixth; the two runs had other Catch2 orders) | A steady state, not a thermal or cache event of one stretch |
| Catch2's clock resolution is 13.5 ns in the baseline and 15.1 ns in the candidate (14.4 ns in the v0.14 run) | The timing source itself was about 11% slower |
| In the build files that remain, every Release target uses `-O3 -DNDEBUG -march=x86-64-v2 -ffp-model=strict` (Clang 22.1.3, PCH); no Tracy, profiling, perf-counter or sanitizer define reaches SDK code; PGO and ThinLTO (patch 0102) apply only to `rexgpu-xenos-base` and `-d3d12`. The compile commands of the two runs' `unit_tests` were not kept | Nothing in the flags, the optimisation level, the instrumentation or the LTO points to the code; the runs' own flags are unverified |
| The monolithic copies exist for `rexapp`, `rexcodegen`, `rexglue` and `rexui` objects only; the slow cases (HostAlloc, `Ke*`, thread creation, guest clock) are in `rexbase` and `rexkernel`, which are compiled once and not copied | The copies cannot explain those cases |
| The CPU is an i9-14900 class hybrid part (8 performance cores with 2 threads, 16 efficient cores), the runs were not pinned, and `rextest_benchmark_all` runs in the high priority class by default | Thread placement, an efficient core, the power state or a concurrent load would each move every case by a similar factor |

What this proves and what it does not. The pair cannot show a code or build regression: the slowdown is uniform, includes
the empty reference benchmarks and is steady across the run. It is consistent with the machine's state during one of the
runs (E-core placement, clock, power or a concurrent program), but neither run recorded affinity, power plan, clock or load,
and the `unit_tests` compile commands of both runs were no longer in the build files when this was looked at (the runner
turns the tests off afterwards), so the machine cause is not proven either. The comparison is therefore classified as
potentially compromised, and the 186 slower cases are not regressions of the SDK. No patch changed because of it.

What the runner now does so that the next pair can decide it. Each CSV is written with its record (CPU, topology, affinity,
power plan, clock, load and busiest programs, flags and hash, LTO/PGO targets, instrumentation, harness equivalence, Catch2
seed, samples, SDK commit, patch fingerprint). The compile commands are read before the configuration is restored, and
every `-monolithic` copy is compared with its original per source (same flags; only `REX_BUILDING_*` and `STB_IMAGE_STATIC`
may differ). `-Repeat N` gives N runs under one configuration, `-Affinity` pins only the run's own process tree to the
performance cores and restores it, and the comparison states itself compromised when the whole run moved together, when the
reference benchmarks moved, when the two records differ or when the machine was busy. A confirming measurement is
`.\tools\run-sdk-benchmarks.ps1 -Repeat 3 -Affinity PCores` before and after the change under test, on an idle machine, then
`-Compare` with `;` joining the runs of a side.

The three runs of `-Repeat 3 -Affinity PCores` (load 28%, 16% and 46% at their starts) differed from one another by 1.2% to 4.6% in
the median, far below the earlier 1.64x, which supports a shift of the machine between the 2026-12-17 runs. They all recorded
`harness_equivalent: false` with 76 differences. A configure of the patched SDK in a separate folder reproduced exactly 76:
every source of the four `-monolithic` copies (rexapp 4, rexcodegen 44, rexglue 7, rexui 21) carried `-x c++` and nothing else,
because the copy set the `LANGUAGE` source property it had read from the original. `-x c++` selects the language that the `.cpp`
extension already selects, so no optimisation or code generation differed, but the copy no longer sets `LANGUAGE`, and the same
configure then gave identical flags for all 76 (`-O3 -DNDEBUG -ffp-model=strict -march=x86-64-v2` unchanged). The definitions that
still differ are the intended ones: `REX_BUILDING_KERNEL` (rexapp 4, rexglue 7, rexcodegen 44), `REX_BUILDING_APP` (rexcodegen 44)
and `STB_IMAGE_STATIC` (rexui 1). The copies were not rebuilt or linked after this change, so the LNK4217 and duplicate-symbol
result of the earlier build is not re-proven until the next `unit_tests` link. The 210 "compiler warnings" of the benchmark run
were 210 Catch2 `WARN` messages (`spirv_translation_benchmark_test.cpp(63): warning:` and the text under it), which are now counted as
benchmark diagnostics, apart from compiler, linker and runtime diagnostics; all of them stay in the logs.

## Consolidation to one SDK

v0.15.0 is the only supported SDK. The series moved from `patches/rexglue-sdk-v0.15` to `patches/rexglue-sdk`, byte for
byte (150 files and `baseline.env`). The v0.10 files that were in `patches/rexglue-sdk`, the stacks
`patches/rexglue-sdk-v0.12`, `-v0.13` and `-v0.14`, the selector `patches/rexglue-sdk-stack.env`,
`tools/rexglue-migration-ledger.ps1` and `tests/lote17_5_migration_ledger_tests.ps1` were removed. So were the stack
selection, the two-library v0.10 layout, the legacy `out\rexglue-sdk-src` workspace, the old-stack branches of the
runner, the build scripts and the tests, and `-CompareAll`/`-Stack` of the benchmarks. `tests/rexglue_sdk_stack_tests.ps1`
checks the single layout, the pin, the patch hygiene, this ledger's inventory and the fingerprint inputs, and that no tool,
test or build file refers to a removed stack. The runtime fingerprint does not include the folder name, so the move
changed no fingerprint (Release `4AA985C5F844`, RelWithDebInfo `03023E8AE463`, Debug `F38D458EB696`, codegen
`patched-a5381ce3cc67`) and needs no rebuild. This ledger and the v0.12, v0.13 and v0.14 ledgers are history.

## Validation results

Headless only. Nothing that opens a window, plays audio or launches the game was run, and no build or codegen was run.

| Check | Result |
| :--- | :--- |
| Both series apply strictly to pristine `v0.15.0`, trees identical to the resolved branches | Passed |
| Runner final-tree checks against both v0.15 trees, including the new digest and pipeline store checks | Passed; the digest check fails on stock v0.15 and the pipeline store check on the v0.14 trees |
| Crackdown translation units in the compile database against the patched v0.15 headers, production flags (`-fsyntax-only`) | 166 of 168 clean, 0 warnings; `tests/title_thread_shutdown_tests.cpp` and `tests/log_filter_tests.cpp` fail the same way against the v0.14 headers (the compile database predates their includes) |
| `tests/guest_isolation_tests.cpp` (`-fsyntax-only -Wall -Wextra`) and its assertions evaluated against the sources | Passed; the test binary was not built |
| 0191 sources and its SDK unit test (`-fsyntax-only -Wall -Wextra`) | Passed; the test itself was not run |
| `lote17_5_migration_ledger_tests` (v0.12, v0.13, v0.14 and v0.15 ledgers) | Passed, 7640 checks |
| `sdk_benchmark_compare_tests` (synthetic CSV files) | Passed, 15 checks |
| `tools/run-sdk-benchmarks.ps1` and `.sh` without a ready workspace | Refused with exit 78 and nothing built; the Linux series check refuses the Windows v0.14 tree and leaves its index unchanged |
| Base and TU6 codegen with the v0.15 codegen tool | Not run |
| The 22 runtime targets that `tests/CMakeLists.txt` builds (Base and TU6 session suites included) built against the v0.15 runtime and run headless | Passed, 0 compiler warnings. The tests that construct a `TitleRuntime` did not compile, and the session suites also carried a stale `GuestCalls` initializer from before 0.15 |
| `crackdown_lote1_runtime_tests` and `crackdown_lote3_audio_runtime_tests` through `tools\run-sdk-internal-test.ps1` | Passed, 0 warnings |
| `tools/dump_image/main.cpp` (`-fsyntax-only -Wall -Wextra` against the v0.15 headers) | Passed |
| Patched v0.15 runtime build, `tools\test.ps1 -Group all`, Linux build and AppImage, manual tests | Not run |

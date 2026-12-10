# ReXGlue SDK v0.12.0 -> v0.13.0 Migration Ledger

- **Previous baseline**: ReXGlue `v0.12.0` (`80d48f47ea2e68a5edcc8aec8ba758d8de07fefe`), stack `patches/rexglue-sdk-v0.12`
- **Target baseline**: ReXGlue `v0.13.0` (`c6a2915b67f2d62103a896cb5f8ff17c50dd185e`, 104 upstream commits), stack
  `patches/rexglue-sdk-v0.13`
- **Release downloads**: `rexglue-sdk-0.13.0-win-amd64.zip` SHA-256
  `538CD29F9F4D6A46774C06148EC1CCE19361F2FFE80DA479A0753289A20FAEB6`, `rexglue-sdk-0.13.0-linux-amd64.zip` SHA-256
  `271F501FF54B751F3CC70E2F018187B114EEB1EFCC71823F2B3C30163F0810D3`. Every runtime file hash in `baseline.env` comes from these
  two archives.
- **Original inventory**: `143` patches (`122` Windows, `108` Linux)
- **Final inventory**: `146` patches (`125` Windows, `111` Linux), 0183 included (see Patches added after the migration)
- **Selector**: `patches/rexglue-sdk-stack.env` names `rexglue-sdk-v0.13`. `patches/rexglue-sdk-v0.12` and `patches/rexglue-sdk`
  (v0.10.0) stay in the tree, inactive, as references and rollback stacks.

## Classification summary

| Classification | Count |
| :--- | ---: |
| Fully absorbed | 1 |
| Partially absorbed | 5 |
| Still required without changes | 129 |
| Still required with adaptation | 8 |
| Obsolete with evidence | 0 |
| **Total** | **143** |

"Without changes" means the added and removed lines of the patch are identical to the v0.12 patch: only the hunk positions and
the surrounding context moved. Each series was rebuilt commit by commit on the pinned tag, the Windows series first, the
Linux series from the same resolved commits plus the Linux-only patches. Both series apply cleanly to a pristine
`v0.13.0` checkout, and every shared patch has the same diff in both series.

## Method

1. The v0.12 series was replayed on `v0.13.0` one patch per commit. A conflict was resolved against the upstream commit
   that caused it, read in full; a similar upstream commit was never taken as equivalent without comparing behavior.
2. Every Windows runtime target and the codegen tool (`rexglue`) were compiled from the patched source with keep-going, to
   list all errors at once. One error remained (0179, below).
3. The platform-neutral files the `.linux.patch` patches change were compiled with `-fsyntax-only` from the Linux series'
   tree (Vulkan backend, command processor, texture cache, kernel memory). POSIX-only lines (0128) were reviewed by hand.
4. The 104 Crackdown translation units and a sample of the regenerated guest files were compiled with `-fsyntax-only` against
   the stock v0.13 headers with the patched headers laid over them, as a patched install holds them.

## Per-patch decisions

| v0.12 patch | Platform | Classification | v0.13 replacement | Upstream evidence and notes |
| :--- | :--- | :--- | :--- | :--- |
| `0001-xam-tile-to-texture.patch` | shared | Still required without changes | `0001-xam-tile-to-texture.patch` | The tile ABI fix is not upstream |
| `0003-physical-release-order.patch` | shared | Still required with adaptation | `0003-physical-release-order.patch` | Upstream replaced `REXSYS_FAIL` with `DeferLog` plus `return false` in `memory.cpp`; same order fix |
| `0004-excluded-audio-channels.patch` | shared | Still required without changes | `0004-excluded-audio-channels.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0005-vpkd3d128-in-place-source.patch` | shared | Still required without changes | `0005-vpkd3d128-in-place-source.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0006-d3d12-occlusion-query-results.windows.patch` | windows | Still required without changes | `0006-d3d12-occlusion-query-results.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0007-xma-context-sync-fixes.patch` | shared | Still required without changes | `0007-xma-context-sync-fixes.patch` | c170d3f adds `XMA_LOOP_DATA`/`SetLoopData` beside the patched lines; the change itself is unchanged |
| `0010-d3d12-adapter-preference.windows.patch` | windows | Still required without changes | `0010-d3d12-adapter-preference.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0011-vulkan-device-preference.patch` | shared | Still required without changes | `0011-vulkan-device-preference.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0012-msaa-2x-host-log.patch` | shared | Still required without changes | `0012-msaa-2x-host-log.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0016-perf-counter-batching.patch` | shared | Still required without changes | `0016-perf-counter-batching.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0017-vblank-thread-sleep-until-due.patch` | shared | Still required without changes | `0017-vblank-thread-sleep-until-due.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0018-vblank-thread-priority.windows.patch` | windows | Still required without changes | `0018-vblank-thread-priority.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0019-command-processor-waits.patch` | shared | Partially absorbed | `0019-command-processor-waits.patch` | c472de8, 4e4396f: WAIT_REG_MEM backs off between polls instead of sleeping `wait / 0x100` ms; the patch keeps `PollBackgroundWork` in the wait loop |
| `0020-wait-reg-mem-vblank-wake.patch` | shared | Still required with adaptation | `0020-wait-reg-mem-vblank-wake.patch` | Composed with the upstream back-off of c472de8/4e4396f: the vblank-event wait applies only to long waits after 16 attempts with vsync on, otherwise `back_off()` |
| `0023-ui-repaint-with-guest-frames.patch` | shared | Still required without changes | `0023-ui-repaint-with-guest-frames.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0024-gpu-register-write-bulk-path.patch` | shared | Partially absorbed | `0024-gpu-register-write-bulk-path.patch` | 33b6c1c writes type-0 packets as a register range with upstream `IsKnownRegister`; the patch keeps the `FromMem` context-range fast path |
| `0025-gpu-draw-path.patch` | shared | Still required without changes | `0025-gpu-draw-path.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0026-critical-section-idle-spin.patch` | shared | Still required without changes | `0026-critical-section-idle-spin.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0027-linux-command-thread-wait.linux.patch` | linux | Still required without changes | `0027-linux-command-thread-wait.linux.patch` | The worker loop is untouched upstream; only WAIT_REG_MEM changed |
| `0030-render-target-transfer-performance.patch` | shared | Still required without changes | `0030-render-target-transfer-performance.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0031-render-target-stencil-regions.patch` | shared | Still required without changes | `0031-render-target-stencil-regions.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0032-edram-dump-dirty-tiles.patch` | shared | Still required without changes | `0032-edram-dump-dirty-tiles.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0033-guest-fence-wake.patch` | shared | Still required without changes | `0033-guest-fence-wake.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0034-d3d12-submissions.windows.patch` | windows | Still required without changes | `0034-d3d12-submissions.windows.patch` | Overrides keep compiling against the new `PrepareForWait(is_memory, address, attempts)` signature |
| `0035-d3d12-render-target-transfers.windows.patch` | windows | Still required without changes | `0035-d3d12-render-target-transfers.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0036-d3d12-stencil-regions.windows.patch` | windows | Still required without changes | `0036-d3d12-stencil-regions.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0037-d3d12-edram-dump-dirty-tiles.windows.patch` | windows | Still required without changes | `0037-d3d12-edram-dump-dirty-tiles.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0038-vulkan-submissions-and-occlusion.linux.patch` | linux | Still required without changes | `0038-vulkan-submissions-and-occlusion.linux.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0039-vulkan-render-target-transfers.linux.patch` | linux | Still required without changes | `0039-vulkan-render-target-transfers.linux.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0040-vulkan-edram-dump-dirty-tiles.linux.patch` | linux | Still required without changes | `0040-vulkan-edram-dump-dirty-tiles.linux.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0041-resolve-copy-into-textures.patch` | shared | Still required with adaptation | `0041-resolve-copy-into-textures.patch` | 79f3f99 adds `integer_scale_bits` to a texture binding; the resolve rebind now recomputes it after `SwapRedBlueSwizzle` |
| `0042-d3d12-resolve-copy-into-textures.windows.patch` | windows | Still required without changes | `0042-d3d12-resolve-copy-into-textures.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0043-vulkan-resolve-copy-into-textures.linux.patch` | linux | Still required without changes | `0043-vulkan-resolve-copy-into-textures.linux.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0044-resolve-deferred-writeback.patch` | shared | Still required without changes | `0044-resolve-deferred-writeback.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0045-d3d12-resolve-deferred-writeback.windows.patch` | windows | Still required without changes | `0045-d3d12-resolve-deferred-writeback.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0046-vulkan-resolve-deferred-writeback.linux.patch` | linux | Still required without changes | `0046-vulkan-resolve-deferred-writeback.linux.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0047-internal-render-scale.patch` | shared | Still required without changes | `0047-internal-render-scale.patch` | 79f3f99 adds a system constant; the patch adds no constant, so the layouts do not collide |
| `0048-d3d12-internal-render-scale.windows.patch` | windows | Still required without changes | `0048-d3d12-internal-render-scale.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0049-vulkan-internal-render-scale.linux.patch` | linux | Still required without changes | `0049-vulkan-internal-render-scale.linux.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0050-xma-context-loop-layout-acquire-loads.patch` | shared | Still required without changes | `0050-xma-context-loop-layout-acquire-loads.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0051-audio-callback-pacing.patch` | shared | Still required without changes | `0051-audio-callback-pacing.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0052-vrsqrtefp-bit-exact-estimate.patch` | shared | Still required without changes | `0052-vrsqrtefp-bit-exact-estimate.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0053-vulkan-occlusion-query-results.linux.patch` | linux | Still required without changes | `0053-vulkan-occlusion-query-results.linux.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0054-input-mnk-keystrokes-from-keybinds.patch` | shared | Still required without changes | `0054-input-mnk-keystrokes-from-keybinds.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0055-input-mnk-mouse-look-speed.patch` | shared | Still required without changes | `0055-input-mnk-mouse-look-speed.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0056-readback-resolve-max-bytes.patch` | shared | Still required without changes | `0056-readback-resolve-max-bytes.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0057-d3d12-readback-resolve-max-bytes.windows.patch` | windows | Still required without changes | `0057-d3d12-readback-resolve-max-bytes.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0058-vulkan-readback-resolve-max-bytes.linux.patch` | linux | Still required without changes | `0058-vulkan-readback-resolve-max-bytes.linux.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0059-save-recovery-lazy-zero-page.patch` | shared | Still required without changes | `0059-save-recovery-lazy-zero-page.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0062-resolve-sample-select-log-once.patch` | shared | Still required without changes | `0062-resolve-sample-select-log-once.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0063-guest-fault-region-diagnostic.patch` | shared | Still required without changes | `0063-guest-fault-region-diagnostic.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0064-invalid-texture-fetch-log-once.patch` | shared | Fully absorbed | None (dropped) | 530adab logs an invalid fetch constant once per signature (`WARN_FIRST`) |
| `0065-guest-recovery-refuses-stack-faults.patch` | shared | Still required without changes | `0065-guest-recovery-refuses-stack-faults.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0066-quiet-expected-file-probe-misses.patch` | shared | Still required without changes | `0066-quiet-expected-file-probe-misses.patch` | 2c8e36e (UTF-8 paths) touches none of its files; the expected-miss filter is unchanged |
| `0067-sdl-video-failure-guidance.linux.patch` | linux | Still required without changes | `0067-sdl-video-failure-guidance.linux.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0069-command-processor-progress-wake.patch` | shared | Still required without changes | `0069-command-processor-progress-wake.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0070-vfs-host-lookup-work.patch` | shared | Still required without changes | `0070-vfs-host-lookup-work.patch` | 2c8e36e (UTF-8 paths) touches none of its files; the lookup work is unchanged |
| `0073-d3d12-occlusion-query-index-reuse.windows.patch` | windows | Still required without changes | `0073-d3d12-occlusion-query-index-reuse.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0078-gpu-shared-memory-lock-free-validity.patch` | shared | Still required without changes | `0078-gpu-shared-memory-lock-free-validity.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0079-gpu-side-effect-free-register-ranges.patch` | shared | Still required with adaptation | `0079-gpu-side-effect-free-register-ranges.patch` | Applies to the `FromMem` path that 0024 keeps; the type-0 path is upstream now |
| `0080-gpu-draw-state-memo.patch` | shared | Still required without changes | `0080-gpu-draw-state-memo.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0081-d3d12-async-submission.windows.patch` | windows | Still required without changes | `0081-d3d12-async-submission.windows.patch` | Overrides keep compiling against the new `PrepareForWait` signature |
| `0082-d3d12-draw-state-memo.windows.patch` | windows | Still required without changes | `0082-d3d12-draw-state-memo.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0083-d3d12-host-threads-avoid-cpu0.windows.patch` | windows | Still required without changes | `0083-d3d12-host-threads-avoid-cpu0.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0084-imgui-mouse-cursors.patch` | shared | Still required without changes | `0084-imgui-mouse-cursors.patch` | Context moved with the UI exclusive-input work (e6eb9e9); same change |
| `0085-logging-detach-file-sink.patch` | shared | Still required without changes | `0085-logging-detach-file-sink.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0087-rtl-compare-string-n-lengths.patch` | shared | Still required without changes | `0087-rtl-compare-string-n-lengths.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0090-d3d12-render-target-cache-unused-counters.windows.patch` | windows | Still required without changes | `0090-d3d12-render-target-cache-unused-counters.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0094-input-activity-callback.patch` | shared | Still required without changes | `0094-input-activity-callback.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0095-fused-vector-multiply-add.patch` | shared | Still required without changes | `0095-fused-vector-multiply-add.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0096-xma-context-stall-guards.patch` | shared | Still required without changes | `0096-xma-context-stall-guards.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0097-inline-bit-scan-forward.windows.patch` | windows | Still required without changes | `0097-inline-bit-scan-forward.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0098-gpu-plugin-thinlto.windows.patch` | windows | Still required without changes | `0098-gpu-plugin-thinlto.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0099-d3d12-unchanged-constant-writes.windows.patch` | windows | Still required without changes | `0099-d3d12-unchanged-constant-writes.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0100-texture-cache-resolve-target-index.windows.patch` | windows | Still required without changes | `0100-texture-cache-resolve-target-index.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0101-d3d12-per-draw-loops.windows.patch` | windows | Still required without changes | `0101-d3d12-per-draw-loops.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0102-gpu-plugin-pgo.windows.patch` | windows | Still required without changes | `0102-gpu-plugin-pgo.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0103-d3d12-present-latency-wait.windows.patch` | windows | Still required without changes | `0103-d3d12-present-latency-wait.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0104-xex-patch-path.patch` | shared | Still required without changes | `0104-xex-patch-path.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0107-recompiled-module-unload-key.patch` | shared | Still required without changes | `0107-recompiled-module-unload-key.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0108-heap-release-failure-address.patch` | shared | Still required with adaptation | `0108-heap-release-failure-address.patch` | Same `DeferLog` change in `BaseHeap::Release`; the address is still logged |
| `0110-host-fp-exception-mask.patch` | shared | Still required without changes | `0110-host-fp-exception-mask.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0113-gpu-device-loss-monitor.patch` | shared | Still required without changes | `0113-gpu-device-loss-monitor.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0115-d3d12-device-lost-and-dred.windows.patch` | windows | Still required without changes | `0115-d3d12-device-lost-and-dred.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0116-d3d12-vertex-fetch-and-3d-wrapper-safety.windows.patch` | windows | Still required without changes | `0116-d3d12-vertex-fetch-and-3d-wrapper-safety.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0117-vulkan-vram-fallback-and-device-fault.patch` | shared | Still required without changes | `0117-vulkan-vram-fallback-and-device-fault.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0118-vulkan-device-lost-and-crash-guards.patch` | shared | Still required without changes | `0118-vulkan-device-lost-and-crash-guards.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0119-sdl-audio-return-credit-on-failed-write.patch` | shared | Still required without changes | `0119-sdl-audio-return-credit-on-failed-write.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0120-audio-sdl-device-sample-frames.patch` | shared | Still required without changes | `0120-audio-sdl-device-sample-frames.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0121-audio-thread-priority.patch` | shared | Still required without changes | `0121-audio-thread-priority.patch` | 9185dbc changes yields on macOS only |
| `0122-audio-unregister-and-shutdown-hardening.patch` | shared | Still required without changes | `0122-audio-unregister-and-shutdown-hardening.patch` | 55dfbdd fades and silences client frames once a title terminates; the patch still bounds the callback exit and hardens unregister and shutdown |
| `0123-xma-stream-packet-continuity.patch` | shared | Still required without changes | `0123-xma-stream-packet-continuity.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0125-mmio-write-fault-callback-first.patch` | shared | Still required without changes | `0125-mmio-write-fault-callback-first.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0126-write-watch-fault-poll-for-global-lock.patch` | shared | Still required without changes | `0126-write-watch-fault-poll-for-global-lock.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0127-command-processor-wait-reg-mem-shutdown.patch` | shared | Still required without changes | `0127-command-processor-wait-reg-mem-shutdown.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0128-posix-private-guest-memory-unlink.linux.patch` | linux | Partially absorbed | `0128-posix-private-guest-memory-unlink.linux.patch` | c26ba91 unlinks the shared memory name on macOS only; the patch adds the Linux branch |
| `0132-guest-interrupt-lock-thread-state.patch` | shared | Still required without changes | `0132-guest-interrupt-lock-thread-state.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0133-d3d12-index-buffer-view-memo.windows.patch` | windows | Still required without changes | `0133-d3d12-index-buffer-view-memo.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0134-d3d12-per-draw-vertex-buffer-residency.windows.patch` | windows | Still required without changes | `0134-d3d12-per-draw-vertex-buffer-residency.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0135-gpu-streamed-dynamic-pages.patch` | shared | Still required without changes | `0135-gpu-streamed-dynamic-pages.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0136-d3d12-streamed-dynamic-pages.windows.patch` | windows | Still required without changes | `0136-d3d12-streamed-dynamic-pages.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0137-vulkan-per-draw-vertex-buffer-residency.linux.patch` | linux | Still required without changes | `0137-vulkan-per-draw-vertex-buffer-residency.linux.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0138-vulkan-streamed-dynamic-pages.linux.patch` | linux | Still required without changes | `0138-vulkan-streamed-dynamic-pages.linux.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0139-vulkan-unchanged-constant-writes.linux.patch` | linux | Still required without changes | `0139-vulkan-unchanged-constant-writes.linux.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0140-vulkan-float-constant-runs.linux.patch` | linux | Still required without changes | `0140-vulkan-float-constant-runs.linux.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0141-vulkan-index-buffer-binding-memo.linux.patch` | linux | Still required without changes | `0141-vulkan-index-buffer-binding-memo.linux.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0142-gpu-plugin-thinlto.linux.patch` | linux | Still required without changes | `0142-gpu-plugin-thinlto.linux.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0143-texture-mip-layout.patch` | shared | Still required without changes | `0143-texture-mip-layout.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0144-d3d12-scaled-buffer-and-view-size-guards.windows.patch` | windows | Still required without changes | `0144-d3d12-scaled-buffer-and-view-size-guards.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0145-d3d12-scaled-mip-copy-extent.windows.patch` | windows | Still required without changes | `0145-d3d12-scaled-mip-copy-extent.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0147-sdl-input-hotplug-and-rumble-safety.patch` | shared | Still required without changes | `0147-sdl-input-hotplug-and-rumble-safety.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0148-xam-zero-size-profile-settings.patch` | shared | Still required without changes | `0148-xam-zero-size-profile-settings.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0149-profile-and-content-atomic-io.patch` | shared | Partially absorbed | `0149-profile-and-content-atomic-io.patch` | ecadf2a/111eba9/0f0a533 retry host replaces with unique temp names and wait for content installs; 81e184c1 uses the error-code `std::filesystem` overloads; the patch keeps write-through on every replace and the content file name checks before `WaitForInstall` |
| `0150-xdbf-bounds-validation.patch` | shared | Still required without changes | `0150-xdbf-bounds-validation.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0151-local-user-display-names.patch` | shared | Still required without changes | `0151-local-user-display-names.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0152-xam-offline-live-services.patch` | shared | Still required without changes | `0152-xam-offline-live-services.patch` | 2f9f23e stubs `XNetLogonGetTitleID`/`XamUserGetAgeGroup`; the patch forwards other Live UI exports |
| `0153-inline-bit-scan-forward.linux.patch` | linux | Still required without changes | `0153-inline-bit-scan-forward.linux.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0154-texture-cache-resolve-target-index.linux.patch` | linux | Still required without changes | `0154-texture-cache-resolve-target-index.linux.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0155-vulkan-draw-state-memo.linux.patch` | linux | Still required without changes | `0155-vulkan-draw-state-memo.linux.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0156-settings-legacy-aliases.patch` | shared | Partially absorbed | `0156-settings-legacy-aliases.patch` | df6e758 retires `user_language`, `hid_mappings_file` and `user_data_root`, so those three aliases are dropped; the app migrates stored files instead (`src/retired_settings.h`) |
| `0157-d3d12-settings-legacy-aliases.windows.patch` | windows | Still required without changes | `0157-d3d12-settings-legacy-aliases.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0158-hid-mouse-lock-suspend.patch` | shared | Still required with adaptation | `0158-hid-mouse-lock-suspend.patch` | Stock `IInputSystem` is version 8 in v0.13; the patched interface moves to 9 |
| `0159-hid-pad-focus-gate.patch` | shared | Still required without changes | `0159-hid-pad-focus-gate.patch` | 25de445 adds `hid.sdl.background_events` (off by default, SDL hint); the gate still applies at the input system |
| `0160-ui-export-image-decode.patch` | shared | Still required without changes | `0160-ui-export-image-decode.patch` | f2632b5 does not export image decoding; the launcher icons still need it |
| `0161-filesystem-open-xex-title-xdbf.patch` | shared | Still required without changes | `0161-filesystem-open-xex-title-xdbf.patch` | f2632b5 falls back to the XDBF of a loaded title only; the launcher reads achievement icons before any title loads |
| `0162-ui-window-state-getters.patch` | shared | Still required with adaptation | `0162-ui-window-state-getters.patch` | Stock `IUISystem` is version 5 in v0.13; the patched interface moves to 6 |
| `0163-host-provider-reserved-device-names.patch` | shared | Still required without changes | `0163-host-provider-reserved-device-names.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0164-sdl3-skip-elf-linker-options-for-msvc-targets.windows.patch` | windows | Still required without changes | `0164-sdl3-skip-elf-linker-options-for-msvc-targets.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0165-glslang-find-python3.windows.patch` | windows | Still required without changes | `0165-glslang-find-python3.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0166-xam-content-create-opens-undeletable-content.patch` | shared | Still required without changes | `0166-xam-content-create-opens-undeletable-content.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0167-content-delete-logs-refusal-reason.patch` | shared | Still required without changes | `0167-content-delete-logs-refusal-reason.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0168-ui-serve-posts-dispatches-window-events.patch` | shared | Still required without changes | `0168-ui-serve-posts-dispatches-window-events.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0169-nt-file-io-writes-status-block-on-error.patch` | shared | Still required without changes | `0169-nt-file-io-writes-status-block-on-error.patch` | 0eec4fa reads `NtOpenFile` arguments in order; the status block write is separate |
| `0170-sdl3-input-pump-does-not-wait-for-ui-thread.patch` | shared | Still required without changes | `0170-sdl3-input-pump-does-not-wait-for-ui-thread.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0171-present-thread-redraws-overlays-without-title-frames.patch` | shared | Still required without changes | `0171-present-thread-redraws-overlays-without-title-frames.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0172-content-and-file-request-diagnostics.patch` | shared | Still required without changes | `0172-content-and-file-request-diagnostics.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0173-nt-file-io-reports-pending-on-async-handles.patch` | shared | Still required without changes | `0173-nt-file-io-reports-pending-on-async-handles.patch` | 0eec4fa does not change async completion; `STATUS_PENDING` still needs the patch |
| `0174-single-sample-surfaces.patch` | shared | Still required without changes | `0174-single-sample-surfaces.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0175-d3d12-single-sample-surfaces.windows.patch` | windows | Still required without changes | `0175-d3d12-single-sample-surfaces.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0176-vulkan-single-sample-surfaces.windows.patch` | windows | Still required without changes | `0176-vulkan-single-sample-surfaces.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0177-vulkan-single-sample-surfaces.linux.patch` | linux | Still required without changes | `0177-vulkan-single-sample-surfaces.linux.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0178-ui-no-sdk-developer-overlays.patch` | shared | Still required without changes | `0178-ui-no-sdk-developer-overlays.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0179-input-mnk-wheel-pulses-and-keyboard-layer.patch` | shared | Still required with adaptation | `0179-input-mnk-wheel-pulses-and-keyboard-layer.patch` | Interface version 9 to 10 on top of 0158; `rex::kPadButtonCount` became `PadInput::kCount` (found by compiling the series) |

### 0179: the error the compiler found

`rex::kPadButtonCount` no longer exists in v0.13.0: the pad buttons became `rex::PadInput` with an `EnumSet`, and the
count is `PadInput::kCount`. The keyboard layer table in `src/hid/keyboard_mouse_pad.cpp` is now sized by
`static_cast<size_t>(rex::PadInput::kCount)`. The same fix is in both series. No other patch needed a change to compile.

## Patches added after the migration

| Patch | Platform | Purpose |
| :--- | :--- | :--- |
| `0180-ui-achievement-toast-heading.patch` | shared | Exports `rex::ui::SetAchievementToastHeading` (new header `rex/ui/achievement_toast_text.h`) so the achievement unlocked notification is not headed in English when the title runs in Brazilian Portuguese; no class layout or interface version changes |
| `0181-ui-vector-font-and-framebuffer-scale.patch` | shared | The in-game ImGui host loads a system vector font (Segoe UI, Arial, Noto Sans, DejaVu Sans or Liberation Sans) and sets `io.DisplayFramebufferScale` to the content scale, so glyphs are baked at the framebuffer density instead of scaling the 10 px bitmap font, at a 14 px logical size; no class layout or interface version changes |
| `0182-native-ui-hd-telemetry.patch` | shared | Bounded `NATIVE_UI_HD` log lines for each distinct resolve (`draw_state::GetResolveInfo`) and each distinct 2D texture binding (the shared texture cache binding update), both in code shared by D3D12 and Vulkan; no class layout or interface version changes |
| `0183-xam-wsa-wait-all-maps-to-wait-type.patch` | shared | `WSAWaitForMultipleEvents` maps its wait-all flag to the kernel wait type instead of passing it through, so a wait for any socket event returns on the first signalled one and names it; no class layout or interface version changes |

## API and ABI

### Interface versions

Interface versions are the ABI boundary between the host and the modules. A module built against another version of an
interface is refused when the host asks for it.

| Interface | v0.12 patched install | v0.13.0 stock | v0.13 patched | Changed by |
| :--- | ---: | ---: | ---: | :--- |
| `IAudioSystem` | 3 | 4 | 4 | upstream |
| `IGraphicsSystem` | 3 | 4 | 4 | upstream |
| `IInputSystem` | 6 | 8 | 10 | upstream to 8; 0158 to 9; 0179 to 10 |
| `IUISystem` | 4 | 5 | 6 | upstream to 5; 0162 to 6 |
| `ISettingsRegistry` | 2 | 3 | 3 | upstream |
| `IObjectTable` | 4 | 5 | 5 | upstream |
| `IFileSystemFactory` | 3 | 2 | 3 | 0161 (stock 2 to 3) |
| `IModule` | 2 | 2 | 2 | none |

The other 21 interfaces keep their versions; upstream bumps a version only when that interface changes. The
`IFileSystemFactory` declaration in the patched tree is the same in both SDKs except for one documentation comment
(disc images, f24653ae), so 3 is the correct version in both.

A version handshake alone cannot keep every v0.12 binary out, because interfaces that did not change keep their numbers,
and `ReXBuildIdentity` is only logged. A v0.12 binary cannot reach a v0.13 build because:

1. `cmake/rexglue_pregenerated.cmake` and `tests/CMakeLists.txt` read the SDK version of the active stack and call
   `find_package(rexglue <version> EXACT REQUIRED)`.
2. The install check (`Get-RexglueInstallProblems`) rejects an installed runtime of another SDK version. `codegen.ps1` moves
   such an install aside to `tools\rexglue\win-amd64-<version>` before it extracts the pinned release. It never deletes it.
3. Every stock file of the install is checked against the SHA-256 in `baseline.env`. Every patched file is checked against
   the runtime stamp, which records the fingerprint of the active stack.
4. `build.ps1` compares every DLL next to `crackdown.exe` with the install by hash, after the build and before `-Run`.
   `-Run` does not start a mismatched set.

No compatibility wrapper was added.

### Other v0.13 API changes

| Change | Upstream | Crackdown impact |
| :--- | :--- | :--- |
| `GuestStdVector` layouts (allocator-first vectors) | 85285a1, db52a29 | None: the app reads no guest `std::vector`. Kept for future work. |
| `IBindingSet::FindConflicts` | input binding work | None: the binding editor keeps its own conflict rules. |
| `EnumSet<PadInput>` in place of the pad button count | input binding work | 0179 adapted; `src/input_context_rules.h` already names `rex::PadInput` values. |
| `IDialog::WantsExclusiveInput` (pure virtual) | e6eb9e9 | All six Crackdown dialogs derive from `DialogBase`, whose default is `false`. Behavior is unchanged. |
| `KernelThread::SelfSuspend(u32*)` | kernel thread work | Kernel internal; no patch and no app code calls it. |
| `IGuestEvent::Set`/`Reset` and `Pulse` return the state before the call (`i32`) | kernel event work | Kernel internal; the patches that touch events compile unchanged and use no return value. |
| `X_FILE_BASIC_INFORMATION` layout | 0eec4fa | Kernel internal; 0169 and 0173 apply unchanged. |
| `App::OnStop` | 3fb2f3c | Not overridden: Crackdown stops its own work in its lifecycle code. Kept for future work. |
| Interfaces are found only through modules that list them, and lookups are cached | e118973, c627174 | None: Crackdown serves no interface from an app module, and every SDK module lists what it serves. |
| Retired flat setting names | df6e758 | See Settings. |
| `EndSession` resets the settings of owners that are no longer registered | 5cc6653e | None: Crackdown unregisters its owner in `OnRelease`, and its relaunch runs while the runtime is live. |

## Settings

### Retired flat names

v0.13.0 removes the flat names of path, language, license and mapping settings. Crackdown registered aliases for seven of
them in `src/setting_access.cpp`, and those aliases are gone. The stored files are migrated instead:

| Retired name | Current name |
| :--- | :--- |
| `user_data_root` | `app.user_root` |
| `cache_root` | `app.cache_root` |
| `game_data_root` | `title.game_root` |
| `update_data_root` | `title.update_root` |
| `metadata_root` | `title.metadata_root` |
| `user_language` | `kernel.user_language` |
| `user_country` | `kernel.user_country` |
| `license_mask` | `kernel.license_mask` |
| `headless` | `kernel.headless` |
| `hid_mappings_file` | `hid.sdl.mappings_file` |

Upstream also retires names that have no replacement (codegen limits, `video_driver`, `input_backend` and others). Crackdown
never wrote them; a hand-edited file that holds one keeps the line, and the registry ignores it.

The command-line flags `--user_data_root`, `--game_data_root`, `--update_data_root`, `--cache_root`, `--metadata_root` and
`--config_file` are still accepted and map to the current names.

### Migration

`MigrateRetiredSettingNames` (`src/retired_settings.h`) rewrites stored files. `MigrateRetiredSettings`
(`src/settings.cpp`) runs it on the player settings file, after the renderer migration, and on the shipped config.

- Only top-level keys are renamed. Lines inside a `[table]`, comments and unknown keys are kept byte for byte.
- When the current name is already set, the retired line is dropped and the current value wins. A repeated retired line
  is dropped too.
- The file is written through the existing atomic replace (temporary file, then rename), with a `.bak` copy of the
  original. A file without retired names is not rewritten, so the migration is idempotent.
- Player files of v0.6.x and v0.12 builds hold no retired names (Crackdown set `user_language` only at runtime), so they
  are not touched. Only hand-edited files change.

The fallback that applies a player file to the registry walks TOML tables, so dotted names such as `kernel.user_language`
reach the registry when written as tables.

### Precedence and saving

The layers are unchanged: defaults, then the title layer (`kTitle`, where Crackdown sets the user root and the
`{user_root}/cache` cache root), then the file layer, then the command line. v0.13 adds an environment layer
(`REX_<SCOPE>_<NAME>`); Crackdown sets no such variable. The registry's `Save` is used only by the ReXGlue settings
overlay, which stays disabled. Crackdown keeps writing its own files through `TextFileSettings`, which keeps unknown
lines.

### Shader caches and the portable layout

The cache root resolves to the same folder as before, and no cache file is moved, renamed or deleted. Upstream 79f3f99
and 189b0f1d bump the shader modification version, so stored pipelines are rebuilt once on the first v0.13 run. The
portable layout (`user_data` beside the executable) is unchanged.

## Codegen and generated code

### Identity and freshness

The identity of the codegen tool now includes the SDK commit:
`patched-<first 12 hex of SHA-256("sdk=<SDK_COMMIT>\n" + "<patch>=<SHA-256>" lines of the codegen patches)>`. Until now
only the codegen patches were hashed, so a new SDK with the same codegen patches gave the same identity. Generated code
of the old SDK would then have been reported as current.

| Stack | Codegen patches | Identity |
| :--- | :--- | :--- |
| `rexglue-sdk-v0.13` (active) | 0052, 0095, 0132 | `patched-8a975739863b` |
| `rexglue-sdk-v0.12` | 0052, 0095, 0132 | `patched-bd4cf82adc43` |
| `rexglue-sdk` (v0.10.0) | see the stack | `patched-add8bf0af1f0` |

The first line of each stamp records the SDK version, the short commit and the identity
(`rexglue  0.13.0 c6a2915b67f2 patched-8a975739863b`). `tools/codegen-inputs.ps1` (Windows) and
`tools/check-guest-code.sh` (Linux) compute the same identity. When the installed codegen tool reports another SDK
version, `build.ps1` reports the guest code as stale and names `codegen.ps1` as the fix. It no longer asks for a manual
delete.

### Regeneration

Base and TU6 were regenerated with `tools\codegen.ps1` and `tools\codegen-tu6.ps1`, using the codegen tool built from
the v0.13 series. No generated file was edited by hand. Compared with the v0.12 output:

- **Identity.** The XEX identities are the same (Base and TU6), and so are the function inventory, the function
  mappings and the call usage tables.
- **Hooks.** All mid-function hooks are present, including the Free Aim, MnK and display hooks.
- **FP mode.** Base and TU6 each differ from v0.12 only by 18 inserted lines, `ctx.fpscr.DisableFlushMode();`, right after
  a mid-function hook call. This is 43c2983: a hook may leave flush-to-zero on, and the guest code after it expects it
  off.
- **Manifests.** Codegen wrote `sdk_version = "0.13.0"` into `crackdown_manifest.toml` and `crackdown_tu6_manifest.toml`.
- **Freshness.** Both stamps name the v0.13 identity; `build.ps1` reports the guest code as current.

## Runtime fingerprints

| Configuration | v0.13 patched fingerprint (computed) | Previous v0.12 install |
| :--- | :--- | :--- |
| Debug | `553F5C35ACB3` | not installed |
| RelWithDebInfo | `00E16949241D` | `4311A833C467` |
| Release | `B0E59528CFCC` | `CFC69D90B89E` |

The RelWithDebInfo runtime was built and installed afterwards: the installed stamp names `00E16949241D` (121 patches), and
the manual session `build/logs/crackdown_042.log` loaded every module as SDK build 0.13.0. Release and Debug are not built.

## Features

Every Crackdown feature patch carries over:
- Free Aim, MnK and the binding editor;
- frame pacing and 60/120 FPS;
- DLSS and FSR 3.1;
- MSAA modes;
- display, HUD and XUI fit;
- launcher achievements and icons (0161/0160/0001);
- saves, profiles and content atomic I/O;
- the Getting Busy toggle and DLC;
- the shutdown and hang fixes 0166-0173.

The ReXGlue console and the F3/F4/F7 overlays stay disabled (`sdk_developer_overlays_tests`). No default changed.

### Review of 0166-0179

Every patch below keeps its added and removed lines; the removed lines are still in `v0.13.0` as they were. The upstream
commits that touch the same files were read to check that none of them fixes the same behavior somewhere else.

| Patch | Upstream commits on its files | Decision |
| :--- | :--- | :--- |
| `0166-xam-content-create-opens-undeletable-content` | 0eec4fa (NtOpenFile arguments), 1266bae (completion timeout) | Still required without changes; content creation is not touched. |
| `0167-content-delete-logs-refusal-reason` | 81e184c1, 0f0a533, dda5fb1 | Still required without changes; the delete refusal is still silent upstream. |
| `0168-ui-serve-posts-dispatches-window-events` | e6eb9e9 (exclusive input), f355a70, 6a7c843 | Still required without changes; the window event dispatch from posted work is not upstream. |
| `0169-nt-file-io-writes-status-block-on-error` | 0eec4fa, 1266bae | Still required without changes; the status block is still not written on error upstream. |
| `0170-sdl3-input-pump-does-not-wait-for-ui-thread` | 25de445 (background events), 2c8e36e, 81e184c1 | Still required without changes; 25de445 only sets an SDL hint, and the pump still waits for the UI thread upstream. |
| `0171-present-thread-redraws-overlays-without-title-frames` | none | Still required without changes. |
| `0172-content-and-file-request-diagnostics` | 0eec4fa, 1266bae | Still required without changes; diagnostics only. |
| `0173-nt-file-io-reports-pending-on-async-handles` | 0eec4fa, 1266bae | Still required without changes; async completion is unchanged upstream. |
| `0174-single-sample-surfaces` | df6e758 (retired names) | Still required without changes; `single_sample_surfaces` is a Crackdown setting, not a retired name. |
| `0175`/`0176`/`0177` single-sample surfaces | 79f3f99 (integer fetch scaling), 6661ef6 (D3D12 stencil), 81e184c1 | Still required without changes; 79f3f99 adds a system constant beside the patched code and does not collide. |
| `0178-ui-no-sdk-developer-overlays` | e6eb9e9, f355a70, 6a7c843 | Still required without changes; the console and F3/F4/F7 overlays stay disabled. |
| `0179-input-mnk-wheel-pulses-and-keyboard-layer` | input binding work | Still required with adaptation: interface 9 to 10, `PadInput::kCount`. |

## Upstream improvements

Adopted with the baseline (no Crackdown change needed):
- 43c2983: FP mode restored after mid-function hooks.
- c472de8, 4e4396f: WAIT_REG_MEM back-off, composed with 0020.
- 33b6c1c: type-0 register ranges.
- 530adab: replaces 0064.
- ecadf2a, 111eba9, 0f0a533, 81e184c1: atomic replace retries, composed with 0149.
- 55dfbdd: APU fade and silence on title termination.
- 0eec4fa: `NtOpenFile` argument order.
- 2f9f23e: Live title ID and age group stubs.
- c170d3f: XMA loop data.
- 2c8e36e: UTF-8 host paths.
- 18e4581: Vulkan present semaphore.
- 6661ef6: D3D12 back-face stencil reference.
- b9211fe: texture unwatch under the watch lock.

Evaluated and not used:
- **f2632b5 (XDBF fallback).** It reads the XDBF of a loaded title only. The launcher shows achievement icons before
  any title loads, so 0161, 0160 and 0001 stay.
- **25de445 (`hid.sdl.background_events`).** It is off by default and only sets an SDL hint. Crackdown keeps its own
  focus gate (0159).

For later reference only, not wired into Crackdown:
- f24653ae: a GDFX disc image as the game root (native ISO).
- c49dae9: `AllocateThunk` host functions.
- 25d7997: title sockets (`accept`, `FIONREAD`, privileged ports).
- 85285a1, db52a29: guest vectors.
- 3fb2f3c: `OnStop`.

## Windows and Linux

- Both series apply to a pristine `v0.13.0` checkout. Windows has 121 patches and Linux 107.
- The Linux scripts are driven by the stack: `rexglue-stack.sh` reads the selector and `baseline.env`, and
  `check-guest-code.sh` mirrors the Windows identity.
- The glibc 2.31 floor, the Ubuntu 20.04 build host, `clang++-20`, `-march=x86-64-v2` and the AppImage packaging are
  unchanged.
- The Linux-only files changed by `.linux.patch` were compiled with `-fsyntax-only` from the Linux series' tree. A Linux
  build and the AppImage were not run in this migration (no WSL validation).

## Validation

Validation results are recorded at the end of this file.

## Rollback to v0.12.0

`patches/rexglue-sdk-v0.12` is untouched and inactive. A rollback moves these together:

1. Set `ACTIVE_SDK_STACK=rexglue-sdk-v0.12` in `patches/rexglue-sdk-stack.env`.
2. Revert the application changes of this migration (`src/retired_settings.h`, the `kernel.user_language` and
   `hid.sdl.mappings_file` names, the alias removals). v0.12 still accepts the flat names, and it reads files that the
   migration rewrote to the current names, because v0.12 already declares those names.
3. Move `tools\rexglue\win-amd64` aside. To bring back the v0.12 install that `codegen.ps1` moved aside, rename
   `tools\rexglue\win-amd64-0.12.0` to `win-amd64`, or let `codegen.ps1` extract the v0.12 release.
4. Run `.\tools\codegen.ps1` and `.\tools\codegen-tu6.ps1`. The v0.12 identity is `patched-bd4cf82adc43`, so the v0.13
   generated code is reported as stale.
5. Run `.\tools\build.ps1`. The v0.12 fingerprints (`4311A833C467` RelWithDebInfo, `CFC69D90B89E` Release) are built or
   reused.

Player data, saves, profiles, DLC, settings and shader caches are never part of a rollback.

## Validation results

Headless only; nothing that opens a window, plays audio or launches the game was run. No full build was run. The
RelWithDebInfo runtime is installed (see Runtime fingerprints).

| Check | Result |
| :--- | :--- |
| Both series apply to pristine `v0.13.0` (`rexglue-patch-series`, 64 checks) | Passed |
| Every Windows runtime target and `rexglue` compile from the patched tree | Passed after the 0179 fix |
| Linux series files (`-fsyntax-only`) | Passed |
| 104 Crackdown translation units and generated samples against the patched headers (`-fsyntax-only`) | Passed, 0 warnings |
| Base and TU6 codegen, stamps and `Test-BuildPrerequisites` | Passed: guest code current |
| `lote17_5_migration_ledger_tests` (v0.12 and v0.13 ledgers) | Passed |
| `pure` group (`tools\test.ps1`): 95 of 95, including `sdk_patch_guards_tests`, `sdk_workspace_tests` (Git Bash) and the eight targets that failed after the migration | Passed, 0 compiler warnings |
| `runtime` group against the installed RelWithDebInfo runtime (`-RuntimeTests -RuntimeConfig RelWithDebInfo`) | 14 passed, 0 failed; `crackdown_lote1_runtime_tests` and `crackdown_lote3_audio_runtime_tests` are skipped (they link `APU`, `XMADecoder`, `TitleState` and `SocketObject`, which the shared libraries do not export) and `crackdown_shutdown_order_tests` is manual |
| `rexglue-v012-candidate` replay, Linux build, AppImage, manual tests | Not executed |

Test fixes after the migration. The eight failures were outdated tests, not production defects:
- `sdk_patch_guards_tests` checks the active stack: patches the SDK absorbed or rewrote (0060, 0086, 0088, 0089, 0091, 0093,
  0105, 0106, 0109, 0111, 0112, 0146) must stay out of it, and the pinned patched source must hold their behavior. The
  remaining patch checks follow the v0.13 diffs (0087, 0090, 0095, 0096, 0103, 0104, 0107, 0108).
- `cursor_hider_tests`, `keyboard_tests`, `launcher_assets_tests` and `relaunch_tests` follow the event-listener window host,
  `shared_pads`, the UI-owned launcher images and `AttachSessionLog`.
- `lote4_diagnostics_tests` defines its own fingerprint; `lote5_cpu_runtime_tests` and `lote7_display_rendering_timing_tests`
  follow the interrupt lock of 0132 and the moved SDK sources.
- `sdk_workspace_tests` selects Git Bash explicitly and never the WSL launcher.

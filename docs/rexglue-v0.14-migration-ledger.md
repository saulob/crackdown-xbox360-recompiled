# ReXGlue SDK v0.13.0 -> v0.14.0 Migration Ledger

- **Previous baseline**: ReXGlue `v0.13.0` (`c6a2915b67f2d62103a896cb5f8ff17c50dd185e`), stack `patches/rexglue-sdk-v0.13`
- **Target baseline**: ReXGlue `v0.14.0` (`54dc932a01b044847f022810a6abbb9d4f8ca4d4`, 84 upstream commits, `v0.13.1`
  included), stack `patches/rexglue-sdk-v0.14`
- **Release downloads**: `rexglue-sdk-0.14.0-win-amd64.zip` SHA-256
  `43E047A2947943CAC130EB1659805BA66AD61273CF6124B10C9B3B130C3E2629`, `rexglue-sdk-0.14.0-linux-amd64.zip` SHA-256
  `C4F7B96A4BCAC0694C6DCCE1C7023AD9252B609C93E438F0C637D8353BBD0D48`; both match the digests GitHub publishes for the
  release. Every runtime file hash in `baseline.env` comes from these two archives.
- **Original inventory**: `146` patches (`125` Windows, `111` Linux)
- **Final inventory**: `151` patches (`145` Windows, `115` Linux), 0186 to 0190 included (see Patches added during and
  after the migration)
- **Selector**: `patches/rexglue-sdk-stack.env` names `rexglue-sdk-v0.14`. `patches/rexglue-sdk-v0.13`, `patches/rexglue-sdk-v0.12`
  and `patches/rexglue-sdk` (v0.10.0) stay in the tree, inactive, as references and rollback stacks.

`v0.13.1` (`0834472`) adds three commits over `v0.13.0`: the macOS MoltenVK library (8dc2274), a CI dispatch trigger and a
ccache update. None of them touches a file Crackdown builds or a patched line.

## Classification summary

| Classification | Count |
| :--- | ---: |
| Fully absorbed | 1 |
| Partially absorbed | 2 |
| Still required without changes | 131 |
| Still required with adaptation | 11 |
| Obsolete with evidence | 1 |
| **Total** | **146** |

"Without changes" means the added and removed lines of the patch are identical to the v0.13 patch: only the hunk positions,
the surrounding context or the file a hunk lives in moved. Each series was rebuilt commit by commit on the pinned tag, the
Windows series first, the Linux series from the same resolved commits plus the Linux-only patches. Both exported series
apply with `git apply --check --whitespace=error` to a pristine `v0.14.0` checkout, and the trees they give are identical to
the resolved branches. 0164 and 0165 patch submodules whose pins did not change, and are copied unchanged.

## Method

1. The v0.13 series was replayed on `v0.14.0` one patch per commit. A conflict was resolved against the upstream commit that
   caused it, read in full. A similar upstream commit was taken as equivalent only after its behavior was compared.
2. Interface versions were checked across the series (`REX_DECLARE_INTERFACE`): a patched interface differs from stock
   v0.14.0 and from the patched v0.13 install.
3. The GPU patches were compared hunk by hunk with the upstream GPU commits (469b8c8, c7a1a0a, 5888ccf, 551f550, 5065919,
   c760562, f504ff6, 6734827). That review found the 0118 SPIR-V hunk using `fetch_constant_word_1`, which 5888ccf removed.
4. Codegen was rerun for Base and TU6 with the codegen tool built from this series.

## Per-patch decisions

| v0.13 patch | Platform | Classification | v0.14 replacement | Upstream evidence and notes |
| :--- | :--- | :--- | :--- | :--- |
| `0001-xam-tile-to-texture.patch` | shared | Still required without changes | `0001-xam-tile-to-texture.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0003-physical-release-order.patch` | shared | Still required with adaptation | `0003-physical-release-order.patch` | 971e765 releases, decommits and protects a physical range under one lock; inside it the patch keeps its order: callbacks, then the view (`ReleaseLocked`), then `ObservePhysicalHeap`, then the parent heap |
| `0004-excluded-audio-channels.patch` | shared | Still required without changes | `0004-excluded-audio-channels.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0005-vpkd3d128-in-place-source.patch` | shared | Still required without changes | `0005-vpkd3d128-in-place-source.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0006-d3d12-occlusion-query-results.windows.patch` | windows | Still required without changes | `0006-d3d12-occlusion-query-results.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0007-xma-context-sync-fixes.patch` | shared | Still required without changes | `0007-xma-context-sync-fixes.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0010-d3d12-adapter-preference.windows.patch` | windows | Still required without changes | `0010-d3d12-adapter-preference.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0011-vulkan-device-preference.patch` | shared | Still required without changes | `0011-vulkan-device-preference.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0012-msaa-2x-host-log.patch` | shared | Still required without changes | `0012-msaa-2x-host-log.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0016-perf-counter-batching.patch` | shared | Still required without changes | `0016-perf-counter-batching.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0017-vblank-thread-sleep-until-due.patch` | shared | Still required without changes | `0017-vblank-thread-sleep-until-due.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0018-vblank-thread-priority.windows.patch` | windows | Still required without changes | `0018-vblank-thread-priority.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0019-command-processor-waits.patch` | shared | Still required without changes | `0019-command-processor-waits.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0020-wait-reg-mem-vblank-wake.patch` | shared | Still required without changes | `0020-wait-reg-mem-vblank-wake.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0023-ui-repaint-with-guest-frames.patch` | shared | Still required without changes | `0023-ui-repaint-with-guest-frames.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0024-gpu-register-write-bulk-path.patch` | shared | Still required without changes | `0024-gpu-register-write-bulk-path.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0025-gpu-draw-path.patch` | shared | Still required without changes | `0025-gpu-draw-path.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0026-critical-section-idle-spin.patch` | shared | Still required without changes | `0026-critical-section-idle-spin.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0027-linux-command-thread-wait.linux.patch` | linux | Still required without changes | `0027-linux-command-thread-wait.linux.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0030-render-target-transfer-performance.patch` | shared | Still required without changes | `0030-render-target-transfer-performance.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0031-render-target-stencil-regions.patch` | shared | Still required without changes | `0031-render-target-stencil-regions.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0032-edram-dump-dirty-tiles.patch` | shared | Still required without changes | `0032-edram-dump-dirty-tiles.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0033-guest-fence-wake.patch` | shared | Still required without changes | `0033-guest-fence-wake.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0034-d3d12-submissions.windows.patch` | windows | Still required without changes | `0034-d3d12-submissions.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0035-d3d12-render-target-transfers.windows.patch` | windows | Still required without changes | `0035-d3d12-render-target-transfers.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0036-d3d12-stencil-regions.windows.patch` | windows | Still required without changes | `0036-d3d12-stencil-regions.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0037-d3d12-edram-dump-dirty-tiles.windows.patch` | windows | Still required without changes | `0037-d3d12-edram-dump-dirty-tiles.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0038-vulkan-submissions-and-occlusion.linux.patch` | linux | Still required without changes | `0038-vulkan-submissions-and-occlusion.patch` | No upstream change to the patched lines; now common, the Windows Vulkan backend builds the same sources |
| `0039-vulkan-render-target-transfers.linux.patch` | linux | Still required without changes | `0039-vulkan-render-target-transfers.patch` | No upstream change to the patched lines; now common, the Windows Vulkan backend builds the same sources |
| `0040-vulkan-edram-dump-dirty-tiles.linux.patch` | linux | Still required without changes | `0040-vulkan-edram-dump-dirty-tiles.patch` | No upstream change to the patched lines; now common, the Windows Vulkan backend builds the same sources |
| `0041-resolve-copy-into-textures.patch` | shared | Still required without changes | `0041-resolve-copy-into-textures.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0042-d3d12-resolve-copy-into-textures.windows.patch` | windows | Still required without changes | `0042-d3d12-resolve-copy-into-textures.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0043-vulkan-resolve-copy-into-textures.linux.patch` | linux | Still required without changes | `0043-vulkan-resolve-copy-into-textures.patch` | No upstream change to the patched lines; now common, the Windows Vulkan backend builds the same sources |
| `0044-resolve-deferred-writeback.patch` | shared | Still required without changes | `0044-resolve-deferred-writeback.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0045-d3d12-resolve-deferred-writeback.windows.patch` | windows | Still required without changes | `0045-d3d12-resolve-deferred-writeback.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0046-vulkan-resolve-deferred-writeback.linux.patch` | linux | Still required without changes | `0046-vulkan-resolve-deferred-writeback.patch` | No upstream change to the patched lines; now common, the Windows Vulkan backend builds the same sources |
| `0047-internal-render-scale.patch` | shared | Still required with adaptation | `0047-internal-render-scale.patch` | 469b8c8 keeps negative window offsets as signed `i32`; the quarter scale now floors the start and rounds the end up on signed values, and the integer path multiplies the signed offset |
| `0048-d3d12-internal-render-scale.windows.patch` | windows | Still required without changes | `0048-d3d12-internal-render-scale.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0049-vulkan-internal-render-scale.linux.patch` | linux | Still required without changes | `0049-vulkan-internal-render-scale.patch` | No upstream change to the patched lines; now common, the Windows Vulkan backend builds the same sources |
| `0050-xma-context-loop-layout-acquire-loads.patch` | shared | Still required without changes | `0050-xma-context-loop-layout-acquire-loads.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0051-audio-callback-pacing.patch` | shared | Still required without changes | `0051-audio-callback-pacing.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0052-vrsqrtefp-bit-exact-estimate.patch` | shared | Still required without changes | `0052-vrsqrtefp-bit-exact-estimate.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0053-vulkan-occlusion-query-results.linux.patch` | linux | Still required without changes | `0053-vulkan-occlusion-query-results.patch` | No upstream change to the patched lines; now common, the Windows Vulkan backend builds the same sources |
| `0054-input-mnk-keystrokes-from-keybinds.patch` | shared | Still required without changes | `0054-input-mnk-keystrokes-from-keybinds.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0055-input-mnk-mouse-look-speed.patch` | shared | Still required without changes | `0055-input-mnk-mouse-look-speed.patch` | Only its include block met 6899cb1's includes; both include lists are kept |
| `0056-readback-resolve-max-bytes.patch` | shared | Still required without changes | `0056-readback-resolve-max-bytes.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0057-d3d12-readback-resolve-max-bytes.windows.patch` | windows | Still required without changes | `0057-d3d12-readback-resolve-max-bytes.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0058-vulkan-readback-resolve-max-bytes.linux.patch` | linux | Still required without changes | `0058-vulkan-readback-resolve-max-bytes.patch` | No upstream change to the patched lines; now common, the Windows Vulkan backend builds the same sources |
| `0059-save-recovery-lazy-zero-page.patch` | shared | Still required without changes | `0059-save-recovery-lazy-zero-page.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0062-resolve-sample-select-log-once.patch` | shared | Still required without changes | `0062-resolve-sample-select-log-once.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0063-guest-fault-region-diagnostic.patch` | shared | Still required without changes | `0063-guest-fault-region-diagnostic.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0065-guest-recovery-refuses-stack-faults.patch` | shared | Still required without changes | `0065-guest-recovery-refuses-stack-faults.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0066-quiet-expected-file-probe-misses.patch` | shared | Still required with adaptation | `0066-quiet-expected-file-probe-misses.patch` | Only its include block met 2654541's includes; both include lists are kept. v0.14 reports a missing folder or mount as `OBJECT_PATH_NOT_FOUND`, so that status is an expected miss too, a directory create that finds the directory is quiet, a path to no mount logs at debug, and other failed creates log once per operation, status and path |
| `0067-sdl-video-failure-guidance.linux.patch` | linux | Still required without changes | `0067-sdl-video-failure-guidance.linux.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0069-command-processor-progress-wake.patch` | shared | Still required without changes | `0069-command-processor-progress-wake.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0070-vfs-host-lookup-work.patch` | shared | Still required without changes | `0070-vfs-host-lookup-work.patch` | 2654541 moved the host lookup from `host_provider.cpp` to `host_layer.cpp`; the same lines now patch `HostLayer::Stat` |
| `0073-d3d12-occlusion-query-index-reuse.windows.patch` | windows | Still required without changes | `0073-d3d12-occlusion-query-index-reuse.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0078-gpu-shared-memory-lock-free-validity.patch` | shared | Still required without changes | `0078-gpu-shared-memory-lock-free-validity.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0079-gpu-side-effect-free-register-ranges.patch` | shared | Still required without changes | `0079-gpu-side-effect-free-register-ranges.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0080-gpu-draw-state-memo.patch` | shared | Still required without changes | `0080-gpu-draw-state-memo.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0081-d3d12-async-submission.windows.patch` | windows | Still required without changes | `0081-d3d12-async-submission.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0082-d3d12-draw-state-memo.windows.patch` | windows | Still required without changes | `0082-d3d12-draw-state-memo.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0083-d3d12-host-threads-avoid-cpu0.windows.patch` | windows | Still required without changes | `0083-d3d12-host-threads-avoid-cpu0.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0084-imgui-mouse-cursors.patch` | shared | Still required without changes | `0084-imgui-mouse-cursors.patch` | No upstream change to the patched lines; rebased onto the new context |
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
| `0108-heap-release-failure-address.patch` | shared | Still required without changes | `0108-heap-release-failure-address.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0110-host-fp-exception-mask.patch` | shared | Still required without changes | `0110-host-fp-exception-mask.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0113-gpu-device-loss-monitor.patch` | shared | Still required without changes | `0113-gpu-device-loss-monitor.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0115-d3d12-device-lost-and-dred.windows.patch` | windows | Still required without changes | `0115-d3d12-device-lost-and-dred.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0116-d3d12-vertex-fetch-and-3d-wrapper-safety.windows.patch` | windows | Partially absorbed | `0116-d3d12-vertex-fetch-and-3d-wrapper-safety.windows.patch` | c7a1a0a reads 0 for every DXBC vertex fetch word outside the fetch buffer, which covers the size-0 clamp, so the `dxbc_translator_fetch.cpp` hunk is dropped; the empty fetch backing and the 3D-as-2D wrapper stay |
| `0117-vulkan-vram-fallback-and-device-fault.patch` | shared | Still required without changes | `0117-vulkan-vram-fallback-and-device-fault.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0118-vulkan-device-lost-and-crash-guards.patch` | shared | Partially absorbed | `0118-vulkan-device-lost-and-crash-guards.patch` | 5888ccf does the same for SPIR-V and removes `fetch_constant_word_1`, which the `spirv_translator_fetch.cpp` hunk used, so that hunk is dropped; device lost, fault info, fence waits, the empty fetch backing and the 3D-as-2D wrapper stay |
| `0119-sdl-audio-return-credit-on-failed-write.patch` | shared | Still required without changes | `0119-sdl-audio-return-credit-on-failed-write.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0120-audio-sdl-device-sample-frames.patch` | shared | Still required without changes | `0120-audio-sdl-device-sample-frames.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0121-audio-thread-priority.patch` | shared | Still required without changes | `0121-audio-thread-priority.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0122-audio-unregister-and-shutdown-hardening.patch` | shared | Still required without changes | `0122-audio-unregister-and-shutdown-hardening.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0123-xma-stream-packet-continuity.patch` | shared | Still required without changes | `0123-xma-stream-packet-continuity.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0125-mmio-write-fault-callback-first.patch` | shared | Still required without changes | `0125-mmio-write-fault-callback-first.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0126-write-watch-fault-poll-for-global-lock.patch` | shared | Still required without changes | `0126-write-watch-fault-poll-for-global-lock.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0127-command-processor-wait-reg-mem-shutdown.patch` | shared | Still required without changes | `0127-command-processor-wait-reg-mem-shutdown.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0128-posix-private-guest-memory-unlink.linux.patch` | linux | Still required without changes | `0128-posix-private-guest-memory-unlink.linux.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0132-guest-interrupt-lock-thread-state.patch` | shared | Still required without changes | `0132-guest-interrupt-lock-thread-state.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0133-d3d12-index-buffer-view-memo.windows.patch` | windows | Still required without changes | `0133-d3d12-index-buffer-view-memo.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0134-d3d12-per-draw-vertex-buffer-residency.windows.patch` | windows | Still required without changes | `0134-d3d12-per-draw-vertex-buffer-residency.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0135-gpu-streamed-dynamic-pages.patch` | shared | Still required without changes | `0135-gpu-streamed-dynamic-pages.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0136-d3d12-streamed-dynamic-pages.windows.patch` | windows | Still required without changes | `0136-d3d12-streamed-dynamic-pages.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0137-vulkan-per-draw-vertex-buffer-residency.linux.patch` | linux | Still required without changes | `0137-vulkan-per-draw-vertex-buffer-residency.patch` | No upstream change to the patched lines; now common, the Windows Vulkan backend builds the same sources |
| `0138-vulkan-streamed-dynamic-pages.linux.patch` | linux | Still required without changes | `0138-vulkan-streamed-dynamic-pages.patch` | No upstream change to the patched lines; now common, the Windows Vulkan backend builds the same sources |
| `0139-vulkan-unchanged-constant-writes.linux.patch` | linux | Still required without changes | `0139-vulkan-unchanged-constant-writes.patch` | No upstream change to the patched lines; now common, the Windows Vulkan backend builds the same sources |
| `0140-vulkan-float-constant-runs.linux.patch` | linux | Still required without changes | `0140-vulkan-float-constant-runs.patch` | No upstream change to the patched lines; now common, the Windows Vulkan backend builds the same sources |
| `0141-vulkan-index-buffer-binding-memo.linux.patch` | linux | Still required without changes | `0141-vulkan-index-buffer-binding-memo.patch` | No upstream change to the patched lines; now common, the Windows Vulkan backend builds the same sources |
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
| `0155-vulkan-draw-state-memo.linux.patch` | linux | Still required without changes | `0155-vulkan-draw-state-memo.patch` | No upstream change to the patched lines; now common, the Windows Vulkan backend builds the same sources |
| `0156-settings-legacy-aliases.patch` | shared | Still required without changes | `0156-settings-legacy-aliases.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0157-d3d12-settings-legacy-aliases.windows.patch` | windows | Still required without changes | `0157-d3d12-settings-legacy-aliases.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0158-hid-mouse-lock-suspend.patch` | shared | Still required with adaptation | `0158-hid-mouse-lock-suspend.patch` | Stock `IInputSystem` is version 9 in v0.14 (c2ffbd0, 6899cb1); the patched interface moves to 10 |
| `0159-hid-pad-focus-gate.patch` | shared | Fully absorbed | none | c2ffbd0 adds `hid.background_input` (off by default): every pad reads neutral while the window is not focused, at the input system. The title layer pins it off in `src/crackdown_app.h` |
| `0160-ui-export-image-decode.patch` | shared | Still required without changes | `0160-ui-export-image-decode.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0161-filesystem-open-xex-title-xdbf.patch` | shared | Still required with adaptation | `0161-filesystem-open-xex-title-xdbf.patch` | Stock `IFileSystemFactory` is version 3 in v0.14 (9b56251, disc images and packages as the game); the patched interface moves to 4 |
| `0162-ui-window-state-getters.patch` | shared | Still required with adaptation | `0162-ui-window-state-getters.patch` | Stock `IUISystem` is version 6 in v0.14 (dcfd30d, `ApplyWindowSize`); the patched interface moves to 7 |
| `0163-host-provider-reserved-device-names.patch` | shared | Still required with adaptation | `0163-host-provider-reserved-device-names.patch` | 2654541 replaced `HostProvider` with `HostLayer`; the reserved device name checks moved to `host_layer.cpp`, and `IsHostName`/`IsReservedDeviceName` are declared in `host_layer.h` for the unit test |
| `0164-sdl3-skip-elf-linker-options-for-msvc-targets.windows.patch` | windows | Still required without changes | `0164-sdl3-skip-elf-linker-options-for-msvc-targets.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0165-glslang-find-python3.windows.patch` | windows | Still required without changes | `0165-glslang-find-python3.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0166-xam-content-create-opens-undeletable-content.patch` | shared | Still required without changes | `0166-xam-content-create-opens-undeletable-content.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0167-content-delete-logs-refusal-reason.patch` | shared | Still required without changes | `0167-content-delete-logs-refusal-reason.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0168-ui-serve-posts-dispatches-window-events.patch` | shared | Still required without changes | `0168-ui-serve-posts-dispatches-window-events.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0169-nt-file-io-writes-status-block-on-error.patch` | shared | Still required without changes | `0169-nt-file-io-writes-status-block-on-error.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0170-sdl3-input-pump-does-not-wait-for-ui-thread.patch` | shared | Still required without changes | `0170-sdl3-input-pump-does-not-wait-for-ui-thread.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0171-present-thread-redraws-overlays-without-title-frames.patch` | shared | Still required without changes | `0171-present-thread-redraws-overlays-without-title-frames.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0172-content-and-file-request-diagnostics.patch` | shared | Still required with adaptation | `0172-content-and-file-request-diagnostics.patch` | 05e0dbd completes a pending request in `if (pending)`; the patch keeps that condition and adds its `LogFileRequest` calls, which now log failed requests only, once per request, status and path |
| `0173-nt-file-io-reports-pending-on-async-handles.patch` | shared | Still required with adaptation | `0173-nt-file-io-reports-pending-on-async-handles.patch` | 05e0dbd makes every STFS request pending and, elsewhere, only an unbuffered success; the patch makes every successful asynchronous request pending, as v0.10.0 did, and keeps the STFS rule |
| `0174-single-sample-surfaces.patch` | shared | Still required without changes | `0174-single-sample-surfaces.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0175-d3d12-single-sample-surfaces.windows.patch` | windows | Still required without changes | `0175-d3d12-single-sample-surfaces.windows.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0176-vulkan-single-sample-surfaces.windows.patch` | windows | Obsolete with evidence | none | Windows now applies 0049, so the common 0177 form (`IsHostSingleSample() || AreHostRenderTargetsReduced()`) replaces this copy |
| `0177-vulkan-single-sample-surfaces.linux.patch` | linux | Still required without changes | `0177-vulkan-single-sample-surfaces.patch` | No upstream change to the patched lines; now common, the Windows Vulkan backend builds the same sources |
| `0178-ui-no-sdk-developer-overlays.patch` | shared | Still required without changes | `0178-ui-no-sdk-developer-overlays.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0179-input-mnk-wheel-pulses-and-keyboard-layer.patch` | shared | Still required with adaptation | `0179-input-mnk-wheel-pulses-and-keyboard-layer.patch` | 6899cb1 lets a modifier key alone be a binding (`ChordFires`, `plain_modifiers_`); the keyboard layer and the latched presses use `ChordFires` and skip claimed chords; interface 10 to 11 on top of 0158 |
| `0180-ui-achievement-toast-heading.patch` | shared | Still required without changes | `0180-ui-achievement-toast-heading.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0181-ui-vector-font-and-framebuffer-scale.patch` | shared | Still required with adaptation | `0181-ui-vector-font-and-framebuffer-scale.patch` | No upstream change to the patched lines; the release ships its fonts, so Liberation Sans from `fonts` follows the system fonts and a bundled Noto Sans CJK subset replaces the Windows-only MS Gothic merge |
| `0182-native-ui-hd-telemetry.patch` | shared | Still required without changes | `0182-native-ui-hd-telemetry.patch` | No upstream change to the patched lines; rebased onto the new context |
| `0183-xam-wsa-wait-all-maps-to-wait-type.patch` | shared | Still required without changes | `0183-xam-wsa-wait-all-maps-to-wait-type.patch` | No upstream change to the patched lines; rebased onto the new context |

## Patches added during the migration

| Patch | Platform | Purpose |
| :--- | :--- | :--- |
| `0184-stfs-create-device-keeps-project-cache-mount.patch` | shared | dd8edce implements `StfsCreateDevice`: it mounts a memory device at the device name and refuses the call with `OBJECT_NAME_COLLISION` when the name is already mounted. Crackdown mounts `\Device\cache0` on a host folder (`user_data\4D5307DC\cache`, `src/cache_device.cpp`) before the title runs, so the title's cache device would fail. A host folder mount at the device name now serves as the device, and the format that a zero descriptor asks for keeps its files. Memory devices behave as upstream. A unit test covers it; no class layout or interface version changes |
| `0185-filesystem-open-checks-the-nodes-own-parent.patch` | shared | `FileSystem::OpenFrom` asked the folder of the requested path whether the resolved node had vanished. For a link to a file of another mount that folder belongs to another provider, so `HasChildVanished` read the node's backing path through the wrong layers, dropped the backings of a node the other mount still serves and answered not found while `Stat` succeeded (and indexed a layer the folder's provider may not have). The node's own parent makes the check. Found when `crackdown_localization_runtime_tests` linked for the first time on v0.14: the Brazilian Portuguese and Free-For-All links read English. |
| `0186-command-processor-wait-cancellation.patch` | shared | `CommandProcessor::Shutdown` clears `worker_running_` and a `WAIT_REG_MEM` still waiting for the guest returns false so the worker can end; the primary ring, indirect buffer and packet loops reported that as a failed packet and asserted. The abandoned wait now marks the packet cancelled and logs what it polled, the loops classify the outcome and log a cancellation as information without the assert, and no later packet runs; a failure keeps the error and the assert. One worker-thread flag is added to the class; no packet result or interface version changes |

## Patches added after the migration

| Patch | Platform | Purpose |
| :--- | :--- | :--- |
| `0187-gpu-pipeline-wait-and-performance-summary.patch` | shared | Lote 20. `gpu.xenos.async_shader_wait_ms` (default 0, the upstream behaviour) gives each frame a total budget to wait for pipelines still being created before it skips the draws that need them; the Vulkan creation threads signal a condition variable the wait uses. `gpu.xenos.performance_summary` (default off) logs, every 10 seconds, frame times, blocked time per side, draws, resolves, submissions, pipeline waits split into drawn, timed out, skipped without budget and failed, device local memory and the most used render targets and resolves. The limit is `FRAME LIMIT` when the frame time sits on a whole number of guest vertical blanks (`XenosGraphicsDriverBase::GetVblankIntervalMs`) while the guest holds the command processor for a tenth of it; the first draw is a share of each frame's own draws and p99 never exceeds the longest frame. Adds `pipeline_creation.h` and `performance_summary.h` and members and one virtual to the base `CommandProcessor`, which each backend module links statically; no public header or interface version changes. Adapted from Marvel: Ultimate Alliance 0048, 0130 and 0170 |
| `0188-d3d12-pipeline-wait-loader-threads-and-video-memory.windows.patch` | windows | Lote 20. D3D12 side of 0187: `IssueDraw` uses the wait budget, and the creation threads signal when a pipeline is done. The stored pipeline loader no longer starts one creation and one translation thread per logical processor less one: both follow `pipeline_creation_threads`, which the title caps by the host's memory, as the Vulkan loader already did. The summary's fence and submission thread waits, submission count and `IDXGIAdapter3::QueryVideoMemoryInfo` local usage and budget |
| `0189-gpu-readback-eviction-fence.patch` | shared | Over 256 entries, `EvictOldReadbackBuffers` released readback buffers whose copy the GPU had not run. The eviction moves to `readback_eviction.h`; Vulkan hands the handles to `destroy_buffers_` and `destroy_memory_`. Both eviction declarations lose `const`; no class layout or public header changes |
| `0190-d3d12-readback-eviction-fence.windows.patch` | windows | D3D12 side of 0189: the resources go to `resources_for_deletion_`, released when the submission completes |

## API and ABI

### Interface versions

| Interface | v0.13 patched install | v0.14.0 stock | v0.14 patched | Changed by |
| :--- | ---: | ---: | ---: | :--- |
| `IInputSystem` | 10 | 9 | 11 | upstream to 9 (c2ffbd0, 6899cb1); 0158 to 10; 0179 to 11 |
| `IUISystem` | 6 | 6 | 7 | upstream to 6 (dcfd30d); 0162 to 7 |
| `IFileSystemFactory` | 3 | 3 | 4 | upstream to 3 (9b56251); 0161 to 4 |
| `IObjectTable` | 5 | 6 | 6 | upstream (8585745); no patch changes it |

The other 18 interfaces keep their versions. `IObjectTable` is 6 in stock v0.14.0 and in the patched tree: no patch
touches `object_table.h` or its implementation, so the layout is the stock one and the number is deliberately left alone.
The other three patched numbers differ from stock v0.14.0 and from the v0.13 patched install, so a module of either kind
is refused by the handshake through them. As before, the exact SDK version check in
`cmake/rexglue_pregenerated.cmake` and `tests/CMakeLists.txt`, the install check against `baseline.env`, the runtime stamp
and the DLL comparison in `build.ps1` keep a v0.13 binary away from a v0.14 build. No compatibility wrapper was added. No
Crackdown class implements one of the changed interfaces.

### Other v0.14 changes that reach Crackdown

| Change | Upstream | Crackdown impact |
| :--- | :--- | :--- |
| `MountEntry` grew from 5 to 8 fields (`provider`, `vfs_overlays`, `vfs_write_overlay`) | b674adc, b9b8aac, 9bbd10c | `src/cache_device.cpp` and `tests/cache_device_tests.cpp` set the fields by name. Every other mount already did. |
| Layered mounts (`HostLayer`, `MemoryLayer`, `ProviderLayer`), `ConfigureStandardMounts`, `StandardMounts`, VFS overlays and the write overlay | 2654541, 9b56251, b674adc, 9549bb3, b9b8aac, 9bbd10c | The game, update, DLC and save mounts come from the SDK as before. Crackdown keeps its own host mounts for the cache, the fonts, the Brazilian Portuguese text and the Online wording; game media is never written. Overlays are kept for later use. |
| Longest matching link and mount win | 4b75f4e | Crackdown links single files under the game and update devices, and links a whole language folder only when no file links are installed. No two of its links nest, so every path resolves as before. |
| `LockMount`/`UnlockMount` | 9549bb3 | Not used. |
| Memory mounts for `Harddisk0\Partition0`, `Cache0` and `Cache1` | 6ee998d | Separate from `\Device\cache0`; no effect. |
| `StfsCreateDevice` and `StfsControlDevice` | dd8edce | 0184. |
| STFS (content) reads and writes return pending | 05e0dbd | Composed with 0172 and 0173. Saves and DLC are on STFS-flagged content mounts. |
| Every file error returns a failure status | 5db99ad | 0066 applies, and now also treats the folder and mount statuses v0.14 returns as expected misses. |
| Critical section and auto-reset event handoff to the queued waiter | 8585745 | Kernel internal; composes with 0026 (the idle spin takes a section only when it is free). |
| `hid.background_input` | c2ffbd0 | Replaces 0159; pinned off at the title layer. |
| A modifier key alone as a binding | 6899cb1 | Composed with 0179. The binding editor's own rules are unchanged. |
| `ApplyWindowSize`, the window size applied in every window state, a monitor's usable area | dcfd30d, af8de62, d830505 | Crackdown places its window itself, and its placement already restores a maximized window first. Upstream now applies a size chosen during fullscreen when fullscreen ends; this is on the manual test list. |
| Standard exit codes, tool actions | d624a31, 67f0ce9, e7d7a6f | Not consumed: Crackdown has its own instance lock (`online_instance.lock`), and `codegen.ps1` treats any nonzero exit as failure. |
| Clang 22 or newer on Windows | bbc23cc | `tools/build-common.ps1` now refuses an older Clang with a clear message. The installed Visual Studio Clang is 22.1.3. |
| Medium code model on Linux x86-64 (`rexglue_uses_lld` path) | 92a734b | Applied by the SDK's target functions; Crackdown sets no code model of its own. |
| Interface lookups stop on a name found at another version | b4c8217 | A mismatched module now fails loudly; the exact version checks above keep it from happening. |

## Settings

No setting is retired or renamed in v0.14. `hid.pad_focus_gate` (0159) is gone. Crackdown never wrote it to a user file:
the title layer set it, and now sets `hid.background_input` to `false` instead.

### Shader caches and the portable layout

The cache root and the portable layout (`user_data` beside the executable) are unchanged, and no cache file is moved,
renamed or deleted. Upstream bumps the DXBC modification version and the D3D12 pipeline description version
(`0x20261207`) and the SPIR-V modification version (14), so stored pipelines are rebuilt once on the first v0.14 run. The
stored shader header format is unchanged.

## Codegen and generated code

| Stack | Codegen patches | Identity |
| :--- | :--- | :--- |
| `rexglue-sdk-v0.14` (active) | 0052, 0095, 0132 | `patched-6cd1a4661350` |
| `rexglue-sdk-v0.13` | 0052, 0095, 0132 | `patched-8a975739863b` |

Base and TU6 were regenerated with `tools\codegen.ps1` and `tools\codegen-tu6.ps1` using the codegen tool built from this
series: Base 362 files unchanged and 0 written, TU6 378 unchanged and 0 written. The generated code is byte-identical to the
v0.13 output, so the XEX identities, function inventories, mappings and hooks are unchanged. Codegen wrote
`sdk_version = "0.14.0"` into both manifests.

## Runtime fingerprints

| Configuration | v0.14 patched fingerprint (computed) | v0.13 patched fingerprint |
| :--- | :--- | :--- |
| Debug | `A052B4630D5F` | `EF40E0C27A27` |
| RelWithDebInfo | `914DF3F78781` | `74F5F4BF0097` |
| Release | `282BBD070950` | `B010FF052FDC` |

These are computed from the stack, the baseline and the toolchain; the same computation gives the installed v0.13 value
`74F5F4BF0097`. No v0.14 runtime is built yet: the first `tools\build.ps1` builds it.

## Windows and Linux

- Both series apply to a pristine `v0.14.0` checkout: Windows 127 patches, Linux 113.
- The Linux scripts read the selector and `baseline.env`; no version is hardcoded in them.
- Windows needs Clang 22 or newer (bbc23cc). Linux keeps `clang++-20`, Ubuntu 20.04, the glibc 2.31 floor,
  `-march=x86-64-v2` and the AppImage packaging.

## Rollback to v0.13.0

`patches/rexglue-sdk-v0.13` is untouched and inactive. A rollback moves these together:

1. Set `ACTIVE_SDK_STACK=rexglue-sdk-v0.13` in `patches/rexglue-sdk-stack.env`.
2. Revert the application changes of this migration: `hid.background_input` back to `hid.pad_focus_gate` in
   `src/crackdown_app.h` and its test, and the Clang 22 check in `tools/build-common.ps1` (optional).
3. Move `tools\rexglue\win-amd64` aside and rename `tools\rexglue\win-amd64-0.13.0`, which `codegen.ps1` moved aside, back
   to `win-amd64`, or let `codegen.ps1` extract the v0.13 release.
4. Run `.\tools\codegen.ps1` and `.\tools\codegen-tu6.ps1`; the v0.13 identity is `patched-8a975739863b`.
5. Run `.\tools\build.ps1`; the v0.13 fingerprint `74F5F4BF0097` (RelWithDebInfo) is built or reused.

Player data, saves, profiles, DLC, settings and shader caches are never part of a rollback. A pipeline cache that v0.14
rebuilt is rebuilt once more by v0.13.

## Validation results

Headless only. Nothing that opens a window, plays audio or launches the game was run, and no full build was run.

| Check | Result |
| :--- | :--- |
| Both series apply to pristine `v0.14.0`, trees identical to the resolved branches | Passed |
| `rexglue-active-candidate` (`tools\test.ps1 -Group patches`): strict replay of both series on the pinned commit with the patched submodules staged, final tree checks, ledger counts, runtime fingerprint inputs | Passed |
| Base and TU6 codegen with the v0.14 codegen tool | Passed: 0 written, generated code unchanged |
| The 154 Crackdown translation units against the patched v0.14 headers, production warning flags (`-fsyntax-only`) | Passed, 0 diagnostics |
| `lote17_5_migration_ledger_tests` (v0.13 and v0.14 ledgers) | Passed, 6270 checks |
| `pure` group (`tools\test.ps1`), 125 targets | Passed, 0 compiler warnings |
| Worker unit tests (`node --test`) | 503 passed |
| `tools\test.ps1 -Group all` on the built v0.14 runtime (2026-12-12) | 169 passed, 0 failed, 2 skipped (Linux-only TLS client; real-window shutdown test) |
| `runtime` group on the RelWithDebInfo runtime (2026-12-12) | 23 passed, 0 failed, 1 manual |
| Linux patched runtime and Release build on Ubuntu 20.04 (glibc 2.31), `tools/test.sh`, both SDK-internal tests (2026-12-12) | Passed; highest glibc symbol needed 2.30 |
| AppImage, manual tests | Not executed |

`PhysicalHeap::Protect` in v0.14 notifies watchers before it validates a writable request, so a rejected writable
`Protect` can fire a write watch once and drop it. A rejected read-only request never does. The early notification only
causes a redundant re-upload; `crackdown_lote1_runtime_tests` checks this contract instead of the v0.12 one.

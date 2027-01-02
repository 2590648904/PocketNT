# GPU resource access fixes for PocketNT 0.6.5

This is the source reference for the successful user retest reported in [upstream issue #1576](https://github.com/everettjf/PocketNT/issues/1576). The five focused code commits are based directly on official v0.6.5. All 1,578 source files from the supplied original archive were verified against upstream commit e030b4b3ea4328b6d4c7272efcda9c33606b5336 before applying changes.

## User retest result

The user reports that **Scawy Game** and **PUKEY GODDESS SHOT TRICK** both become normally playable with the combined modified 0.6.5 APK. The problems reported across these two games on stock 0.6.5 included rendering corruption, black or white screens and inability to interact. The report does not assign every individual symptom to each title.

The retest was performed by the user after receiving the compiled package. The five fixes were enabled together. There is no isolated attribution to one change, fresh GPU-fault count, instrumented frame-time measurement, or measured FPS claim. The tested game build IDs, play duration and complete scene coverage were not supplied.

## Device and reproduction context

- OnePlus Ace 5 Ultra (一加 Ace 5 至尊版), model PLC110, 16 GB RAM.
- MediaTek MT6991 and Mali-G925-Immortalis MC12.
- Android 15, API 35, build PLC110_15.0.2.501(CN01). Device model, SoC, OS and build were read again while preparing this report.
- Windows 26H2 zh was recorded in the original issue.
- The original issue records the earlier system-driver failure and the PanVK comparison, which produced a correct picture with poor speed. Exact driver versions were not captured again for this user retest.
- A fresh driver dump, resolution/window mode and graphics-setting inventory were not captured for the latest successful user retest. The patch does not change settings, driver selection, game content or render resolution.
- PUKEY GODDESS SHOT TRICK uses WASD for selection and Enter to confirm. Reach the affected in-game scenes. The original issue contains the earlier failure log. Detailed Scawy Game reproduction steps were not supplied.

## Source and review artifacts

- [Detailed function and line map](code-map.md) links every changed production file and each added regression source.
- [Exact changed-line ranges](changed-lines.md) link both original and modified hunks.
- [Complete code patch](fixes.patch) applies to official v0.6.5.
- [Five-commit patch series](fixes.mbox) preserves the focused review units.
- [Changed-file manifest](changed-files.json) has before/after SHA-256 and sizes for all 12 modified files and four added regression sources.
- [Upstream-file manifest](upstream-files.json) records all original source file hashes.
- The GitHub source archive for the final published commit contains the complete modified source tree and these review documents. Every production and regression source file is identical to the local delivery that the user tested. The public archive additionally contains these review documents.

The included docs/modifications/ records preserve the original package-time status. The successful user retest and subsequent publication happened later and are recorded here.

## Focused commits

| Subject | Commit | Dependency |
| --- | --- | --- |
| Preserve advertised core buffer robustness | [781e57c4](https://github.com/2590648904/PocketNT/commit/781e57c4de8091588fd3e198e1946e04cc4432e1) | Official v0.6.5 source interfaces |
| Guard shader resource accesses before executing them | [a3ec8f74](https://github.com/2590648904/PocketNT/commit/a3ec8f74fc2c61ea75ec6331e1f36c4584f810cf) | Official v0.6.5 source interfaces |
| Respect constant buffer windows and zero padding | [dc828a73](https://github.com/2590648904/PocketNT/commit/dc828a7380577b331754868c309be561e02443b4) | Shader declaration-size metadata from the preceding commit |
| Stop frame publication and texture export after GPU wait failure | [75eb186f](https://github.com/2590648904/PocketNT/commit/75eb186fdc33ca0277b9e532d9472d487aeaf422) | Official v0.6.5 source interfaces |
| Reuse retired upload ranges before growing an arena | [092868e0](https://github.com/2590648904/PocketNT/commit/092868e0dc57ad19017bf11fe3a01998bcf22120) | Official v0.6.5 source interfaces |

The core-robustness, GPU-wait and allocator topics can be reviewed separately. The shader metadata must precede the constant-window commit. Only the complete combined tree was compiled for the delivered APK. Individual intermediate commits were not built or device-tested.

## What the code changes

1. Preserve the queried core robustBufferAccess feature. Keep robustBufferAccess2 disabled.
2. Generate control flow before raw/structured memory access, typed-buffer fetch and integer-image operations. Invalid loads produce zero and invalid stores are discarded. Check structured indices before multiplication, coordinates and layers before access, mip levels before querying their sizes, and sample indices before fetch. Existing within(), any_image() and split-view handling remain.
3. Preserve constant-buffer first/count windows end to end. Transmit byte offset and length, cache both, clip to shader declaration, window, resource and arena bounds, and prepare short or unaligned windows by GPU copy and zero fill. Reuse submission-owned staging with write-invalidated snapshots. Ordinary UAV draws retain render-pass reuse. A new padded copy establishes the necessary dependency.
4. Make GPU wait failure observable. Direct readback, frame publication and texture export stop on failed waits. Preserve the existing deferred fence/event notifications on device loss so their waiters can still be woken.
5. Reuse retired larger buckets or ranges in the same Upload or Readback pool before growing an arena. Preserve serial retirement and pool separation. Stop allocation/reuse after failed waits or device loss.

These generic changes apply to resource access and lifetime handling. There are no game-name, executable-path, shader-ID or GPU-model special cases added by this patch, and no quality reduction. Buffer checks cannot correct a descriptor that already exposes an excessive logical view or an independent lifetime error. Hidden counter allocation/consumption behavior is unchanged. The theoretical split-view size of exactly 2^32 texels saturates at UINT32_MAX and can reject its final texel.

## Compilation and validation limits

- Recompiled the affected ARM64 kernel and GPU service plus ARM64, x64 and x86 guest D3D DLLs from the delivered sources. The APK contains arm64-v8a native libraries.
- Java, resources and unaffected components were retained byte-for-byte from the same-version supplied APK. Those components were not rebuilt.
- Production compilation, APK signature/alignment and archive/source/hash consistency checks passed. The complete code patch was applied to a baseline copy and compared byte-for-byte.
- Added regression sources cover shader resource bounds, constant-window packets/cache, same-pool range reuse and GPU waits. None was compiled or executed as a regression in this work.
- No new app/game run, Pixel 10 Pro / Pixel 6 comparison, browser/media regression or full device suite was performed while preparing the source submission. The game result above is the user-reported combined-build retest.
- No fresh GPU trace confirms elimination of GROUP_ERROR_FATAL. The earlier log counted 230 such messages over about 18.8 seconds. It identifies a symptom and does not establish a specific faulting access.
- Software bounds checks and GPU padding add potential query, branch or copy overhead. Performance and memory regression measurements remain open. Stable 60 FPS is unverified.
- The GPU-window padding and complete texture-export session lack runtime regression validation in this work. Existing device-loss recovery outside the narrowly changed paths is retained.

## Delivered package identifiers

These identifiers identify the local package associated with the user retest. The public source archive is generated from the published Git commit and therefore has its own archive hash.

| Artifact | SHA-256 |
| --- | --- |
| Local delivered source ZIP | eed897df1e61884cebd580202d48e735049b4a1461a165cad45c9b5fd7def797 |
| Local delivered APK | 28ae153d9d211fa89e87e87ceab207d64901b051bd28c2d17d6b56d7153a39d9 |
| Complete code patch | 69d22b1354ed8a6c88dc1bf07e1e8f1964718e19dda743ed67f61b4e8815dc75 |

No APK, screenshots, game assets, signing keys, private tools or additional local build scripts are published with this reference. The project retains its original build scripts.

## Applying the reference

For a v0.6.5 checkout, use the complete patch or apply the focused commits in order. The code patch excludes this documentation directory. For another upstream revision, review the changes against the existing implementation before adapting them. Conflict-free application and runtime behavior on current main have not been established.

```sh
git apply --check fixes.patch
git apply fixes.patch
```

The split alternative is git am fixes.mbox, which carries all five commits. Both forms contain the same final code changes. Run the upstream regression and device checks during maintainer review. No test pass beyond the checks explicitly listed above is claimed.

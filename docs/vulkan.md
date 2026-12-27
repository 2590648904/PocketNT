# Vulkan for Windows programs (design & foundation)

Tracked under [issue #132](https://github.com/everettjf/PocketNT/issues/132) (*Games and emulators* for PocketNT 0.3).

## Why a separate ICD bridge

PocketNT already runs Direct3D 11 on Android's native Vulkan driver by keeping the guest Windows
library and the host Android Vulkan process separate:

```text
Direct3D:  game -> d3d11.dll -> pntd3d.dll ──memfd ring + arenas──► pntgpu -> Android Vulkan
Vulkan:    game -> vulkan-1.dll -> pntvk.dll ──memfd ring + dma_buf──► pntvk -> Android Vulkan
```

A Windows process cannot link against Android's Bionic `libvulkan.so` directly, so a thin Windows
ICD (`vulkan-1.dll` / `pntvk.dll`) forwards commands over the same `memfd` ring + `SOCK_SEQPACKET`
transport pattern used by `driver/gpu/` and `driver/umd/`.

## What this foundation adds

- `driver/common/vk_protocol.hpp`: shared wire format (`Header`, `Escape`, `Op`, command structs,
  `min_command_size()`, and `is_valid_command_header()`), aligned to 8-byte boundaries.
- `driver/vulkan/ring.hpp`: lock-free single-producer / single-consumer ring buffer (`RingView`)
  with wrap-safe unsigned arithmetic, `Op::Pad` wrap handling, and release/acquire ordering.
- `driver/vulkan/server_dispatch.{hpp,cpp}`: bounds-checked `drain_ring()` dispatcher that rejects
  truncated, unaligned, oversized, or unknown commands before invoking the backend.

## Phased plan

1. **Phase 1 — Discovery & lifecycle:** wire `pntvk` daemon startup in `kernel/` + `driver/vulkan/`,
   implement `vkEnumerateInstanceVersion`, `vkEnumerateInstanceExtensionProperties`,
   `vkEnumeratePhysicalDevices`, device properties/features/queues/memory queries, and a guest
   `vk_smoke.exe` test in `tests/guest/`.
2. **Phase 2 — Rendering & presentation:** add command buffers, SPIR-V shader modules (native
   pass-through — no DXBC translation needed), pipelines, descriptor sets, and `VK_KHR_win32_surface`
   swapchain presentation into `win32k`.
3. **Phase 3 — Performance & real games:** zero-copy `dma_buf` memory mapping for `vkMapMemory`,
   timeline semaphores, async pipeline caching, and testing against real ARM64/x64 Vulkan games and
   emulators (e.g. PPSSPP Vulkan, BeamNG ARM64).

## Limits

- Games that require a kernel anti-cheat driver cannot run on PocketNT.
- This PR is a **draft foundation** until Phase 1 connects the Windows ICD and daemon end to end
  with a guest test.

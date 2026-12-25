# Roadmap

The aim: run real Windows software on Android, more of it with each version, and run it well.

Each version ends with checks that can be shown on the Pixel and in `tests/`.

## v0.1: Foundations (done)

- Trap engine, loader, memory, files, registry, objects, sync, pipes, processes, console.
- `cmd.exe` and about 40 System32 console tools; device test suite.
- win32k: windows, messages, GDI, TrueType text, menu bar, caret, input.
- Notepad draws and takes text (one GUI program at a time).
- Android app runs the kernel directly.

## v0.2: Desktop (done)

Goal: a real desktop where several GUI programs work at once.

- A session server that owns win32k: windows, GDI objects and input shared by every
  process in the session, so programs see each other's windows.
- Window management: z-order, activation, dragging, resizing, minimize, maximize, close.
- Drop-down and context menus, dialogs (`DialogBox`, `MessageBox`), Open and Save dialogs.
- Clipboard, with the Android clipboard on the other side.
- App: shared-memory framebuffer with dirty rectangles in place of the BMP file; IME
  composition shown inline.
- **Done when** Notepad opens and saves a file through its dialogs, Registry Editor browses
  and edits, About Windows shows, and two programs run side by side at a smooth frame rate.

## v0.3: Services and COM (done)

Goal: the plumbing modern Win32 programs assume.

- ALPC and local RPC, COM activation (`combase`, `clbcatq`), a small service control
  manager, the parts of `shell32` and `shlwapi` programs touch.
- Sockets (the AFD device over host sockets), so `ping`, `curl.exe` and HTTP clients work.
- Target programs, all with native ARM64 builds: Character Map, Task Manager, 7-Zip,
  Notepad++, PuTTY.
- **Done when** each target starts, does its main job, and has a smoke test.

## v0.4: Graphics (done)

Goal: programs that draw with DirectX, Direct2D and DirectWrite.

- DXGK (`D3DKMT*`) with a software adapter, Direct3D 11 through WARP, presentation without
  DWM, enough DirectComposition for programs that require it.
- Direct2D and DirectWrite (Microsoft's own DLLs) on top of that.
- Then hardware acceleration: Direct3D calls to Vulkan on the phone's GPU. This translates
  the API, not instructions.
- **Done when** Direct3D 11 samples and Direct2D or DirectWrite programs render.
- **State:** they do, with WARP and with the GPU. Measured on the Pixel with `gpu.exe -b`
  (1280×720, no window, time until the frame is finished):

| Load | WARP | GPU |
| --- | --- | --- |
| one textured triangle | 16–19 ms | 1.4–2.2 ms |
| 100 cubes, new constants for each | 172–182 ms | 3.8–4.4 ms |
| 2000 cubes, one set of constants | 186–205 ms | 12–17 ms |
| the whole target, 50 steps a pixel | 141–145 ms | 17–19 ms |

## v1.0: Everyday use

Goal: enough programs, well enough tested, to rely on.

- .NET Framework programs (WinForms, PowerShell 5), MSI installers.
- Compatibility list of 30+ native ARM64 programs, each with a smoke test on the device.
- Benchmarks of these programs, kept from version to version: start time, memory, frame rate.
- App polish: multiple windows mapped to Android windows, shared Android storage, packaged
  rootfs setup.
- **Research, needs a decision first:** x64 programs through Windows' own x64 emulator,
  which ships in Windows on ARM. PocketNT would still not write a translator or JIT, but it
  would host Microsoft's. Without it, PocketNT runs native ARM64 programs only.

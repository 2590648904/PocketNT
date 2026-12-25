# Roadmap

The aim: run real Windows software on Android, more of it with each version, and run it well.

Developed on Windows 11 Pro 24H2 for ARM64, build 26100.4349.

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

## v0.5: Explorer

Goal: the desktop itself, and folder windows that work.

The shell is our own program, `pntshell.exe` (`shell/`). It hosts the desktop that `shell32` provides
and draws a taskbar. `explorer.exe` does not start as the shell: its taskbar is an app package that
needs the platform v0.6 is about. Folder windows are Explorer's.

Done:

- The desktop: wallpaper, icons, double click on files and folders.
- A taskbar with a Start menu of a few programs, a button for each window, and a clock.
- Folder windows browse, copy, paste and delete.
- Directory change notifications, file attributes and times, security descriptors of files, private
  namespaces, WNF, completion ports bound to message queues.
- The app starts the desktop instead of Notepad.

Open:

- A folder window does not show a copied file, or drop a deleted one, until it is opened again.
- Deleted files are gone at once: they do not go to the Recycle Bin.
- The title bar of a folder window is black while another window is active, and the buttons beside the
  address bar are black.
- Moving, renaming, dragging, the desktop's context menu and properties have not been tried.
- Suspending threads.
- **Done when** the app opens on a desktop with icons, a folder window copies and deletes files,
  and a double click on a text file opens Notepad.

## v0.6: Taskbar and Start

Goal: the rest of the Windows 11 shell. This is the version with the most unknowns: the taskbar
and the Start menu are XAML programs delivered as system packages.

- The system packages the shell needs (`Windows\SystemApps`) in the root filesystem.
- Package identity and activation, so that `StartMenuExperienceHost` and
  `ShellExperienceHost` start.
- XAML and `Windows.UI.Composition`: visual trees, animations and effects, drawn on the GPU.
  Either Microsoft's DWM runs on top of our graphics kernel, or `win32k/dcomp.cpp` grows.
- Window switching, notification area icons, notifications.
- **Decision point:** a taskbar that shows and switches windows is the first step. If the XAML one
  cannot be made to run in reasonable time, the app provides its own launcher and window
  list, and the versions below go ahead.
- **Done when** a program starts from the Start menu and shows up in the taskbar, which
  switches between windows.

## v0.7: More programs

Goal: the frameworks that most programs still missing depend on.

- .NET Framework (WinForms, WPF, PowerShell 5) and current .NET for ARM64.
- MSI and the common installers, with entries in the Start menu and the desktop.
- Sound: WASAPI over Android's audio, playing first, then recording.
- Resources shared between processes on the GPU, which browsers and Electron programs use.
- Direct3D 12 by WARP; Direct3D 9 on top of 11 or 12, as Windows does it.
- **Done when** PowerShell, a WinForms program, a program installed from an MSI, and one
  Electron program do their main job, and a media player is heard.

## v0.8: On the phone

Goal: comfortable for somebody who does not use adb.

- Setup inside the app: it makes the root filesystem from an install image the user picks.
- Android's shared storage as a drive; opening and sharing files between both sides.
- Touch: scrolling, long press, zoom; the on-screen keyboard follows the text field.
  External display, mouse and keyboard.
- Windows programs as Android windows of their own.
- Start time, memory and battery use; surviving in the background.
- Phones with other GPUs (Adreno, Mali).
- **Done when** a new user gets from the APK to a running desktop on the phone alone, and the tests
  pass on phones with two kinds of GPU.

## v1.0: Everyday use

Goal: enough programs, well enough tested, to rely on.

- Compatibility list of 30+ native ARM64 programs, each with a smoke test on the device.
- Benchmarks of these programs, kept from version to version: start time, memory, frame rate.
- A newer Windows build than the one developed on passes the tests.
- **Done when** the list is published and all of its tests pass three times in a row.

## Needs a decision first

- **x64 programs** through Windows' own x64 emulator, which ships in Windows on ARM. PocketNT
  would still not write a translator or JIT, but it would host Microsoft's. Without it,
  PocketNT runs native ARM64 programs only.

# Roadmap

The aim: run real Windows software on Android, more of it with each version, and run it well.

ARM64 only: PocketNT runs native ARM64 programs. x86 and x64 programs are not a goal, neither by a
translator of its own nor by hosting the one in Windows.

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

## v0.5: Explorer (done)

Goal: the desktop itself, and folder windows that work.

The shell is our own program, `pntshell.exe` (`shell/`). It hosts the desktop that `shell32` provides
and draws a taskbar. `explorer.exe` does not start as the shell: its taskbar is an app package that
needs a platform of its own (see v0.6). Folder windows are Explorer's.

- The desktop: wallpaper, icons, context menus, new folders and text documents.
- A taskbar with a Start menu of a few programs, a button for each window, and a clock.
- Folder windows browse, copy, move, rename, delete, undo, show properties, and follow changes made
  elsewhere. Files can be dragged between windows, folders and the desktop.
- Deleted files go to the Recycle Bin and come back from it.
- Directory change notifications, share modes, file attributes and times, security descriptors of
  files, private namespaces, WNF, completion ports bound to message queues, threads that suspend
  and inspect each other.
- The app starts the desktop instead of Notepad.
- **Done when** the app opens on a desktop with icons, a folder window copies and deletes files,
  and a double click on a text file opens Notepad.

## v0.6: Taskbar and Start (done)

Goal: the rest of a desktop shell: start programs, switch between them, be told things.

- A Start menu with pinned programs, all programs by their names in the language of Windows, search,
  and a power button that ends the session as Windows does: programs are asked first.
- A taskbar with a button for each window, icons and thumbnails, a window switcher (Alt+Tab), snapping,
  the usual keys, notification area icons and notifications.
- What the management console and Task Manager ask for: window hooks, MDI.
- **Decision.** The Windows 11 taskbar and Start menu are XAML programs in system packages. XAML's
  objects can be created here, but to draw them XAML talks to the compositor in an undocumented
  protocol, and the packages need the whole app platform: identity, a state repository, activation.
  That is a project of its own, with little gained for running programs. So PocketNT keeps its own
  shell, and packaged apps moved to *Later*.
- **Done when** a program starts from the Start menu and shows up in the taskbar, which
  switches between windows.

### v0.6.1: Fixes (done)

- A user account that logs on through Windows' own `lsass.exe`, in place of an invented token.
- The phone's time zone and daylight saving time.
- Calls between processes take a third to a half of the time they took (0.7 to 1.7 ms on the Pixel),
  and the Services console opens twice as fast.
- Work that DirectUI brings from other threads is done at once: icons in folder windows appear by
  themselves, and scroll bars have their right length.
- Console programs started from the desktop have a window, by Windows' own `conhost.exe`: the Command
  Prompt opens from Start, with Ctrl+C, colors and resizing.
- Titles of active windows, translated folder names, Start entries that did nothing.

## v0.7: More programs (done)

Goal: the frameworks that most programs still missing depend on.

- .NET Framework 4.8: PowerShell 5, WinForms, WPF and the management consoles written for it, such as
  Event Viewer.
- Windows Installer packages install and uninstall, with their entries in Start and on the desktop.
- Sound: programs play by WASAPI, the wave functions, DirectSound, Media Foundation and MCI, and can
  record.
- Chromium: Microsoft Edge from the Windows image browses, with its processes, its sandbox, and drawing
  on the GPU. Electron programs are built on the same.
- Direct3D 12 and Direct3D 9, both by WARP.
- **Done when** PowerShell, a WinForms program, a program installed from an MSI, and one
  Electron program do their main job, and a media player is heard.
- **State.** All of this was tested with what Windows itself brings, and with programs and a package
  of our own. Edge stands for the Electron program: no Electron program was tried, nor current .NET for
  ARM64, nor installers other than MSI. Recording was tested without a microphone only.

## v0.8: On the phone (done)

Goal: comfortable for somebody who does not use adb.

- Setup inside the app: it makes the root filesystem from an install image the user picks.
- Android's shared storage as a drive; opening and sharing files between both sides.
- Touch: scrolling, long press, zoom; the on-screen keyboard follows the text field.
  External display, mouse and keyboard.
- Windows programs as Android windows of their own.
- Start time, memory and battery use; surviving in the background. DLLs that programs have in common
  are in memory once.
- Phones with other GPUs (Adreno, Mali).
- **Done when** a new user gets from the APK to a running desktop on the phone alone, and the tests
  pass on phones with two kinds of GPU.
- **State.** A new user gets from the APK to the desktop on the phone alone. Compared with v0.7 on the
  same phone, the desktop takes 255 MB in place of 742 and 13 processes in place of 24, its icons are there after
  7.5 seconds in place of 10, and at rest it hardly uses the processor. The second half of the goal is open: there
  was only one phone, a Pixel 10 Pro with a PowerVR GPU, so phones with Adreno and Mali GPUs are untested. Setup was
  tried with the `.esd` file of one Chinese image, and other displays with a simulated one.

## v1.0: Everyday use

Goal: enough programs, well enough tested, to rely on.

- Compatibility list of 30+ native ARM64 programs, each with a smoke test on the device.
- Benchmarks of these programs, kept from version to version: start time, memory, frame rate.
- A newer Windows build than the one developed on passes the tests.
- **Done when** the list is published and all of its tests pass three times in a row.

## Later

- **Packaged apps**: the package platform and XAML, with `Windows.UI.Composition` drawn on the GPU.
  Settings and the Store's apps need them.

## Known limits

Apart from what the versions above are about:

- Task Scheduler, Firewall and Print Management do not work, since their services do not run; Start
  leaves them out. Device Manager ends when it shows its tree. Local Users and Groups and `net user`
  need services that are not started.
- .NET programs start slowly: their assemblies are compiled at each start, since the image has no
  native images for ARM64. PowerShell takes about 9 seconds on the Pixel.
- AAC sound does not play: Windows' decoder asks for a license check that PocketNT does not have.
- The keyboard comes by itself where a program has a caret of Windows' own. Chromium draws its caret itself, so
  in Edge the keyboard has to be opened from the bar.
- Edge's pages do not run in app containers, which need the firewall's service, and its first-run pages
  are turned off. Restricted tokens and integrity levels are kept but not enforced, so its sandbox
  protects less than on Windows.
- Textures cannot be shared between processes that draw with Direct3D 11 on the GPU.
- Low-level keyboard and mouse hooks are accepted but not called, and hooks for all threads see only
  those of the program that set them.
- Security descriptors are kept with files but not enforced.
- Everything is drawn at 96 DPI. The app scales the picture.
- `TranslateMessage` knows a US keyboard only; text from Android's keyboard is not affected.
- Performance Monitor lacks some counters, `tasklist` needs WMI, which does not run, and the on-screen
  keyboard, Magnifier and Narrator do not start.

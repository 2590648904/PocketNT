# Roadmap

The aim: run real Windows software on Android, more of it with each version, and run it well.

Two decisions stand:

- **ARM64 only.** PocketNT runs native ARM64 programs. x86 and x64 programs are not a goal, neither by a
  translator of its own nor by hosting the one in Windows.
- **English first.** PocketNT, its documentation and its tests are to work with an English Windows before any other.
  Chinese stays supported, and other languages follow.

## Where it stands

| Version | What it brought |
| --- | --- |
| 0.1 Foundations | The kernel: loader, memory, files, registry, processes. `cmd.exe`, console tools, Notepad |
| 0.2 Desktop | Several programs with windows at once, menus, dialogs, clipboard |
| 0.3 Services and COM | Local RPC, COM, sockets. 7-Zip, Notepad++, PuTTY, Task Manager |
| 0.4 Graphics | Direct3D 11 on the phone's GPU, Direct2D, DirectWrite |
| 0.5 Explorer | The desktop with its icons, folder windows, the Recycle Bin |
| 0.6 Taskbar and Start | PocketNT's own Start menu, taskbar, window switcher; a user account that logs on |
| 0.7 More programs | .NET Framework, PowerShell, MSI installers, sound, Microsoft Edge, Direct3D 9 and 12 |
| 0.8 On the phone | Setup without a computer, touch, programs as Android windows, a third of the memory |

The [releases](https://github.com/everettjf/PocketNT/releases) have the details.

## v0.9: Any phone, in English

Goal: what works on the one phone and the one image of development works for other people.

- **The Windows that Microsoft offers today**, 26H2, passes all tests. It is what a new user downloads, and
  PocketNT has only been tested with 24H2.
- **An English image** passes all tests, and becomes the one that development and the pictures in the README use.
  The Chinese one keeps passing them. The tests' scripts must not depend on the language.
- **Microsoft's own ISO file** goes through setup on the phone, in both languages.
- **Phones with other GPUs**: Adreno and Mali. This was a goal of 0.8 that is still open, as there was only one phone, with a
  PowerVR GPU.
- **What was built but not tried for real**: drive D: inside the app, a microphone, a real external display with mouse
  and keyboard, Android's split screen.
- The keyboard comes by itself in programs that draw their own caret, such as Edge.
- **Done when** somebody with an English ISO file and a phone that is not a Pixel gets to the desktop and passes the tests.

## v1.0: Everyday use

Goal: enough programs, well enough tested, to rely on.

- Compatibility list of 30+ native ARM64 programs, each with a smoke test on the device. Among them what 0.7 left
  open: an Electron program, current .NET for ARM64, installers other than MSI.
- Benchmarks of these programs, kept from version to version: start time, memory, frame rate.
- Each new version of Windows 11 passes the tests soon after Microsoft offers it.
- **Done when** the list is published and all of its tests pass three times in a row.

## Later

- **Packaged apps**: the package platform and XAML, with `Windows.UI.Composition` drawn on the GPU.
  Settings and the Store's apps need them.
  They would also bring Windows' own Start menu and taskbar, which are XAML programs in such packages; until then
  PocketNT has its own. XAML talks to the compositor in an undocumented protocol, and the packages need
  identity, a state repository and activation, so this is a project of its own.

## Known limits

Apart from what the next versions are about:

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

## Measurements

On a Pixel 10 Pro. The desktop at rest, v0.8 against v0.7:

| | v0.7 | v0.8 |
| --- | --- | --- |
| Memory | 742 MB | 255 MB |
| Processes | 24 | 13 |
| Icons on the screen after | 10 s | 7.5 s |

Direct3D 11, by `gpu.exe -b` (1280×720, no window, time until the frame is finished), as measured for v0.4:

| Load | WARP | GPU |
| --- | --- | --- |
| one textured triangle | 16–19 ms | 1.4–2.2 ms |
| 100 cubes, new constants for each | 172–182 ms | 3.8–4.4 ms |
| 2000 cubes, one set of constants | 186–205 ms | 12–17 ms |
| the whole target, 50 steps a pixel | 141–145 ms | 17–19 ms |

# PocketNT

**Run Windows on ARM64 programs natively on Android.**

PocketNT is a user-mode NT kernel. It loads unmodified Windows programs and Microsoft's own DLLs
into ordinary Android processes, where they run directly on the phone's CPU, and it answers the
system calls they make. There is no virtual machine, no instruction translation and no JIT.

![Explorer on a Pixel 10 Pro](docs/images/explorer.jpg)

| Start | Window switcher |
| --- | --- |
| ![The Start menu](docs/images/start.jpg) | ![The window switcher over Task Manager](docs/images/switcher.jpg) |

![PowerShell on the desktop](docs/images/powershell.jpg)

These pictures are from the app on a Pixel 10 Pro, with a Chinese Windows. The language is that of
the Windows image you use.

## Status

PocketNT is young, and many programs will not start yet. Development and testing happen on a
Pixel 10 Pro with Windows 11 Pro 24H2 (build 26100.4349); other phones and Windows builds have not
been tried.

| Area | Works today |
| --- | --- |
| Desktop | Icons, wallpaper, Recycle Bin, drag and drop, and a clipboard shared with Android |
| Shell | PocketNT's own Start menu with search, taskbar, window switcher, notification area and notifications |
| Folders | Explorer's windows: browse, copy, move, rename, delete, undo, properties, Control Panel |
| Programs | Notepad, Registry Editor, Task Manager, Character Map, 7-Zip, PuTTY, Notepad++, Microsoft Edge |
| Frameworks | .NET Framework 4.8 with WinForms and WPF, PowerShell 5, management consoles such as Services and Event Viewer |
| Installers | Windows Installer packages (MSI), with their entries in Start and in the list of programs |
| Command line | `cmd.exe` and many of the System32 console tools, in a console window or over adb |
| System | A user account that logs on, services, `lsass`, local RPC and COM, the phone's time zone |
| Network | Sockets, DNS, HTTPS and `ping` |
| Graphics | Direct3D 11 on the phone's GPU through Vulkan; Direct2D, DirectWrite and DirectComposition; Direct3D 9 and 12 on the processor |
| Sound | Programs play and record through Android's audio |

PocketNT runs ARM64 programs only, by design: x86 and x64 programs are not a goal. Many programs
have an ARM64 version to download.

Not supported yet: Store and other packaged apps (the Windows 11 Start menu, taskbar and Settings are
such apps), printing, AAC sound, and Windows' own firewall and task scheduler. The
[roadmap](docs/roadmap.md) says what comes next and lists the known limits.

**On security.** Programs run with the rights of the Android app that hosts them, and nothing more.
Inside, PocketNT does not enforce Windows' own boundaries: file permissions, restricted tokens and app
containers are kept but not checked. A browser's sandbox starts, but protects less than it does on
Windows. Do not use PocketNT to open what you do not trust.

## Requirements

- **Device:** an arm64 phone or tablet with Android 12 or later, USB debugging, and about 5 GB
  of free space (twice that while the app imports its files).
- **Windows files:** a Windows 11 ARM64 install image from Microsoft (`.esd` or `.wim`) that you
  are licensed to use. This repository contains no Windows files.
- **Build tools:** a macOS or Linux computer with the Android NDK, CMake, Ninja,
  [Zig](https://ziglang.org), Python 3 and `wimlib-imagex`. The app also needs the Android SDK
  build tools and a JDK.

## Build

```bash
git clone https://github.com/everettjf/PocketNT.git && cd PocketNT
```

Build the kernel, then the Direct3D driver and the audio library:

```bash
./scripts/build_kernel.sh
```

```bash
./scripts/build_driver.sh
```

And the shell, which shows the desktop, the Start menu and the taskbar:

```bash
./scripts/build_shell.sh
```

Make the root filesystem, the C: drive, from the Windows image. The driver and the shell built
above go into it. Set `--lang` to the language of the image.

```bash
python3 scripts/make_rootfs.py --image win11_arm64.esd --lang en-US --out rootfs
```

This takes about 4 GB. With `--small` it takes about 600 MB and has console programs only. With `--edge`
the image's Microsoft Edge goes along, another 750 MB.

## Run it as an app

```bash
./scripts/build_apk.sh && adb install -r build-apk/PocketNT.apk
```

Push the root filesystem and let the app import it:

```bash
COPYFILE_DISABLE=1 tar -C rootfs -cf rootfs.tar . && adb push rootfs.tar /sdcard/Android/data/dev.pocketnt.app/files/
```

```bash
adb shell am start -S -n dev.pocketnt.app/.MainActivity --ez import true
```

The app opens the desktop. The first start takes longer, since Windows creates its accounts then.

- A tap is a click, a long press is a right click, and dragging scrolls lists.
- The handle at the left edge opens a bar that starts the desktop again, shows the keyboard, or shows
  the kernel log.
- Text files, folders and programs open from the desktop, from Start and from **Run**. Start also
  searches: type a program's name, in English or in the language of Windows.
- The power button in Start shuts Windows down or restarts it.
- With a keyboard: Alt+Tab, Ctrl+Shift+Esc, and the Windows key with E, R, D, M, S, N, Tab and the
  arrows. Android may keep the Windows key for itself.

A newer APK brings its own shell, graphics driver and audio library along, so the root need not be imported again.

## Run it from a shell

This is the quicker way to work on PocketNT itself.

```bash
adb shell mkdir -p /data/local/tmp/pnt && adb push build/android/pocketnt build/android/pntgpu build/android/pntsound rootfs /data/local/tmp/pnt/
```

```bash
adb shell "cd /data/local/tmp/pnt && ./pocketnt --root rootfs cmd.exe /c ver"
```

[docs/development.md](docs/development.md) explains how to see and control programs with windows
this way, and how to read the logs.

## How it works

```text
  Windows program
  Microsoft's DLLs      ntdll, kernel32, user32, d3d11, ...
 ───────────────────    system calls (svc), caught with seccomp
  PocketNT              NT kernel, window manager, GDI, graphics
 ───────────────────
  Android               Linux kernel, Vulkan driver
```

- **Loading.** PocketNT maps `ntdll.dll` and the program, sets up what Windows would, and lets
  Microsoft's own loader do the rest.
- **System calls.** Each `svc` instruction in Windows code raises a signal, and PocketNT serves the
  call. It reads the call numbers from the DLLs at start, so it is not tied to one Windows build.
- **Processes.** Every Windows process is an Android process. Windows, registry changes and shared
  kernel objects live in memory that all of them map.
- **Shell.** The desktop's icons and folder windows are Microsoft's code. Start, the taskbar and
  notifications are a small program of PocketNT's own.
- **Graphics.** Microsoft's Direct3D runtime loads PocketNT's display driver, which draws with the
  phone's Vulkan driver. Without a GPU, Microsoft's software renderer (WARP) takes over.

[docs/architecture.md](docs/architecture.md) goes through each part.

## Tests

With a device connected and the root filesystem in `/data/local/tmp/pnt`:

```bash
./scripts/test_device.sh
```

```bash
./scripts/test_apps.sh
```

The first compares the output of 25 scripts and small programs with what is expected. The second
starts whole programs and looks for their windows.

## Clean room

PocketNT is original work, written from public documentation, public structure layouts, and
observation of what Windows programs ask for at run time. It contains no Microsoft code.

## License

[GPL-3.0](LICENSE)

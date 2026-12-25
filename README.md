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

PocketNT is young, and many programs will not start yet. Version 0.8 is the first that needs only a phone.

It has been tested on one device, a Pixel 10 Pro, with one image, Windows 11 Pro 24H2 (build 26100.4349) in Chinese.
Other phones, other languages (English among them) and newer versions of Windows have not been tried. Microsoft's
download page now offers a newer one, 26H2, so a fresh download may not work yet. That is what
[the next version](docs/roadmap.md) is about.

| Area | Works today |
| --- | --- |
| Phone | Setup from a Windows image on the phone alone, touch, programs as Android windows, the phone's files as a drive |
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

## Install

You need:

- an arm64 phone or tablet with Android 12 or later, with about 10 GB of free space;
- Windows 11 for ARM64, which you download from Microsoft. The app contains no Windows files.

1. Download the APK from the [releases](https://github.com/everettjf/PocketNT/releases) and open it on the phone.
2. Download the [Windows 11 ISO for Arm64](https://www.microsoft.com/software-download/windows11arm64), about 5 GB, in
   the language you want.
3. Open PocketNT, choose the file, and pick an edition. The app takes what it needs from it, which is a matter of minutes.

The desktop comes up when that is done. The first start takes longer, since Windows creates its accounts then.
You can delete the ISO file afterwards. [The Windows image](docs/windows-image.md) explains the other kinds of files that
work (`.esd`, `.wim`), languages, and what has been tested.

## Use

- **Touch.** A tap is a click. One finger scrolls, or drags a title bar. A long press is a right click, and
  a long press and then a move drags. Two fingers zoom, move the picture, and scroll; two fingers' tap is a right
  click too.
- **Keyboard.** It appears when you tap where text goes, with a row for Esc, Tab, Ctrl, Alt and other keys above it.
- **The bar.** The handle at the left edge opens it: the keyboard, a window of its own, a shortcut, the phone's
  storage, the log.
- **Windows of their own.** *Window of its own* turns a program's window into an Android window, with its own card
  among the recent apps. *Add to Home screen* makes an icon that starts the program that way.
- **Files.** *Phone storage* asks Android for access and gives Windows the phone's files as drive D:. Without it,
  files can be opened in PocketNT from other apps, and handed to them with *Open in Android* and
  *Share with Android* in Explorer's menu.
- **Displays, mouse, keyboard.** The desktop takes the size of its window, also on another display. With a
  keyboard: Alt+Tab, Ctrl+Shift+Esc, and the Windows key with E, R, D, M, S, N, Tab and the arrows. Android may
  keep the Windows key for itself.
- **Start** searches: type a program's name, in English or in the language of Windows. Its power button shuts
  Windows down or restarts it.
- Windows keeps running when you leave the app. The notification leads back to it, or turns it off.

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
- **Memory.** The DLLs that programs have in common are in the phone's memory once.
- **Shell.** The desktop's icons and folder windows are Microsoft's code. Start, the taskbar and
  notifications are a small program of PocketNT's own.
- **Graphics.** Microsoft's Direct3D runtime loads PocketNT's display driver, which draws with the
  phone's Vulkan driver. Without a GPU, Microsoft's software renderer (WARP) takes over.

[docs/architecture.md](docs/architecture.md) goes through each part.

## Documentation

- [The Windows image](docs/windows-image.md): where to get it, which files work
- [Architecture](docs/architecture.md): how each part works
- [Development](docs/development.md): build, run from a shell, debug, test
- [Roadmap](docs/roadmap.md): what is done, what comes next, known limits

## Clean room

PocketNT is original work, written from public documentation, public structure layouts, and
observation of what Windows programs ask for at run time. It contains no Microsoft code.

## License

[GPL-3.0](LICENSE). You may use, study, change and share PocketNT; what you distribute that is built on it has to be
under the same license, with its source. The license covers PocketNT only. Windows and the programs you run have
their own.

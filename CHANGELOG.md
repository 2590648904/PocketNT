# Changelog

## 0.1.1

For other phones than the one PocketNT was made on: it says what is wrong, and helps to report it.

- **A GPU that does not fit is no obstacle.** The app tries the phone's GPU before Windows starts. If the driver lacks something,
  crashes or hangs, the processor draws instead, and the app says so once. The desktop and ordinary programs work as before;
  programs that use Direct3D are slower.
- **A report about the phone.** *Report a problem* shows what a report says: phone, GPU, how Windows started and ended, and the
  log, without the names of your files. It goes nowhere until you copy or share it.
- **Reasons instead of a blank screen.** When Windows does not start, stops, or takes very long, the app says why as far as it
  knows. A phone with 16 KB memory pages, on which Windows cannot run, is told before the download.
- **New versions.** Once a day the app asks GitHub whether there is one, and leads to the download. This can be turned off in
  *Help and feedback*.
- The taskbar and the desktop keep clear of the screen's round corners.
- The start animation is half as big and stays until the taskbar is there. The setup is blue.
- Fixed: Microsoft Edge could close by itself a few seconds after it started, and was missing from Start.
- Fixed: the desktop stayed black after going back from *Install Windows again*.

## 0.1.0

The first public version.

- **Windows programs on Android, natively.** A user-mode NT kernel runs unmodified ARM64 programs and Microsoft's own DLLs in
  ordinary Android processes: no virtual machine, no translation, no JIT.
- **Setup on the phone.** The app downloads Windows 11 Pro 24H2 for Arm from Microsoft, in English or Simplified Chinese, checks
  it and installs it. Interrupted downloads go on where they stopped. Windows can be installed again without losing your files.
- **A desktop.** Explorer's icons and folder windows, with PocketNT's own Start menu, taskbar, window switcher and
  notifications.
- **Programs.** Notepad, Registry Editor, Task Manager, 7-Zip, Notepad++, PuTTY, Microsoft Edge, PowerShell, .NET Framework
  programs, MSI packages.
- **Graphics and sound.** Direct3D 11 on the phone's GPU through Vulkan; Direct2D, DirectWrite, Direct3D 9 and 12; sound in and
  out.
- **Made for a phone.** Touch, the on-screen keyboard, programs as Android windows of their own, the phone's files as drive D:.
- The app is in English and Simplified Chinese. Its help menu leads to Discord, Telegram and the list of issues.

[Known limits](docs/roadmap.md#known-limits)

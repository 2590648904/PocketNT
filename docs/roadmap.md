# Roadmap

The aim: run real Windows software on Android, more of it with each version, and run it well.

Two decisions stand:

- **No translator of our own.** ARM64 programs run natively. x64 programs run with Prism, the translator that Windows 11 for Arm
  brings, since so many asked for them, and from 0.2.5 on 32-bit programs (x86) too.
- **English first.** PocketNT, its documentation and its tests are to work with an English Windows before any other.
  Chinese stays supported, and other languages of Windows follow. The app itself speaks 25.

## 0.1.0 (done)

The first public version. A phone is all it takes to get to a Windows desktop and run programs.

| Area | What there is |
| --- | --- |
| Kernel | Loader, memory, files, registry, processes, local RPC, COM, services, sockets, a user account that logs on |
| Desktop | Icons, folder windows, the Recycle Bin; PocketNT's own Start menu, taskbar and window switcher |
| Graphics | Direct3D 11 on the phone's GPU, Direct2D, DirectWrite; Direct3D 9 and 12 on the processor |
| Frameworks | .NET Framework, PowerShell, MSI installers, sound, Microsoft Edge |
| Phone | Setup that downloads Windows, touch and keyboard, programs as Android windows, the phone's files as a drive |
| Languages | English and Simplified Chinese, for Windows and for the app. All tests pass with both. The app is also in Spanish |

## 0.1.1 (done)

A report from somebody else's phone says enough to fix the problem, and can be made with nothing but the phone.

- The app shows a report to copy or share: phone, GPU and driver, Android version, how Windows started, the log, without the
  names of the user's files.
- When Windows or the desktop does not start, the app says why.
- Where a GPU or its driver does not fit, the processor draws instead, without a setting to find.
- The app tells of new versions.
- A weekly check that Microsoft still offers the Windows images the app downloads.

## 0.1.2 (done)

Everybody can install the app, or is told why Windows cannot run; and the tests see what users see.

- On Android before 12 the app says what it needs, instead of Android's "problem parsing the package".
- Tests of the app itself on the device, and of Edge, which has to stay open.
- A second Android to test on: an emulator with Android 15, where the processor draws.

## 0.1.3 (done)

The current Windows, more programs, sharp text, and less waiting.

- The app installs the Windows that Microsoft offers now, 26H2, in English or Simplified Chinese, and only that is tested.
  A 24H2 that is installed goes on working.
- [A list of programs](programs.md) with 19 native ARM64 ones to begin with, each with a smoke test on the device. Among them
  are an Electron program, current .NET, and a browser that is not Windows' own.
- Programs draw at the DPI of the screen, instead of a scaled picture of 96 DPI, wherever the GPU can be used.
- The keyboard comes by itself in programs that draw their own caret, such as Edge.
- PowerShell starts within 2 seconds on the Pixel, instead of 9: the shell has Windows compile .NET's libraries once.
- Less power when nothing happens, and Edge does not stay in memory after its last window closed.
- Android 12 works, also with the older Linux many phones have there. The build looks for calls Android 12 lacks, and an
  emulator with Android 12 is the third Android to test on.

## 0.1.4 (done)

The GPU of more phones.

- Direct3D 11 draws on Adreno, Samsung's Xclipse and Mali, and where the driver has only Vulkan 1.1. Users wrote and tried much of it.
- One phone stands in for the others in a test of its own; what their drivers do shows only on them.
- Where a GPU draws something wrong, the user can do without it.

## 0.1.5 (done)

- Processors of ARMv8.0: the kernel does the work of the atomic instructions they lack.
- Full storage no longer damages the registry.
- What users wrote: Chrome and video, Direct3D 11.1, text in Qt programs, gestures with three and four fingers, better reports.

## 0.1.6 (done)

- The log is a file that users attach to an issue. It has the last three starts of Windows.
- GitHub runs the guest tests for every pull request.

## 0.1.7 (done)

- Windows keeps the user's own folder when a program loads the profile, and gets it back where it had lost it.
- Transparent windows are put together faster.

## 0.1.8 (done)

- Android ends Windows less often: services share processes, so that there are fewer than Android's limit.
- Windows' message for programs that are not for ARM64 has its text.
- Sockets, jobs, processes and window classes answer more of what programs ask.

## 0.1.9 (done)

- Files, pictures and web pages open; a picture viewer; the screen stays on while a video plays.
- Windows' scale can be set, and pixels are sharp.
- Edge and RPCSS no longer end when many threads start, or programs end, at the same time.
- Programs for Intel and AMD get a clear message.

## 0.2.0 (done)

- **x64 programs run**, with Windows' own translator: windows, Direct3D on the GPU, sound, threads, exceptions, .NET, JIT compilers.
  All tests that have a program of their own pass with it built for x64 too.
- Twenty more programs tried, ten for each processor, and what they needed added. LibreOffice has a test of what it does, in both
  versions: texts, sheets, slides and drawings, made, saved and read again.

## 0.2.1 (done)

- Windows stays open: with a video in Edge there are 20 processes instead of 29, and .NET's libraries are compiled only while there is room.
- What users wrote: a virtual mouse, programs with one tap, Start among Android's apps, pictures in the clipboard, programs out of 32-bit
  installers, an upright desktop, Arabic, Spanish, and less memory.
- Hardware keyboards and trackpads, icons that stay where they are put, and PDF files in Edge.

## 0.2.2 (done)

- Updates in the app: what is new is shown, and one button downloads the new version and opens Android's installer.
- Programs are taken out of more installers, such as Firefox's and Helium's.
- The buttons of the virtual mouse fold and move; a mouse or trackpad can be kept for Windows only; the desktop can keep clear of the camera.
- The app says which GPU draws. System Properties opens.

## 0.2.3 (done)

- Faster on processors without ARMv8.1's atomic instructions, such as the Snapdragon 680 and 685 ([#154](https://github.com/everettjf/PocketNT/issues/154)).
- Edge without black borders ([#43](https://github.com/everettjf/PocketNT/issues/43)); Services stays open; one desktop only, always below the windows.
- MSI installers accept their directory ([#189](https://github.com/everettjf/PocketNT/issues/189)); icons in Start are transparent where they should be.
- The virtual mouse's buttons fold more easily and can be hidden.
- White pages of Edge on phones with a Mali GPU ([#148](https://github.com/everettjf/PocketNT/issues/148), [#182](https://github.com/everettjf/PocketNT/issues/182)): an attempt, not tried on such a phone yet.

Still open, and in need of their users' help: Edge's end right after the start on some phones ([#184](https://github.com/everettjf/PocketNT/issues/184)), the memory of the
Adreno 619 ([#108](https://github.com/everettjf/PocketNT/issues/108)), Huawei's tablets ([#111](https://github.com/everettjf/PocketNT/issues/111), [#146](https://github.com/everettjf/PocketNT/issues/146)).

## 0.2.5: 32-bit programs, and more of everything (done)

There is no 0.2.4: the app's languages are part of this version.

- **32-bit programs** ([#151](https://github.com/everettjf/PocketNT/issues/151), [#177](https://github.com/everettjf/PocketNT/issues/177)) with Windows' own translator, and their
  installers. Windows' 32-bit part is installed with Windows; a Windows that is there already gets it after the update. Direct3D and sound have drivers for x86.
- Programs that look after Windows: they start others without an administrator's rights, read a drive as a volume, and are told of the volume, the battery, the scale
  and the network. A first replacement of the taskbar, WinRust, runs.
- Programs with web pages in them (WebView2), such as Roblox Studio's login.
- Task Manager shows the use of the processor ([#13](https://github.com/everettjf/PocketNT/issues/13)). Its page for the GPU is still to do.
- Disc images (ISO). USB drives for CD and DVD ([#124](https://github.com/everettjf/PocketNT/issues/124), [#125](https://github.com/everettjf/PocketNT/pull/125)) need somebody who has one to test it.
- The app in 25 languages ([#130](https://github.com/everettjf/PocketNT/issues/130)), and on Android 10 and 11, which we could not try.

## 0.2.6: What users reported, and Windows in more languages

One version, in this order. Parts 1 to 4 have to be done; of parts 5 and 6 as much as goes; part 7 moves on if it holds up the rest.
The plan follows a reading of every open issue, the chats and the answers on X at the end of December 2026.

**1. Installers and .NET**

| What | Reports | What we know |
| --- | --- | --- |
| The installer of .NET 10 does not get through | [#253](https://github.com/everettjf/PocketNT/issues/253), [#257](https://github.com/everettjf/PocketNT/issues/257) | In the log of the first, the 32-bit part of the installer ends with `0xC0000409`, right after its window's program was started |
| 32-bit programs for .NET Framework end at the start, and the files of .NET Framework for x64 are missing | [#256](https://github.com/everettjf/PocketNT/issues/256) | The reporter copied `Framework64` and `GAC_64`, and x64 programs ran. Setup should install them |
| Programs that ask for the disk's serial number fail | [#256](https://github.com/everettjf/PocketNT/issues/256) | There is no serial number and no `PhysicalDrive0` |
| LINE does not start | [#252](https://github.com/everettjf/PocketNT/issues/252) | It finds no signature on one of Windows' own files, and 32-bit processes of Windows Installer end with `0xC0000005` |
| The message about 32-bit programs has no *Add* | [#251](https://github.com/everettjf/PocketNT/issues/251) | Programs that run already remember that the part was missing: look again each time, so that no restart is needed. Show *Add* in programs' own windows too, and the progress while it is being added |

**2. Pictures and windows**

| What | Reports | How we go about it |
| --- | --- | --- |
| White pages in Edge and Chrome with a Mali GPU | [#148](https://github.com/everettjf/PocketNT/issues/148), [#67](https://github.com/everettjf/PocketNT/issues/67), [#182](https://github.com/everettjf/PocketNT/issues/182) | Both logs that say so have picture memory that is *imported*: start there. A build to try goes to those who reported it |
| All windows flicker | [#245](https://github.com/everettjf/PocketNT/issues/245) | Find the phone and its GPU first; it may be the same fault |
| A window's X does nothing when tapped | [#183](https://github.com/everettjf/PocketNT/issues/183) | Two people. Try small buttons at every scale, with the finger and with the virtual mouse |
| Older games find no resolution, and do not open | [#250](https://github.com/everettjf/PocketNT/issues/250) | Programs hear of one screen mode only. Offer the usual smaller ones, and scale the picture |
| *Always use it* is forgotten for text files | [#161](https://github.com/everettjf/PocketNT/issues/161) | Can be tried on the Pixel |
| Windows is very slow on a Dimensity 8400 | [#238](https://github.com/everettjf/PocketNT/issues/238) | The log does not say why. Ask what is slow and when, and compare with the benchmark of part 6 |
| Android 10 | [#239](https://github.com/everettjf/PocketNT/issues/239), [#240](https://github.com/everettjf/PocketNT/issues/240) | Two reports from one phone, one good and one bad: ask, then look |
| Programs with web technology end on phones with 4 GB of memory | [#165](https://github.com/everettjf/PocketNT/issues/165) | Measure what Visual Studio Code needs, and tell the user when memory runs out |

**3. Windows in the language of the phone** ([#130](https://github.com/everettjf/PocketNT/issues/130), [#204](https://github.com/everettjf/PocketNT/issues/204))

The images are Microsoft's own, one for each language, and the kernel has the code pages and fonts for all of them. To offer one takes its address, size
and checksum in the app, all of which Microsoft's catalogue has. The phone's language chooses the image, and the user can change it.

- **16 more languages:** Japanese, German, Korean, French, Spanish, Portuguese (Brazil), Italian, Russian, Ukrainian, Polish, Czech, Dutch, Romanian, Turkish,
  Thai and Chinese (Traditional).
- **All tests** pass with Japanese and German, which stand for the two kinds of languages. **A short check**, by a script, covers each of the others: installation, desktop, Explorer,
  typing in Notepad, installing a program, and a restart.
- **Keyboards.** Windows is told of a US keyboard only, so a German or French keyboard connected to the phone can type wrong letters. Each language gets its layout.
- Arabic follows once windows that run from right to left are tested. For Indonesian, Vietnamese, Hindi, Bengali, Malay and Filipino, Microsoft has no such image; they keep
  the English one.

**4. Programming on the phone**

All four have programs for Windows on ARM64, and Node.js, Git and PowerShell run already.

| Program | What is tested |
| --- | --- |
| [Claude Code](https://code.claude.com/docs) | Installs with its own installer and with npm; its text interface draws and takes keys in Command Prompt and PowerShell; it changes a file and runs a command |
| [Codex](https://developers.openai.com/codex) | The same, for the command line program. Its sandbox builds on restricted tokens and permissions of files, which PocketNT keeps but does not enforce: see whether it starts, and say so to users. The desktop app comes from the Store, which does not work yet |
| [Grok Build](https://docs.x.ai/build/overview) | The same, with its PowerShell installer |
| [Visual Studio Code](https://code.visualstudio.com/) | Runs from its zip since long. New: its installer, a 32-bit program; the terminal in it; Git; an extension from the marketplace; and the three programs above in its terminal |

What needs an account is tested up to the sign-in, and beyond it once somebody signs in. All four go onto the [list](https://pocketnt.com/software) with what was tried.

**5. Other programs that were asked for**, tried one by one. Each either gets onto the list, or its issue says what is missing.

- MetaTrader 5 ([#242](https://github.com/everettjf/PocketNT/issues/242)) installs and starts, then shows an error and ends itself after two seconds. It may be its protection against debuggers; we cannot promise that it will run.
- Kerbal Space Program ([#243](https://github.com/everettjf/PocketNT/issues/243)), Anki ([#236](https://github.com/everettjf/PocketNT/issues/236)), Steam's client ([#141](https://github.com/everettjf/PocketNT/issues/141), [#86](https://github.com/everettjf/PocketNT/issues/86)), Nitro PDF ([#248](https://github.com/everettjf/PocketNT/issues/248)).
- Java: Minecraft's launchers. Java itself starts since 0.2.5, as a user of Bitwig Studio confirmed ([#235](https://github.com/everettjf/PocketNT/issues/235)); Bitwig's window waits for OpenGL in 0.3.0.

**6. Everyday use**

- **Windows' files in Android's file manager** ([#244](https://github.com/everettjf/PocketNT/issues/244)), without the desktop.
- **Signing in to Edge with a Microsoft account** ([#246](https://github.com/everettjf/PocketNT/issues/246)).
- **Task Manager's page for the GPU** ([#238](https://github.com/everettjf/PocketNT/issues/238)).
- **A tap beside the pointer** of the virtual mouse opens what is under the finger.
- **A first benchmark**, for ARM64, x64 and x86, on the same phone each time. Several people asked how fast PocketNT is, and we have no number to give.

**7. Below the surface**

- **The Task Scheduler**, which installers and WinRust's file search ask for. The service it needs, *Background Tasks Infrastructure*, runs since 0.2.5, but the
  next one, *System Events Broker*, refuses its request, and we do not know why yet.
- **Translated code kept between runs** (`XtaCache`), so that x64 and 32-bit programs start faster. The service runs and answers, but has kept nothing yet.
- **More of Windows.UI.Composition**: gradients, shapes, masks and animations, with which newer programs and desktops, such as Smooth, draw their windows.

**Contributions to test and merge:** services in a session of their own, as on Windows ([#249](https://github.com/everettjf/PocketNT/pull/249), once all tests pass on the phone); window frames without the wide white border
([#254](https://github.com/everettjf/PocketNT/pull/254)); a lower resolution for slow phones and for games ([#255](https://github.com/everettjf/PocketNT/pull/255)).

**Done when** parts 1 to 4 are done, and all tests pass with English, Chinese, Japanese and German. Where only somebody else's phone shows a fault, a fix is out and was tried by at
least one of those who reported it.

Without a version yet: Resource Monitor ([#126](https://github.com/everettjf/PocketNT/issues/126)) needs the kernel's trace events, which PocketNT does not have. PocketNT on
Linux computers ([#247](https://github.com/everettjf/PocketNT/issues/247)) is asked for, too, and will be looked at after 0.3.

## 0.3.0: Games

Games are what people ask for most. It is collected in [#132](https://github.com/everettjf/PocketNT/issues/132). The order:

1. A list of ten free games with Direct3D 11, for ARM64 and x64, each measured, so that progress can be seen. Unity games are among them, since they run
   since 0.2.5 ([#202](https://github.com/everettjf/PocketNT/issues/202)).
2. Input: game controllers first. Raw mouse input and a pointer that stays inside the window are there since 0.2.5.
3. Full screen, even frame times, and the drivers for graphics and sound as ARM64EC code, so that x64 games do not translate them.
4. OpenGL 3 and later, which games, emulators and programs such as Bitwig Studio ask for; Windows brings only version 1.1. A first step is in
   [#185](https://github.com/everettjf/PocketNT/pull/185).
5. Vulkan for Windows programs, of which the first pieces are there, and with it a way to Direct3D 9 and 12 on the GPU.

**Done when** the ten games can be played on the Pixel, and users have confirmed some of them on Adreno and on Mali.
Games that need an anti-cheat driver will not work. 32-bit games come after the 64-bit ones.

## All along: more phones

PocketNT is developed on one phone, a Pixel 10 Pro with a PowerVR GPU; there is none with Adreno or Mali to test on. Users have
confirmed that the desktop runs and programs draw with the GPU on phones with Adreno and with Mali. More phones have no version of
their own, and go as far as reports from users carry them.

- Reports from other phones come first among the fixes. The app makes them: *Help and feedback* → *Report a problem*.
- Where a GPU fails its check, the processor draws, so that the desktop and ordinary programs can be used.
- **Huawei's Maleoon** ([#146](https://github.com/everettjf/PocketNT/issues/146), [#111](https://github.com/everettjf/PocketNT/issues/111), [#237](https://github.com/everettjf/PocketNT/issues/237)): its driver cannot share memory as PocketNT needs it. Android's own buffers may be a way around that.
- **Adreno with older drivers or an older Linux** ([#108](https://github.com/everettjf/PocketNT/issues/108), [#149](https://github.com/everettjf/PocketNT/issues/149), [#150](https://github.com/everettjf/PocketNT/issues/150)): the processor draws there. Another driver, such as Turnip ([#91](https://github.com/everettjf/PocketNT/issues/91)), is a possible way.
- Also not tried for real yet: a microphone, an external display with mouse and keyboard, and Android's split screen. Several people asked for the display.

## 1.0: Everyday use

Goal: enough programs, well enough tested, to rely on.

- The [compatibility list](https://pocketnt.com/software), 48 programs with 0.2.5, has 60 or more.
- Benchmarks of these programs, kept from version to version: start time, memory, frame rate.
- Stronger walls between programs: security descriptors, restricted tokens and integrity levels are enforced.
- **Done when** all tests of the list pass three times in a row.

## Later

- **Packaged apps** ([#131](https://github.com/everettjf/PocketNT/issues/131)): the package platform and XAML, with `Windows.UI.Composition` drawn on the GPU.
  Settings, the Store's apps and `.msix` packages ([#260](https://github.com/everettjf/PocketNT/issues/260)) need them. It is planned, but we do not know yet whether it can be done.
  They would also bring Windows' own Start menu and taskbar, which are XAML programs in such packages; until then
  PocketNT has its own. XAML talks to the compositor in an undocumented protocol, and the packages need
  identity, a state repository and activation, so this is a project of its own.

## Known limits

Apart from what the next versions are about:

- Task Scheduler, Firewall and Print Management do not work, since their services do not run; Start
  leaves them out. Device Manager ends when it shows its tree. Local Users and Groups and `net user`
  need services that are not started.
- .NET programs start slowly in the first minutes after Windows was installed, until the libraries of .NET are compiled.
- Remote Desktop Connection stops where it asks for the password, in a window made with XAML.
- The network icon's service says that there is no connection, though there is. Programs that ask it may believe that.
- AAC sound does not play: Windows' decoder asks for a license check that PocketNT does not have.
- Where a program draws its caret itself, PocketNT looks for it in the picture after a tap. A caret that does not blink, or
  fades, is not found; then the keyboard has to be opened from the bar.
- Edge's pages do not run in app containers, which need the firewall's service, and its first-run pages
  are turned off. Restricted tokens and integrity levels are kept but not enforced, so its sandbox
  protects less than on Windows.
- Edge's own PDF viewer stays empty ([#112](https://github.com/everettjf/PocketNT/issues/112)): its process asks for 64 GB of addresses in one
  piece, and an Android process has 512 GB in all, which are divided already. Another PDF program works.
- Programs cannot share textures with each other that they draw with Direct3D 11 on the GPU. Inside one program it works.
- Low-level keyboard and mouse hooks are accepted but not called, and hooks for all threads see only
  those of the program that set them.
- Security descriptors are kept with files but not enforced.
- There is one DPI for the whole session, set when Windows starts. Programs that do not know about DPI are not scaled; they
  are told that they are aware of it.
- `TranslateMessage` knows a US keyboard only; text from Android's keyboard is not affected.
- Performance Monitor lacks some counters, `tasklist` needs WMI, which does not run, and the on-screen
  keyboard, Magnifier and Narrator do not start.

## Measurements

On a Pixel 10 Pro. The desktop at rest takes 255 MB of memory and 13 processes, and its icons are on the screen 7.5 seconds after
the start.

Direct3D 11, by `gpu.exe -b` (1280×720, no window, time until the frame is finished):

| Load | WARP | GPU |
| --- | --- | --- |
| one textured triangle | 16–19 ms | 1.4–2.2 ms |
| 100 cubes, new constants for each | 172–182 ms | 3.8–4.4 ms |
| 2000 cubes, one set of constants | 186–205 ms | 12–17 ms |
| the whole target, 50 steps a pixel | 141–145 ms | 17–19 ms |

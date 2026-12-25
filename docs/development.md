# Development

## Device workflow

Everything runs from `/data/local/tmp/pnt` on the device: the `pocketnt` and `pntgpu` binaries
and the `rootfs` directory made by `scripts/make_rootfs.py`.

```bash
./scripts/build_kernel.sh && adb push build/android/pocketnt build/android/pntgpu /data/local/tmp/pnt/
```

The Direct3D driver is a Windows DLL, built with zig. `make_rootfs.py` puts it into the root if it
is built; to replace it:

```bash
./scripts/build_driver.sh && adb push build/guest/pntd3d.dll /data/local/tmp/pnt/rootfs/Windows/System32/
```

So is the shell, `pntshell.exe`, which shows the desktop and the taskbar:

```bash
./scripts/build_shell.sh && adb push build/guest/pntshell.exe /data/local/tmp/pnt/rootfs/Windows/System32/
```

```bash
adb shell "cd /data/local/tmp/pnt && ./pocketnt --root rootfs --log k.log -v notepad.exe"
```

Start `pntshell.exe` in place of `notepad.exe` for the whole desktop.

GUI programs write `screen.bmp` next to `rootfs` unless `POCKETNT_SCREEN` says otherwise:

```bash
adb pull /data/local/tmp/pnt/screen.bmp && sips -s format png screen.bmp --out screen.png
```

To drive a GUI program from the shell, point `POCKETNT_INPUT` at a file and append lines
to it while the program runs:

```text
m 500 400 1        pointer at (500, 400), left button down
m 500 400 0        left button up
t Hello            characters
k 13 1             Enter down (Windows virtual-key code)
k 13 0             Enter up
w -120             wheel one notch towards the user
d 0                write the list of windows to the log
```

## Logs

`--log FILE` writes the kernel log; `-v` adds detail and `-vv` traces every system call with
its arguments and result. Lines to look for:

- `is not implemented` – a system call with no handler, with its first four arguments.
  win32k calls return 0, others `STATUS_NOT_IMPLEMENTED`.
- `[exception]` – a fault in Windows code, with registers and a frame-pointer backtrace.
- `[process] terminating with` – a process ending on an error status, with the backtrace of
  the call to `NtTerminateProcess` (heap corruption reports end up here).

Environment variables for debugging:

| Variable | Effect |
| --- | --- |
| `POCKETNT_LOGTIME=1` | the time in front of each line, on one clock for all processes |
| `POCKETNT_STACK=NtService` | who calls this service (needs `-vv`) |
| `POCKETNT_HRTRACE=a.dll,b.dll` | every failing result these modules' status checks see |
| `POCKETNT_BREAK=a.dll+rva,...` | the registers whenever this code is reached |
| `POCKETNT_GFLAGS=0x70` | `NtGlobalFlag`; 0x70 turns the heap's checks on |
| `POCKETNT_GPU=0` | no GPU adapter: Direct3D programs get WARP |
| `POCKETNT_GPU_LOG=1` | `pntgpu` logs every command it is given |

`--system` runs a program as the system account, as services run.

## Tests

```bash
./scripts/test_device.sh
```

builds and pushes everything, runs each `tests/guest/*.cmd` under `cmd.exe` on the device and
compares the output with the `.expected` file next to it. `--update` records the current output
(check it first). Three tests are programs of their own, in `tests/guest/src`:

- `graphics` shows windows with Direct3D (both present models), Direct2D and DirectWrite, and
  DirectComposition, and checks pixels on the screen, with WARP and with the GPU.
- `gpu` draws 41 scenes with WARP and with the GPU and compares the results. `gpu.exe SCENE -v`
  runs one, `gpu.exe -b` measures frame times.
- `changes` checks directory change notifications, file attributes and file times.

```bash
./scripts/test_apps.sh
```

starts whole programs (the desktop, Explorer, Notepad, Registry Editor, Character Map, Task Manager, 7-Zip, PuTTY,
Notepad++) and looks for their windows. The last three have to be installed in the root's
`Program Files`; they are skipped otherwise.

## Rules for this code base

- Clean room: work from public documentation, public structure layouts and observed
  behaviour. Do not copy Microsoft code. Disassembly is for understanding an interface
  while debugging, not a source to transcribe.
- Never commit Windows files. The root is built from the user's own install image.
- No translation or JIT: PocketNT runs native ARM64 Windows code only.

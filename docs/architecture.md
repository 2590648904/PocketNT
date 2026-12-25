# Architecture

PocketNT is one program, `pocketnt`, that plays the part of the Windows kernel for the
Windows code it loads. This page follows a program from start to its first window.

## One Windows process, one host process

Each Windows process is a Linux process running its own copy of `pocketnt`. Windows code
and the kernel share that process's address space. `AddressSpace` (`vm.hpp`) keeps the
Windows view of it: every range Windows code can see was reserved through it, with its
allocation base, state, protection and type, and those are applied to the host mapping.

Child processes come from a zygote (`spawn.hpp`): a copy of the kernel forked at start,
before the seccomp filter and any thread exist. On request it forks and runs a fresh
kernel. The parent describes the new process in a `BootSpec` and sends it over a control
socket with the file descriptors behind inherited handles. The socket then carries the
child's "ready" report, the parent's "resume" and, at the end, the exit status.

What processes have in common is in the *session*: shared memory mapped at the same address in
each of them, with a heap (`win32k/session.cpp`). Windows, GDI objects, the registry's changes,
and the state of kernel objects that more than one process uses (`ke.hpp`) are there.

## Start

`boot.cpp` maps `ntdll.dll` and the program, then builds the PEB, the TEB of the first
thread, KUSER_SHARED_DATA (kept current by a host thread), the process parameters, the
API set schema and the NLS tables. The thread enters `LdrInitializeThunk`, and the
Windows loader in `ntdll` takes over: it loads DLLs, runs their initializers and calls the
program's entry point. PocketNT only answers its system calls.

## System calls

ARM64 Windows enters the kernel with `svc #0`, with the service number in `x8`.
`trap.cpp` installs a seccomp filter that lets `svc` from the kernel's own code (and
libc's) through and makes every other `svc` raise `SIGSYS`. The handler saves the
Windows registers, switches `x18` (Windows keeps the TEB there; host code gets its own
value), and dispatches by number.

Numbers differ between Windows builds, so none are written down. At start
`bind_syscalls` (`syscall.hpp`) reads the `svc` immediate of each `Nt*` stub `ntdll`
exports, and later those of `win32u`, and binds them to handlers registered by name with
`NTSYS(NtSomething)`. A call with no handler is logged with its first arguments.

The same handler deals with what Linux keeps from user mode but Windows allows, such as
reading some system registers with `MRS`.

## The NT side

| Area | Where |
| --- | --- |
| Virtual memory, sections, images | `vm.cpp`, `image.cpp`, `nt/vm.cpp` |
| Objects, handles, the object namespace | `object.cpp` |
| Files: drive C: is the root, Z: is the host's `/`; case-insensitive lookups | `fs.cpp`, `nt/file.cpp` |
| Registry: hives read in place, changes journaled next to them | `registry.cpp`, `nt/registry.cpp` |
| Events, mutants, semaphores, timers, waits | `object.cpp`, `nt/sync.cpp` |
| Directory change notifications, over inotify | `nt/notify.cpp` |
| I/O completion, named pipes | `nt/iocp.cpp`, `nt/pipe.cpp` |
| Processes and threads | `nt/process.cpp`, `nt/spawn.cpp`, `spawn.cpp` |
| The console driver and a console host on the terminal | `console.cpp` |
| CSRSS, answered in place by the calling thread | `nt/csr.cpp` |
| System information, performance counters | `nt/system.cpp`, `nt/pcw.cpp` |
| ALPC, the ports under local RPC and COM | `nt/alpc.cpp` |
| Sockets, network interfaces, DNS, ping | `nt/afd.cpp`, `nt/nsi.cpp`, `nt/dns.cpp`, `nt/icmp.cpp` |
| Tokens, access checks, the security driver | `nt/token.cpp`, `nt/ksec.cpp` |
| Security descriptors: kept with files, not enforced | `nt/security.cpp` |
| Windows Notification Facility | `nt/wnf.cpp` |
| File locks, share modes | `nt/lock.cpp` |
| The mount manager | `nt/mount.cpp` |

**Waits.** One lock guards all signal states of a process. A thread that blocks registers a
`Waiter` that says what for: objects, a completion port, or an alert to itself. A signal wakes
only those it concerns. State shared with other processes is in the session, and a change there
also wakes the processes that hold the object.

**Files that others have open.** Share modes, and the rules about deleting or replacing a file that
is mapped or runs, hold between all processes. Each open file has locks on bytes far behind any
real end of the file, one for each kind of access it uses or denies. The host's kernel keeps them
and drops them when a process dies, however it ends.

**Suspending threads.** A thread is stopped by a signal and reports the registers of its Windows
code, also from within a system call. This is what debuggers, garbage collectors and crash
handlers build on.

**Services.** Microsoft's `services.exe`, `lsass.exe` and `svchost.exe` run as they are. The
kernel starts the service control manager when a program first looks for one of its ports, and
the programs of `--system` run with the system's token. On a new root `lsass.exe` is told that
Windows Setup is still running, since only then does it create its policy and accounts.

## win32k

`user32`, `gdi32` and `win32u` expect win32k, the kernel half of the window manager and
GDI. It lives in `kernel/src/win32k`.

- **Connection** (`shared.cpp`, `thread.cpp`). When `user32` connects, the kernel maps the
  data it reads without asking: SHAREDINFO, the server info with system metrics, colours
  and brushes, the handle table, and the desktop heap where window and menu objects live
  in the layout `user32` reads them in.
- **Windows and messages** (`window.cpp`, `class.cpp`, `message.cpp`, `defwnd.cpp`).
  Sending a message to a window procedure is a *user-mode callback*: the kernel calls into
  `user32` on the thread's stack and gets the result back through `NtCallbackReturn`
  (`trap.cpp`, `user_callback`). Posted and input messages wait in per-thread queues.
  System classes (Edit, Button, ...) are registered by the server; common controls are
  registered on first use by calling `comctl32`.
- **Painting** (`paint.cpp`, `dc.cpp`, `draw.cpp`, `gdi.cpp`). Every top-level window has a
  surface in the session that programs draw into through DCs; the kernel draws the non-client
  area (frame, caption, menu bar, scroll bars) unless a theme does.
- **The session host** (`host.cpp`). A process without Windows code. It composes the surfaces
  into the frame buffer, takes input in, has the visual style loaded, and cleans up after
  processes that died. The display goes to the app through shared memory, or to a BMP file.
- **Menus, moving and sizing, clipboard** (`popup.cpp`, `sizing.cpp`, `clipboard.cpp`). These
  loops run on the owner's thread as on Windows. Text is exchanged with Android's clipboard.
- **Text** (`font.cpp`). A TrueType reader (character maps, glyph outlines, metrics) and a
  scanline rasterizer that subsamples for smooth edges. Text falls back to Microsoft YaHei for
  characters the chosen font lacks.
- **Input** (`input.cpp`). Pointer, key and character events come from the app, or as lines from
  `POCKETNT_INPUT`. `TranslateMessage` maps a US layout; text from the phone's keyboard
  arrives as characters.

## Graphics

Direct3D, DXGI, Direct2D, DirectWrite and DirectComposition are Microsoft's DLLs. What they
need from the kernel is DXGK, the `D3DKMT*` calls (`win32k/dxgk.cpp`): adapters, contexts,
allocations, presents. Two adapters are listed.

- **WARP.** `d3d10warp.dll` draws on the processor, inside the program. The kernel gives it
  memory and shows its frames.
- **The GPU.** Windows' Direct3D runtime loads our display driver, which draws with Vulkan:

```text
program → d3d11.dll → pntd3d.dll ──ring and arenas──► pntgpu → Vulkan driver of the phone
          Microsoft   driver/umd     shared memory     driver/gpu, an Android program
```

  `pntgpu` is a program of its own because the phone's Vulkan driver needs Android's C library,
  which cannot live in a process laid out for Windows. The zygote starts one for each program
  that uses the GPU. The driver writes commands into a ring; vertices, constants and textures
  on their way are in Vulkan memory mapped in both. Shaders come as DXBC (shader models 4 and
  5) and are translated to SPIR-V once (`dxbc.cpp`). This translates a graphics language for
  the GPU, not processor instructions.

The GPU adapter is there when `pntgpu` is next to the kernel and `pntd3d.dll` in System32;
otherwise programs get WARP.

**Presenting.** There is no DWM. A frame is copied into the window's surface, for both the blt
and the flip model. Trees of DirectComposition visuals are drawn by the process that made them
into an overlay of its window (`dcomp.cpp`).

Known limits:

- WARP waits for its threads when a program rewrites one constant buffer between draws, about
  2 ms each time on the Pixel 10 Pro. It avoids that only with display driver model 2, whose
  kernel half it talks to in a private protocol. The GPU driver has no such limit.
- The GPU driver does not share resources between processes, has no pipeline statistics, counts
  stream output for stream 0 only, does not copy the stencil half of a depth buffer, and cannot
  read BC6H and BC7 images back. The PowerVR GPU lacks these two formats, so they are decoded
  on upload.

## The Android app

`app/` is a small Java app built without Gradle (`scripts/build_apk.sh`). The kernel ships
as `lib/arm64-v8a/libpocketnt.so`, since an app may only execute files from its native
library directory; `libpntgpu.so` next to it is `pntgpu`. The app imports a root into its
private files and starts a session (`--session`). Over a socket it gets the frame buffer as
shared memory with the rectangles that changed, and sends input, clipboard text and requests to
start programs.

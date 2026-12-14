# ClassicLaunch — Classic app launcher for modern macOS

## Goal

Double-click a 68K / Classic PowerPC app in Finder → it runs in an emulator
(Classetta or Systemless), with its icon managed in the Dock, and no `(/)`
prohibition overlay on its icon. Works on Leopard, Snow Leopard, and beyond
because the emulator runs entirely in userspace — no PPC kernel support needed.

## Architecture

### Local backend (host running the emulator)

```
Finder
  │ (LSOpenURLsWithRole → -10828 for Classic apps)
  ▼
ls_interpose.dylib  ── catches -10828, forks classic_launcher, returns noErr
  │
  ▼
classic_launcher ── spawns emulator backend locally
  │
  ├─ Classetta  (Python macrt, 68K + PPC emulation)
  └─ Systemless (Rust HLE, native PPC slice on PPC hosts)
```

### Network backend (Leopard/Tiger PPC guest → host emulator)

```
Leopard/Tiger Finder
  │ (LSOpenURLsWithRole → -10828 for Classic apps)
  ▼
ls_interpose.dylib  ── catches -10828, forks classic_launcher, returns noErr
  │
  ▼
classic_launcher ── TCP → classic_launcher_host (on modern macOS host)
  │                              │
  │                              ▼
  │                          systemless / classetta / `open`
```

On PPC macOS, neither Classetta (Python 3.14+PyQt6) nor Systemless (Rust)
can run natively. Instead, `classic_launcher` with `CLASSATTA_BACKEND=host`
connects over TCP to a host running `classic_launcher_host`, transfers the
Classic app file, and the host launches it via Systemless, Classetta, or
`/usr/bin/open` (on Tiger).

## Supported platforms

| Architecture | OS | Binaries included | Backend |
|---|---|---|---|
| arm64 | macOS 11+ (Apple Silicon) | classic_launcher, classic_launcher_host, ls_interpose.dylib | Local (Systemless/Classetta) + Network host |
| x86_64 | macOS 10.6–11 (Intel) | classic_launcher, classic_launcher_host, ls_interpose.dylib | Local (Systemless/Classetta) + Network host |
| ppc | Mac OS X 10.5 (Leopard) | classic_launcher, classic_launcher_host, ls_interpose.dylib | Network host only |
| ppc | Mac OS X 10.4 (Tiger) | classic_launcher, classic_launcher_host | Network host only |

## Components

| File | Purpose |
|------|---------|
| `bin/<arch>/classic_launcher` | Backend launcher — local or network backend |
| `bin/<arch>/classic_launcher_host` | Host-side TCP listener — receives app files, launches emulator |
| `lib/<arch>/ls_interpose.dylib` | Launch Services interposer — catches `-10828` |
| `libexec/classic_launcher_host.py` | Python 2/3 host listener (fallback if C binary unavailable) |
| `LaunchAgents/com.classetta.classicfinder.plist` | Launchd agent — auto-injects Finder with interposer |
| `LaunchAgents/com.classetta.launcherhost.plist` | Launchd agent — runs host listener (KeepAlive) |
| `universal_install.sh` | Install/uninstall/test script |
| `src/` | C source code |

## Backend selection

Set `CLASSATTA_BACKEND` environment variable (works on all platforms):

- `classetta` — Python macrt local backend (modern macOS only)
- `systemless` — Rust systemless local backend (modern macOS only)
- `host` — connect to `CLASSATTA_BACKEND_HOST:CLASSATTA_BACKEND_PORT`
- `auto` (default) — prefers systemless if available, else classetta, else host

For network backend (Leopard/Tiger PPC → host):
```bash
export CLASSATTA_BACKEND=host
export CLASSATTA_BACKEND_HOST=<host-ip>
export CLASSATTA_BACKEND_PORT=19842
export CLASSATTA_BACKEND_TOKEN=<shared-secret>
```

## Security

The host listener requires a shared token. Set on the host:
```bash
export CLASSATTA_HOST_TOKEN=<your-secret>
```
Set on each client:
```bash
export CLASSATTA_BACKEND_TOKEN=<same-secret>
```
Connections without a valid token are rejected.

## Build (from source)

```bash
cd src

# Host (modern macOS)
gcc -o classic_launcher classic_launcher.c -framework CoreFoundation
gcc -dynamiclib -o ls_interpose.dylib ls_interpose.c -framework CoreFoundation -framework CoreServices
gcc -o classic_launcher_host classic_launcher_host.c

# Cross-compile for Intel macOS (10.6+)
clang -arch x86_64 -mmacosx-version-min=10.6 -o classic_launcher_x86_64 classic_launcher.c -framework CoreFoundation
clang -arch x86_64 -mmacosx-version-min=10.6 -dynamiclib -o ls_interpose_x86_64.dylib ls_interpose.c -framework CoreFoundation -framework CoreServices
clang -arch x86_64 -mmacosx-version-min=10.6 -o classic_launcher_host_x86_64 classic_launcher_host.c

# On Leopard PPC (compile natively)
gcc -o classic_launcher classic_launcher.c -framework CoreFoundation
gcc -std=c99 -dynamiclib -o ls_interpose.dylib ls_interpose.c -framework CoreFoundation -framework CoreServices
gcc -o classic_launcher_host classic_launcher_host.c

# On Tiger PPC (compile natively)
gcc -o classic_launcher classic_launcher_tiger.c -framework CoreFoundation
gcc -o classic_launcher_host classic_launcher_host.c
```

## Install

```bash
./universal_install.sh install
```

Then activate Finder integration:

```bash
DYLD_FORCE_FLAT_NAMESPACE=1 DYLD_INSERT_LIBRARIES="$HOME/lib/ls_interpose.dylib" killall Finder
```

Or load the launchd agents:

```bash
launchctl load ~/Library/LaunchAgents/com.classetta.classicfinder.plist
launchctl load ~/Library/LaunchAgents/com.classetta.launcherhost.plist
```

## Test

```bash
./universal_install.sh test
```

To manually test a Classic app launch:

```bash
# Local backend (modern macOS)
CLASSATTA_BACKEND=classetta ~/bin/classic_launcher /path/to/ClassicApp.bin
CLASSATTA_BACKEND=systemless ~/bin/classic_launcher /path/to/ClassicApp.bin

# Network backend (Leopard/Tiger → host)
CLASSATTA_BACKEND=host CLASSATTA_BACKEND_HOST=<host-ip> CLASSATTA_BACKEND_PORT=19842 CLASSATTA_BACKEND_TOKEN=<secret> ~/bin/classic_launcher /path/to/ClassicApp.bin
```

## How the (/) overlay is suppressed

When Finder tries to open a Classic app, Launch Services returns
`-10828` (kLSNoClassicEnvironmentErr). The interposer catches this,
launches the app via the emulator backend, and returns `noErr` to
Finder. Finder then believes the app can open and stops showing the
`(/)` prohibition overlay.

## Prerequisites

- **Classetta**: Python 3.14 + macrt package (`pip install macrt`)
- **Systemless**: `brew install benletchford/tap/systemless`
- **Build tools**: Xcode command line tools (gcc) — only needed if building from source; pre-compiled binaries are included

## Limitations

- The emulator runs in its own window (not integrated into Finder's blue box)
- Dock icon integration depends on the backend (Systemless supports it natively)
- PPC native execution in Systemless requires a PPC host
- Leopard/Tiger PPC require a host machine running the emulator backend (network mode)
- This is a userspace solution — no kernel extensions, no TBE modifications

## Related

- `CLASSIC_LEOPARD_ANALYSIS.md` — TBE on Leopard crash analysis (blocked)
- `CLASSICLAUNCH_STATUS.md` — Previous TBE/CPS approach status

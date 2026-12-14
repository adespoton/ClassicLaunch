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
  ├─ Classetta  (Python/macrt, 68K + PPC emulation)
  └─ Systemless (Rust HLE, native PPC slice on PPC hosts)
```

### Network backend (Leopard PPC guest → host emulator)

```
Leopard Finder
  │ (LSOpenURLsWithRole → -10828 for Classic apps)
  ▼
ls_interpose.dylib  ── catches -10828, forks classic_launcher, returns noErr
  │
  ▼
classic_launcher ── TCP → classic_launcher_host (on modern macOS host)
  │                              │
  │                              ▼
  │                          systemless / classetta
```

On Leopard PPC, neither Classetta (Python 3.14+PyQt6) nor Systemless (Rust)
can run natively. Instead, `classic_launcher` with `CLASSATTA_BACKEND=host`
connects to a host listener running `classic_launcher_host.py`, transfers the
app file over TCP, and the host launches it via Systemless or Classetta.

## Deployment Reality

### Leopard PPC — Network backend only

Classetta **cannot** run natively on Leopard PPC. It requires Python 3.14,
PyQt6, and Unicorn — none of which exist on Leopard, and building Python 3.14
via MacPorts on a PowerBook G4 takes hours. Systemless (Rust) likewise has no
PPC-Darwin toolchain.

**The only viable path for Leopard is the network backend.** Leopard's
`classic_launcher` connects over TCP to a host running `classic_launcher_host.py`,
transfers the Classic app file, and the host launches it via Systemless or
Classetta.

Set on Leopard:
```bash
export CLASSATTA_BACKEND=host
export CLASSATTA_BACKEND_HOST=<your-host-ip>
export CLASSATTA_BACKEND_PORT=19842
```

### Modern macOS (Golden Gate / Tahoe / Sonoma / Ventura) — Local + Network

Both Classetta and Systemless run natively. The host listener
(`classic_launcher_host.py`) can also run as a KeepAlive launchd agent to serve
Leopard guests.

### Backend selection (universal)

Set `CLASSATTA_BACKEND` environment variable (works on all platforms):
- `classetta` — Python macrt local backend
- `systemless` — Rust systemless local backend (native PPC on PPC hosts)
- `host` — connect to `CLASSATTA_BACKEND_HOST:CLASSATTA_BACKEND_PORT`
- `auto` (default) — prefers Systemless if available, else Classetta

## Components

| File | Purpose |
|------|---------|
| `classic_launcher.c` | Backend launcher — local or network backend |
| `classic_launcher` | Built binary |
| `ls_interpose.c` | Launch Services interposer — catches `-10828` |
| `ls_interpose.dylib` | Built dylib, inject via `DYLD_INSERT_LIBRARIES` |
| `classic_launcher_host.py` | Host-side TCP listener (receives app files, launches emulator) |
| `classic_setup.sh` | Install/uninstall/test script |
| `com.classetta.classicfinder.plist` | Launchd agent — auto-injects Finder with interposer |
| `com.classetta.launcherhost.plist` | Launchd agent — runs host listener (KeepAlive) |

## Backend selection

Set `CLASSATTA_BACKEND` environment variable:

- `classetta` — Python macrt (works on any macOS, 68K + PPC)
- `systemless` — Rust systemless (native PPC on PPC hosts, faster)
- `host` — connect to `CLASSATTA_BACKEND_HOST:CLASSATTA_BACKEND_PORT`
- `auto` (default) — prefers Systemless if available, else Classetta

For network backend (Leopard → host):
- `CLASSATTA_BACKEND=host`
- `CLASSATTA_BACKEND_HOST=<host-ip>` (default: 127.0.0.1)
- `CLASSATTA_BACKEND_PORT=19842` (default: 19842)

## Build

```bash
cd /Users/ludgates/Projects/Classic

# Build the launcher backend
gcc -o classic_launcher classic_launcher.c -framework CoreFoundation

# Build the LS interposer dylib
gcc -dynamiclib -o ls_interpose.dylib ls_interpose.c \
    -framework CoreFoundation -framework CoreServices
```

## Install (host)

```bash
# Install binaries to user directories
mkdir -p ~/bin ~/lib ~/Library/LaunchAgents
cp classic_launcher ~/bin/classic_launcher
cp ls_interpose.dylib ~/lib/ls_interpose.dylib
cp com.classetta.classicfinder.plist ~/Library/LaunchAgents/
cp com.classetta.launcherhost.plist ~/Library/LaunchAgents/

# Start the host listener (receives launch requests from Leopard guests)
launchctl load ~/Library/LaunchAgents/com.classetta.launcherhost.plist
```

## Install (Leopard PPC guest)

```bash
# Copy classic_launcher.c and ls_interpose.c to Leopard, then compile:
gcc -o classic_launcher classic_launcher.c -framework CoreFoundation
gcc -std=c99 -dynamiclib -o ls_interpose.dylib ls_interpose.c \
    -framework CoreFoundation -framework CoreServices

# Install to ~/bin and ~/lib, then activate Finder integration:
DYLD_FORCE_FLAT_NAMESPACE=1 DYLD_INSERT_LIBRARIES="$HOME/lib/ls_interpose.dylib" killall Finder
```

On Leopard, set the network backend environment variables:
```bash
export CLASSATTA_BACKEND=host
export CLASSATTA_BACKEND_HOST=<host-ip>
export CLASSATTA_BACKEND_PORT=19842
```

## Activate Finder integration (host)

```bash
DYLD_FORCE_FLAT_NAMESPACE=1 \
DYLD_INSERT_LIBRARIES="$HOME/lib/ls_interpose.dylib" \
killall Finder
```

Or load the launchd agent:

```bash
launchctl load ~/Library/LaunchAgents/com.classetta.classicfinder.plist
```

## Test

```bash
./classic_setup.sh test
```

To manually test a Classic app launch:

```bash
# Local backend
CLASSATTA_BACKEND=classetta ./classic_launcher /path/to/ClassicApp.bin
CLASSATTA_BACKEND=systemless ./classic_launcher /path/to/ClassicApp.bin

# Network backend (Leopard → host)
CLASSATTA_BACKEND=host CLASSATTA_BACKEND_HOST=<host-ip> ./classic_launcher /path/to/ClassicApp.bin
```

## How the (/) overlay is suppressed

When Finder tries to open a Classic app, Launch Services returns
`-10828` (kLSNoClassicEnvironmentErr). The interposer catches this,
launches the app via the emulator backend, and returns `noErr` to
Finder. Finder then believes the app can open and stops showing the
`(/)` prohibition overlay.

## Prerequisites

- **Classetta**: Python 3.14 + macrt package
- **Systemless**: `brew install benletchford/tap/systemless`
- **Build tools**: Xcode command line tools (gcc)

## Limitations

- The emulator runs in its own window (not integrated into Finder's blue box)
- Dock icon integration depends on the backend (Systemless supports it natively)
- PPC native execution in Systemless requires a PPC host
- Leopard PPC requires a host machine running the emulator backend (network mode)
- This is a userspace solution — no kernel extensions, no TBE modifications

## Related

- `CLASSIC_LEOPARD_ANALYSIS.md` — TBE on Leopard crash analysis (blocked)
- `CLASSICLAUNCH_STATUS.md` — Previous TBE/CPS approach status

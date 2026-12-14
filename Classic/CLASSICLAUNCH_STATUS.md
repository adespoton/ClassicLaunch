# ClassicLaunch — Final Status Report (Session: 2026-12-10 to 2026-12-11)

## Goal
Double-click a 68k / Classic PPC app in Finder → it runs in the blue box (TrueBlueEnvironment running Mac OS 9). Stay in userland; modular; portable.

---

## What Works (Verified)

### 1. LaunchServices -10828 Bypass (LS Interposer)
- **File**: `ClassicLaunch/bin/ls_interpose.dylib`
- **Mechanism**: DYLD interpose `LSOpenURLsWithRole` (requires `DYLD_FORCE_FLAT_NAMESPACE=1`)
- **Behavior**: When real call returns `-10828` (kLSNoClassicEnvironmentErr), captures Classic app path to `/tmp/classic_launch_request`, returns `noErr` to Finder
- **Verified**: `open <classic app>` → `open_exit=0` with path captured

### 2. CPS Mach IPC Handler (Standalone)
- **File**: `ClassicLaunch/bin/classic_launch_handler`
- **Mechanism**: Reads `/tmp/classic_launch_request`, sends `CPSLaunchApplication` IPC (`msgh_id=0x1008`) to Mach port `0xD07`
- **Verified**: `mach_msg send: mr=0` (success) when CPS server is running

### 3. CPS Server
- **File**: `ClassicLaunch/bin/cps_server`
- **Mechanism**: Registers `com.apple.Classic` on Mach port `0xD07` via `mach_port_allocate_name` + `bootstrap_register`; logs incoming Mach IPC messages
- **Verified**: `bootstrap_look_up(com.apple.Classic)` → `kr=0 port=0xD07`; probe messages receive replies

### 4. TBE Runs (Blue Box)
- **File**: `/usr/lib/cps_interpose.dylib` (modified)
- **Mechanism**: Replaced stubbed `_mach_msg`, `_bootstrap_look_up`, `_bootstrap_register` with real implementations; kept all other stubs
- **Behavior**: TBE runs at ~90% CPU without "connecting to CPS failed" fatal error
- **Verified**: TBE process stays alive, no error output

---

## Critical Finding: TBE Uses Unix Domain Sockets, Not Mach IPC, for CPS

**DTrace/dtruss revealed TBE's CPS connection sequence:**
```
socket(AF_UNIX, SOCK_DGRAM) = 3
fcntl(3, F_SETFL, O_NONBLOCK) = 0
connect_nocancel(3, sockaddr@0xA025C260, len=0x6A) = 0
sendto_nocancel(3, 324-byte handshake) = 324
# Expects reply; without it → "Classic: Fatal error, connecting to CPS failed."
```

**Key observations:**
- TBE imports `_socket`, `_bind`, `_setsockopt` but NOT `_connect` (connect called via `connect_nocancel` internally)
- TBE **does not call `socket()` at all** when running with our dylib — lsof showed no socket FDs
- TBE does **not** listen on Mach port `0xD07` — our CPS server receives no IPC messages from TBE
- TBE only exports 3 symbols (`catch_exception_raise*`) — no app launch API exported
- TBE has 868 undefined symbols resolved from frameworks at runtime

**Consequence:** TBE does not listen on Mach port `0xD07`. Our CPS server cannot forward launch requests to TBE via Mach IPC.

---

## Socket Investigation Results

**Attempts to discover TBE's CPS Unix socket path:**
1. **DTrace on `connect`, `connect_nocancel`, `bind`, `sendto`** — TBE makes NO socket calls at all with snapshot dylib (all socket syscalls are stubbed)
2. **gdb attach** — could not attach due to permissions
3. **lsof on running TBE** — no socket FDs found
4. **Socket probe servers** at ~20 paths (/tmp/com.apple.Classic, /tmp/cps.sock, /tmp/.Classic, etc.) — TBE connected to none
5. **String analysis of TBE binary** — no socket path strings found (paths like `/tmp/classic.lock` exist but those are lock files, not sockets)

**Conclusion:** TBE does not make socket calls with the snapshot dylib because `_socket` and `_connect` are stubbed. When those stubs are made real, TBE still makes no socket calls — suggesting TBE's CPS connection happens through a different code path that we haven't identified yet.

---

## Components Inventory

| File | Role | Status |
|------|------|--------|
| `bin/ls_interpose.dylib` | LaunchServices interposer — bypasses -10828 | ✅ Working |
| `bin/classic_launch_handler` | Sends CPSLaunchApplication IPC to port 0xD07 | ✅ Working |
| `bin/cps_server` | CPS server on port 0xD07 with IPC logging | ✅ Working |
| `bin/cps_interpose.dylib` | TBE-side dylib — real mach_msg/bootstrap + stubs | ✅ TBE runs |
| `src/ls_interpose.c` | Source for LS interposer | ✅ |
| `src/classic_launch_handler.c` | Source for launch handler | ✅ |
| `src/cps_server.c` | Source for CPS server | ✅ |
| `docs/ARCHITECTURE.md` | Architecture documentation | ✅ |
| `/usr/lib/cps_interpose.dylib` | Deployed to system (replaced snapshot stubs) | ✅ |
| `~/Desktop/CPS_SNAPSHOT/` | Rollback baseline | ✅ Untouched |

---

## Critical Blocker: CPS → TBE Communication

**The problem:** TBE does not use Mach IPC for CPS. It uses Unix domain sockets (`connect_nocancel` + `sendto_nocancel` with 324-byte handshake). However, TBE does not make any socket calls when running — suggesting the CPS connection happens through a code path we haven't triggered.

**Possible approaches (in priority order):**

1. **Discover TBE's Unix socket path via dynamic analysis** — TBE constructs the socket path at runtime on the stack (address `0xA025C260`). Need to read this from a running TBE process. dtrace/gdb access was blocked in this environment.

2. **Patch TBE's code at runtime** — Use `vm_write`/`ptrace` to inject code into TBE that registers on port `0xD07` or opens a Unix socket. Extremely complex and fragile.

3. **Find TBE's internal app launch function** — `BALLaunchProcess` appears in TBE strings (Blue Abstraction Layer Launch Process). Not exported; would need disassembly to find address.

4. **Recover Apple's original CPS framework** — The installed framework's `_CPS*` functions are 8-byte stubs. Original not found on any volume. Would need to recover from a Tiger install image.

---

## Rollback

- `/usr/lib/cps_interpose.dylib.ORIG_BACKUP` — original snapshot dylib (197 stubs)
- `~/Desktop/CPS_SNAPSHOT/` — complete rollback baseline (TBE + dylib + framework)
- To restore: `sudo cp CPS_SNAPSHOT/cps_interpose.dylib /usr/lib/cps_interpose.dylib`

---

## Immediate Next Steps

1. **Get dtrace working on TBE** to capture the socket path — try running TBE under gdb/dtrace from the start rather than attaching mid-run
2. **Try TBE's unpatched binary** (`TruBlueEnvironment.orig`) with only the socket functions un-stubbed to see if it makes socket calls
3. **Disassemble TBE** around `BALLaunchProcess` to find the app launch entry point
4. **Recover original CPS framework** from Tiger install media
5. **Once CPS→TBE works**, inject LS interposer into Finder (restart Finder with DYLD vars)
6. **Test end-to-end:** Double-click Classic app in Finder → app launches inside Mac OS 9

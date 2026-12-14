# Classic on Leopard PPC — Analysis

Status as of 2026-12-13. Companion to `CLASSICLAUNCH_STATUS.md`.

## 0. Scope and goals

1. **Route launches by app type** — double-click any app in Finder; detect whether it is
   Classic (Mac OS 9 CFM/PEF), Carbon, or modern; route Classic to the blue box, others to
   normal Launch Services.
2. **Fully implement Classic on Leopard** — make TruBlueEnvironment (TBE) boot the 68k/PPC
   emulator and run Classic apps, double-clickable from Finder.
3. **Generic emulated-process framework** — any emulated app (Classic, Systemless, BSNG,
   other) launches from Finder/Dock and appears as a normal macOS process with Dock icon
   and menu bar, with the emulator core swappable.

Layer ownership (where each invariant belongs):

| Concern | Owner |
|---|---|
| Which environment runs an app | Launch Services + an app-type router (interposer/daemon) |
| Classic process registration, PSN, Apple Events | TBE's CPS layer (CGS/WindowServer Mach connection) |
| 68k CPU + Mac OS ROM execution | Emulator core inside TBE (`__BLUE*` segments) |
| Windows, Dock icon, menu bar | WindowServer / CoreGraphics + Finder/Dock (native) |

The emulator core is the piece we want swappable; CPS registration and launch routing must
stay independent of it.

## 1. Environment

- Two VMs run simultaneously. All guest commands go through
  `python3 /Users/ludgates/Projects/Ptolemy/tools/agentctl.py --socket ~/.ptolemy-agent/window.<pid>`.
  Re-check `~/.ptolemy-agent/` for current PIDs (last used: Tiger `59580`, Leopard `59871`).
- Leopard: 10.5.8 PPC, user `osx105`, sudo password `osx105`. Tiger: 10.4.11 PPC, user
  `osx104`, sudo password `osx104`.
- `ptolemy://` URIs need `?token=<token>`; get token via AppleScript `tell application
  "Ptolemy" to get token` (never printed).
- Guest Python is 2.5 (`/usr/bin/python2.5`); no `bytes()`/`:=`; use `array.tostring()`.
  PPC disassembly only via guest `otool -tV`. `--put` never overwrites (publishes `<name> 2.<ext>`).
- Rollback baseline: `/Users/osx105/Desktop/CPS_SNAPSHOT/` on Leopard; pristine TBE at
  `TruBlueEnvironment.orig`.

## 2. TBE identity — the decisive finding

TBE is **byte-identical on Tiger and Leopard**:

```
MD5 (Tiger   .../TruBlueEnvironment)      = 65ddf692585f939b174c7df0f1251e86
MD5 (Leopard .../TruBlueEnvironment.orig) = 65ddf692585f939b174c7df0f1251e86
```

Both are 604400 bytes, same `__TEXT` vmaddr `0x5e002000`, same linked libraries (same
compatibility/current versions), same `MacOSROM` (`36d73513b30c3759104b08d931ac9d49`,
1975288 bytes, signature `prcl`). Therefore **every crash difference is caused by a
system/API behavior difference between 10.4 and 10.5, not by TBE code or ROM data.**

## 3. Patches applied and what they affect

All guest paths below are under the Classic Startup app unless noted.

### 3.1 TBE CPS cave (v14) — `TruBlueEnvironment`

Code cave at file offset 4384 (VA `0x5e003120`), fmt string at file offset 6000
(VA `0x5e003770`), built from `/Users/osx105/Desktop/cave_v14.{s,o,bin}` (host source
`/tmp/cave_z.s`). Cave symbol offsets: `parse_psn=0`, `logval=0x108`, `reg_with_server=0x14c`.

| VA | Patch | Effect |
|---|---|---|
| `0x5e04edd8`, `0x5e04fe04`, `0x5e056990` | `bl parse_psn` cave | parse `-psn_hi_lo` from argv global `0x5e092004` (argc `0x5e092000`) |
| `0x5e04ee58` | `li r3,0` | `CPSRegisterChild` returns success |
| `0x5e04edd0` | `nop` | skip `CPSSetNotifications` |
| `0x5e04edc0` | `bl reg_with_server` cave | internal `__CPSRegisterWithServer(flavour,&psn,pid,NULL)` via public lazy cell `0x5e07e41c` + delta `-0xe2ed8`; `getpid` stub `0x5e07c72c` |
| DST cave `0x5e0030f4`; sites `0x5e014144`,`0x5e01421c` | return `f1=0.0` (+`bl`) | stub `__CFTimeZoneGetNextDSTSwitch` (absent on Leopard) |

Result with direct launch: `[CAV] P 00000000`, `[CAV] H … L …`, `[CAV] I 00000000`
(internal registration returns 0), then non-fatal `failed to register … for Apple Events,
err: -600`.

### 3.2 TBE experimental idle patches (unproven — not part of baseline)

Applied during spinning experiments, **must be removed before attributing crashes**:

| VA | Patch | Effect |
|---|---|---|
| `0x5e04edc0` | `li r3,0` | skip internal register call |
| `0x5e04edc4` | `blr` / `nop` | skip next call |
| `0x5e04edc8` | `b -4` | infinite loop at register site |
| `0x5e006bbc` | `blr` | skip emulator call |
| `0x5e07e41c` | `li r3,0; blr` | short-circuit public register stub |
| `0x5e0039c0` | `li r3,0; b -4` (2-instr loop) | idle at `_start` — TBE spins ~99% CPU, stays resident |

**Branch encoding note:** a self-loop is `0x4bffffff` only with AA=0/LK=0; the verified
2-instruction loop is `li r3,0` at PC and `0x4bfffffc` (`b PC-4`) at PC+4. `0x4bffffff`
at `0x5e00c7ec` branched to `0xfffffffc` and crashed — do not reuse.

### 3.3 Classic Startup (`MacOS/Classic Startup`)

- Restored to `ClassicStartup.patched2` + launch-flags-zeroed:
  `0xe084 li r5,0` (was `0x200`), `0xe088 li r6,0` (was `0x400`) — avoids CG window
  creation; resolved `postWindowDidMove` Bus error (`dar=0x204`, `r30=0x200`).
- 4 CPS call sites → `li r3,-600` (`0x3860fda8`): `CPSGetNextProcess` `0x9008`,
  `CPSGetProcessInfo` `0x95a8`, loop-B `CPSGetNextProcess` `0xe814`,
  `CPSFindProcessByExecutablePath` `0xe03c`. Backup `ClassicStartup_binary.orig`.
- Removed `LSEnvironment` DYLD injection from `Info.plist`, `lsregister -kill -r` — fixed
  LS `-10828` spin.
- CS launch site `0xe094`: `CPSLaunchApplication(path,len+1,r5,r6,r7=0,len)`.

### 3.4 CoreGraphics (Leopard)

ppc slice of `CoreGraphics` (file base `0x1000`, `__TEXT` vmaddr 0). Requires
`update_dyld_shared_cache -force` after edits.

| VA | Patch | Effect |
|---|---|---|
| cave `0x55abc0` | `li r0,0; stw r0,0x58(r1); b 0x153874` | zero uninitialized AEDesc field `0x58(r1)` on skip paths |
| `0x15384c` `419e0028`→`419e7374`; `0x15386c` `409e0008`→`409e7354` | redirect `beq` to cave | PBLaunch skip path |
| `0x15ab88` `beq cr2`→`b 0x15ac28` (`0x48000027`) | skip invalid-window deref in `postWindowDidMove` |
| `0x153884` `li r3,0x3e9`→`li r3,0` | validation failure returns success not `1001` |

Reverted dead ends: `_LSOpenApplication` bypass at `0x15387c`/`0x153880` (caused CS hang
on dead bootstrap port); `mach_msg` timeout `0x6e42c` `0x38c0003c` (invalid port still
returns immediately).

### 3.5 Launch Services interposer (built, handler path dead)

`~/Desktop/ClassicLaunch/bin/ls_interpose.dylib` from `src/ls_interpose.c`: catches
`LSOpenURLsWithRole` returning `-10828` (`kLSNoClassicEnvironment`), writes
`/tmp/classic_launch_request`, logs `/tmp/classic_launch.log`, returns `noErr`. Verified:
`DYLD_FORCE_FLAT_NAMESPACE=1 DYLD_INSERT_LIBRARIES=... open ".../Apple System Profiler"`
→ `OPEN=0`. Nothing consumes the request file yet (see §5).

## 4. Item 1 — 68k emulator crash: complete root-cause analysis

### 4.1 Reproduction

With v14 CPS cave applied but no _start loop and no emulator skip, TBE launched via
`open` crashes:

```
Classic[14463]: blue_handle_exception: unhandled exception inside the BAL.
Classic[14463]: exception for thread 0x10b of task 0x807: exc_type=0x5 code[0]=0x1 code[1]=0x6806e940 flavor=1
Classic[14463]: dsisr: 40000000  dar: 68ffee30  exp: 00000007
Classic[14463]: pc: 6806e940 ccr: 22400224 lr: 5e04edc4 ctr: 6806e940 msr: 0002f030
Classic[14463]:  r4: 5e04eda8  r5: 6e707574  r6: 41757849  r7: 73736963  r8: 2f436c61
Classic[14463]: stack: 5e006bbc -> 5e004064 -> 5e003b5c -> 5e0039fc -> 0
```

r5-r8 spell /Cla+ssic+AuxI+nput. Handler at 0x5e00c7ec; crash chain:
main 0x5e003a00 -> 0x5e003b5c -> 0x5e004064 -> bl 0x5e04ed60 at 0x5e006bb8 ->
bl _CPSRegisterWithServer at 0x5e04edc0 -> cave -> emulator.

The faulting PC 0x6806e940 contains twi 31,r31,16 — an unconditional PowerPC trap
(TO=31 = trap always). On Tiger this trap is caught by TBE's Mach exception handler;
on Leopard it is not caught, causing blue_handle_exception -> SIGABRT.

### 4.2 Why the trap isn't caught on Leopard — two compounding causes

Cause A — CGS/WindowServer returns "Classic not available" on Leopard.

TBE's main calls CPSRegisterWithServer, which internally calls __CPSRegisterWithServer.
This path (at 0x5e04ed60) calls 0x5e056c0c (init) then _CPSRegisterWithServer stub
at 0x5e07e41c. The CGS/WindowServer CPS service is dead on Leopard (kr=1102,
bootstrap port com.apple.Classic dead). This causes TBE's state field at offset 0x1c
to be non-zero, which gates the VM re-mapping.

Cause B — VM re-mapping is gated by *(state_struct + 0x1c), non-zero on Leopard.

At 0x5e055440: lwz r7,0x1c(r3); cmpwi cr6,r7,0x0; bne+ cr6,0x5e055450 — if field 0x1c
is non-zero, TBE skips the VM re-mapping function at 0x5e058930. On Tiger field 0x1c
== 0, so re-mapping runs; on Leopard it's skipped.

Inside 0x5e058930 there's a second gate at 0x5e05895c (bne 0x5e058cec) and another
at 0x5e058968 (bgt 0x5e058cec).

The re-mapping function (0x5e058930 -> 0x5e058b14) does:
vm_allocate (0x5e058b60) -> mach_make_memory_entry (0x5e058b7c) -> vm_allocate
(0x5e058b90) -> vm_deallocate (0x5e058ba0) -> loop vm_map (0x5e058c00).
These MIG calls back the __BLUE* segments with real memory.

### 4.3 Tiger vs Leopard memory map (definitive)

Tiger TBE running Classic (vmmap):

| Segment | Range | Prot | SM | Tiger? | Leopard? |
|---|---|---|---|---|---|
| __BLUEMEM | 0x0–0x8000000 | rwx | PRV | backed | NUL |
| __BLUEMEM | 0x8000000–0x40000000 | --- | NUL | | NUL |
| __BLUEEMU | 0x68000000–0x68060000 | r-- | PRV | | NUL |
| __BLUEEMU | 0x68060000–0x68100000 | r-x | PRV | emulator code | NUL |
| __BLUEPEP2 | 0x68ffe000–0x69000000 | rw- | PRV | fault addr backed | NUL |
| __BLUEROM | 0xffc00000–0xfff00000 | r-- | PRV | | NUL |

Leopard: all __BLUE* segments remain SM=NUL (dyld initial state, not re-mapped).

### 4.4 Why forcing re-mapping on Leopard fails

I tested patching both gate branches (0x5e055448, 0x5e05895c -> nop) to force the
VM re-mapping to run on Leopard. Result: TBE exits before opening the ROM (dtruss
ends at getattrlist, ~267 lines vs 601 for the crashing version). Two reasons:

1. vm_allocate at address 0 is blocked on Leopard. I verified with a test program:
   - vm_allocate(ANYWHERE, 0x4000) -> success (0xd000)
   - vm_allocate(fixed 0x0, 0x4000) -> KERN_INVALID_ADDRESS (3)
   - vm_allocate(fixed 0x68000000, 0x200000) -> success (0)
   - vm_allocate(fixed 0x68ffe000, 0x2000) -> success (0)

   Tiger allowed mapping at address 0; Leopard does not (NULL page protection).
   TBE's __BLUEMEM segment requests 1 GB at vmaddr 0x0. When the re-mapping calls
   vm_allocate at address 0, it fails, and TBE doesn't handle the error gracefully.

2. The twi trap at 0x6806e940 isn't caught. Even when memory is mapped, the
   unconditional twi trap requires TBE's Mach exception handler (installed via
   task_set_exception_ports at 0x5e00cb54). If the CGS call fails on Leopard, the
   exception handler may not be installed, so the trap crashes the process.

### 4.5 Experiments attempted (all failed to fix the crash)

| Approach | Result |
|---|---|
| v14 CPS cave only | Gets past CPS (I=0), but crashes at twi trap (dar 0x68ffee30) |
| Gate-1-only nop (0x5e055448) | Early exit before ROM open |
| Both gate nops (0x5e055448 + 0x5e05895c) | Early exit before ROM open |
| Combined v14 cave + both gate nops | Early exit before ROM open |
| vm_protect call-site nop (9 sites) | Broke startup |
| premap dylib (vm_deallocate+vm_allocate all __BLUE* segments) | All segments remapped successfully, but TBE still crashes (RC=11 SIGSEGV) |
| gdb breakpoints at mapping helper | gdb interferes with Mach exceptions; process "exits normally" |

### 4.6 Conclusion for item 1

The emulator crash cannot be fixed in userspace alone. Two Leopard-specific barriers:

1. Kernel blocks vm_allocate at address 0 — TBE's __BLUEMEM requires 1 GB at vmaddr 0x0,
   which Leopard rejects (KERN_INVALID_ADDRESS). Tiger allowed it. This is a
   security/NULL-page protection change in 10.5.

2. twi trap at 0x6806e940 unhandled — TBE's Mach exception handler (via
   task_set_exception_ports) is not installed or doesn't catch the trap on Leopard.

Fixing item 1 requires one of:
- A kernel extension or dyld interposer that allows vm_allocate at address 0 on Leopard
- Patching TBE's exception handler setup to work on Leopard
- Replacing the emulator core entirely (goal 3) with one that doesn't depend on
  Tiger-specific infrastructure

Leopard TBE is currently restored to pristine (MD5 = 65ddf692585f939b174c7df0f1251e86,
matching Tiger). No experimental patches are installed.

## 5. Remaining work / next moves

**Item 1 is BLOCKED** on Leopard-specific kernel differences (see §4.6). It cannot be
fixed with userspace TBE patches alone. Two unblocking paths:

- **Path A (userspace, goal 3):** Replace the emulator core entirely with one that
  doesn't depend on Tiger-specific `__BLUE*` memory layout or address-0 mapping. Define
  the emulator-core seam (`emu_init`, `emu_run_app`, `emu_get_psn`, `emu_poll_events`)
  so CPS/launch routing is independent of the core; then Systemless/BSNG can be swapped
  in. This is the most viable userspace path.
- **Path B (kernel-level):** A kext or dyld interposer that allows `vm_allocate` at
  address 0 on Leopard, plus fixing TBE's exception handler setup. Requires kernel
  development — outside the "userland as much as possible" preference.

Once item 1 is unblocked:

2. **Launch delivery (goal 1/2):** `_CPSLaunchApplication` is `private_extern` in Leopard
   CG (cannot be called externally); bootstrap port `com.apple.Classic` is dead (`kr=1102`).
   Either make CS launch succeed in-process or reconstruct the CGS/WindowServer CPS service
   message TBE's `_CPSDequeueServiceReq` loop (`0x5e04e480`/`0x5e0558ec`) accepts. Wire the
   LS interposer to it; test `open ".../Apple System Profiler"` → TBE RSS/CPU growth.

3. **Cleanup:** consolidate Desktop scratch; keep `CPS_SNAPSHOT/`; decide fate of stale
   `v1test`–`v13test`/`trace*` copies and the reverted CG timeout/LSOpen patches.

## 6. Dead ends (do not repeat)

Mach port `0xD07`; Unix-socket CPS; appending a `__TEXT` page; segment-search nop caves;
`CPSGetCurrentProcess` sentinel `{0,2}`; `com.apple.Classic` bootstrap port; Tiger-style
standalone `CPSRegisterWithServer` (returns `1003`); infinite `mach_msg` timeout alone;
replacing TBE epilogue with sleep cave (exit/abort); CG `_LSOpenApplication` bypass; wrong
self-loop encoding `0x4bffffff` at a non-aligned PC; forcing VM re-mapping gates on Leopard
(crashes early — `vm_allocate` at address 0 blocked by KERN_INVALID_ADDRESS); `premap` dylib
(vm_deallocate+vm_allocate all __BLUE* segments — segments remap but trap still unhandled);
`vm_protect` call-site nop (broke startup).

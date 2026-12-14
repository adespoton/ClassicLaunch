#!/bin/bash
# universal_install.sh — ClassicLaunch Universal Installer
#
# Works on:
#   • Modern macOS (Apple Silicon arm64, macOS 11+)
#   • Intel macOS (x86_64, Snow Leopard 10.6 through macOS 11)
#   • Leopard PPC (10.5.x, PowerPC)
#   • Tiger PPC (10.4.x, PowerPC)
#
# Pre-compiled binaries are included for each architecture — no compiler
# needed on the target system.
#
# Usage: ./universal_install.sh [install|uninstall|test] [backend]
#   backend: classetta | systemless | host | auto   (default: auto)

set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REAL_HOME="$HOME"

# Detect architecture and OS
OS_NAME=$(uname -s)
OS_REL=$(uname -r)
OS_ARCH=$(uname -p)

# Map to package architecture directory
if [ "$OS_ARCH" = "arm" ] || [ "$OS_ARCH" = "arm64" ]; then
    PKG_ARCH="arm64"
elif [ "$OS_ARCH" = "i386" ] || [ "$OS_ARCH" = "x86_64" ]; then
    PKG_ARCH="x86_64"
elif echo "$OS_REL" | grep -q "^9\."; then
    PKG_ARCH="ppc-leopard"
elif echo "$OS_REL" | grep -q "^8\."; then
    PKG_ARCH="ppc-tiger"
else
    PKG_ARCH="x86_64"  # fallback
fi

INSTALL_BIN="$HOME/bin"
INSTALL_LIB="$HOME/lib"
INSTALL_LIBEXEC="$HOME/libexec"
INSTALL_AGENTS="$HOME/Library/LaunchAgents"
SRC_DIR="$SCRIPT_DIR"

is_leopard=0
is_tiger=0
is_modern=0
is_intel_classic=0
if echo "$OS_REL" | grep -q "^9\."; then
    is_leopard=1
elif echo "$OS_REL" | grep -q "^8\."; then
    is_tiger=1
elif echo "$OS_REL" | grep -Eq "^(1[0-4])\."; then
    # Darwin 10-14 = macOS 10.6-10.10 (Intel, pre-SIP)
    is_modern=1
    is_intel_classic=1
elif echo "$OS_REL" | grep -Eq "^(2[0-9]|1[5-9])\."; then
    is_modern=1
fi

echo "============================================================"
echo "  ClassicLaunch Universal Installer"
echo "============================================================"
echo "OS:      $OS_NAME $OS_REL"
echo "Arch:    $OS_ARCH -> package arch: $PKG_ARCH"
echo ""

if [ $is_tiger -eq 1 ]; then
    echo "Detected: Tiger PPC (10.4.x)"
elif [ $is_leopard -eq 1 ]; then
    echo "Detected: Leopard PPC (10.5.x)"
elif [ $is_modern -eq 1 ]; then
    echo "Detected: Modern macOS ($OS_REL)"
else
    echo "WARNING: Unrecognized OS version. Proceeding anyway."
fi

echo ""

# Helper: substitute $HOME in plist template with real path
install_plist() {
    local src="$1"
    local dst="$2"
    sed "s|\$HOME|$REAL_HOME|g" "$src" > "$dst"
    chmod 644 "$dst"
}

# ------------------------------------------------------------------
# install
# ------------------------------------------------------------------
if [ "${1:-install}" = "install" ]; then

    # --- Create install directories ---
    mkdir -p "$INSTALL_BIN" "$INSTALL_LIB" "$INSTALL_LIBEXEC" "$INSTALL_AGENTS"

    # --- Copy pre-compiled binaries for this architecture ---
    echo "=== Installing binaries ($PKG_ARCH) ==="
    cp "$SRC_DIR/bin/$PKG_ARCH/classic_launcher" "$INSTALL_BIN/classic_launcher"
    chmod 755 "$INSTALL_BIN/classic_launcher"
    echo "  Installed: $INSTALL_BIN/classic_launcher"

    cp "$SRC_DIR/bin/$PKG_ARCH/classic_launcher_host" "$INSTALL_BIN/classic_launcher_host"
    chmod 755 "$INSTALL_BIN/classic_launcher_host"
    echo "  Installed: $INSTALL_BIN/classic_launcher_host"

    # --- Copy ls_interpose.dylib (Leopard PPC and Intel macOS 10.6-10.10, where SIP is not present) ---
    echo "=== Installing Launch Services interposer ==="
    if [ $is_leopard -eq 1 ] || [ $is_intel_classic -eq 1 ]; then
        cp "$SRC_DIR/lib/$PKG_ARCH/ls_interpose.dylib" "$INSTALL_LIB/ls_interpose.dylib"
        chmod 755 "$INSTALL_LIB/ls_interpose.dylib"
        echo "  Installed: $INSTALL_LIB/ls_interpose.dylib"
        echo "  Relaunching Finder with interposer..."
        DYLD_FORCE_FLAT_NAMESPACE=1 DYLD_INSERT_LIBRARIES="/ls_interpose.dylib" killall Finder 2>/dev/null || true
    else
        echo "  Skipping ls_interpose.dylib (not supported on this OS — Leopard PPC or Intel 10.6-10.10 only)"
    fi

    # --- Copy host listener script ---
    echo "=== Installing host listener script ==="
    cp "$SRC_DIR/libexec/classic_launcher_host.py" "$INSTALL_LIBEXEC/classic_launcher_host.py"
    chmod 755 "$INSTALL_LIBEXEC/classic_launcher_host.py"
    echo "  Installed: $INSTALL_LIBEXEC/classic_launcher_host.py"

    # --- Platform-specific backend setup ---
    if [ $is_modern -eq 1 ]; then
        echo ""
        echo "=== Modern macOS backend setup ==="

        BACKEND="${2:-auto}"

        # Check Systemless
        if [ -x /opt/homebrew/bin/systemless ] || [ -x /usr/local/bin/systemless ]; then
            echo "  Systemless: FOUND (will be preferred backend)"
        else
            echo "  Systemless: NOT FOUND"
            echo "    Install with: brew tap benletchford/tap && brew install benletchford/tap/systemless"
        fi

        # Check Classetta / Python 3.14
        if [ -x /opt/homebrew/opt/python@3.14/bin/python3.14 ]; then
            echo "  Python 3.14: FOUND (Classetta backend available)"
        else
            echo "  Python 3.14: NOT FOUND"
            echo "    Install with: brew install python@3.14"
        fi

        # Install launchd agents
        echo ""
        echo "=== Installing launchd agents ==="

        # Host listener agent (KeepAlive — receives requests from Leopard guests)
        install_plist "$SRC_DIR/LaunchAgents/com.classetta.launcherhost.plist" "$INSTALL_AGENTS/com.classetta.launcherhost.plist"
        echo "  Installed: com.classetta.launcherhost.plist"

        # Load the host listener
        launchctl load "$INSTALL_AGENTS/com.classetta.launcherhost.plist" 2>/dev/null || true
        echo "  Host listener loaded (port 19842)"

        echo ""
        echo "=== To launch Classic apps ==="
        echo "  CLASSIC_BACKEND=systemless $INSTALL_BIN/classic_launcher /path/to/ClassicApp.bin"
        echo ""
        echo "=== Test ==="
        echo "  CLASSIC_BACKEND=$BACKEND $INSTALL_BIN/classic_launcher /path/to/ClassicApp.bin"

    elif [ $is_leopard -eq 1 ] || [ $is_tiger -eq 1 ]; then
        echo ""
        echo "=== PPC backend setup ==="
        echo "  No local emulator backend available on PPC macOS."
        echo "  Using network backend to remote host."
        echo ""
        echo "=== Installing launchd agent ==="
        install_plist "$SRC_DIR/LaunchAgents/com.classetta.classicfinder.plist" "$INSTALL_AGENTS/com.classetta.classicfinder.plist"
        echo "  Installed: com.classetta.classicfinder.plist"
        echo ""
        echo "=== To configure network backend ==="
        echo "  Edit ~/.zshrc or ~/.profile and add:"
        echo "    export CLASSIC_BACKEND=host"
        echo "    export CLASSIC_BACKEND_HOST=<your-host-ip>"
        echo "    export CLASSIC_BACKEND_PORT=19842"
        echo ""
        echo "=== Activating Finder integration ==="
        echo "  DYLD_FORCE_FLAT_NAMESPACE=1 DYLD_INSERT_LIBRARIES=\"$INSTALL_LIB/ls_interpose.dylib\" killall Finder"
    fi

    echo ""
    echo "============================================================"
    echo "  Installation complete!"
    echo "============================================================"

# ------------------------------------------------------------------
# uninstall
# ------------------------------------------------------------------
elif [ "$1" = "uninstall" ]; then
    echo "=== Uninstalling ClassicLaunch ==="

    # Unload launchd agents
    launchctl unload "$INSTALL_AGENTS/com.classetta.classicfinder.plist" 2>/dev/null || true
    launchctl unload "$INSTALL_AGENTS/com.classetta.launcherhost.plist" 2>/dev/null || true

    # Remove files
    rm -f "$INSTALL_BIN/classic_launcher"
    rm -f "$INSTALL_BIN/classic_launcher_host"
    rm -f "$INSTALL_LIB/ls_interpose.dylib"
    rm -f "$INSTALL_LIBEXEC/classic_launcher_host.py"
    rm -f "$INSTALL_AGENTS/com.classetta.classicfinder.plist"
    rm -f "$INSTALL_AGENTS/com.classetta.launcherhost.plist"

    echo "  Removed binaries and launchd agents"
    echo "  Uninstall complete"

# ------------------------------------------------------------------
# test
# ------------------------------------------------------------------
elif [ "$1" = "test" ]; then
    echo "=== Testing ClassicLaunch installation ==="

    if [ -x "$INSTALL_BIN/classic_launcher" ]; then
        echo "  classic_launcher: OK ($INSTALL_BIN/classic_launcher)"
    else
        echo "  classic_launcher: MISSING"
    fi

    if [ -x "$INSTALL_BIN/classic_launcher_host" ]; then
        echo "  classic_launcher_host: OK ($INSTALL_BIN/classic_launcher_host)"
    else
        echo "  classic_launcher_host: MISSING"
    fi

    if [ -f "$INSTALL_LIB/ls_interpose.dylib" ]; then
        echo "  ls_interpose.dylib: OK ($INSTALL_LIB/ls_interpose.dylib)"
    else
        echo "  ls_interpose.dylib: MISSING"
    fi

    if [ -f "$INSTALL_LIBEXEC/classic_launcher_host.py" ]; then
        echo "  classic_launcher_host.py: OK ($INSTALL_LIBEXEC/classic_launcher_host.py)"
    else
        echo "  classic_launcher_host.py: MISSING"
    fi

    if [ $is_modern -eq 1 ]; then
        if [ -x /opt/homebrew/bin/systemless ] || [ -x /usr/local/bin/systemless ]; then
            echo "  systemless: OK"
        else
            echo "  systemless: NOT FOUND"
        fi
        if [ -x /opt/homebrew/opt/python@3.14/bin/python3.14 ]; then
            echo "  python3.14 (Classetta): OK"
        else
            echo "  python3.14 (Classetta): NOT FOUND"
        fi
        if pgrep -f "classic_launcher_host" > /dev/null 2>&1; then
            echo "  host listener: RUNNING"
        else
            echo "  host listener: NOT RUNNING (launch it with launchctl load)"
        fi
    fi

    echo ""
    echo "=== Test complete ==="

else
    echo "Usage: $0 {install|uninstall|test} [backend]"
    echo "  backend: classetta | systemless | host | auto (default: auto)"
    exit 1
fi

#!/bin/bash
# classic_setup.sh — Deploy the Classic app launcher (Classetta/Systemless backend)
#
# Installs:
#   classic_launcher      — Backend that spawns Classetta or Systemless
#   ls_interpose.dylib    — Launch Services interposer (catches -10828)
#   com.classetta.classicfinder.plist — Launchd agent to auto-inject Finder
#
# Usage: sudo ./classic_setup.sh [install|uninstall|test]
#
# Backend selection: set CLASSATTA_BACKEND=systemless|classetta|auto
#   (default: auto — prefers Systemless for native PPC on PPC hosts)

set -e

INSTALL_DIR="/Users/ludgates/Projects/Classic"
LAUNCHD_DIR="$HOME/Library/LaunchAgents"
BACKEND_DEFAULT="auto"

case "${1:-install}" in
    install)
        echo "=== Installing Classic launcher ==="
        
        # Copy binaries
        cp "$INSTALL_DIR/classic_launcher" /usr/local/bin/classic_launcher
        chmod 755 /usr/local/bin/classic_launcher
        
        cp "$INSTALL_DIR/ls_interpose.dylib" /usr/local/lib/ls_interpose.dylib 2>/dev/null || {
            mkdir -p /usr/local/lib
            cp "$INSTALL_DIR/ls_interpose.dylib" /usr/local/lib/ls_interpose.dylib
        }
        chmod 755 /usr/local/lib/ls_interpose.dylib
        
        # Install launchd agent
        mkdir -p "$LAUNCHD_DIR"
        cp "$INSTALL_DIR/com.classetta.classicfinder.plist" "$LAUNCHD_DIR/"
        chmod 644 "$LAUNCHD_DIR/com.classetta.classicfinder.plist"
        
        echo ""
        echo "=== Installation complete ==="
        echo ""
        echo "To activate, reload Finder with the interposer:"
        echo "  DYLD_FORCE_FLAT_NAMESPACE=1"
        echo "  DYLD_INSERT_LIBRARIES=/usr/local/lib/ls_interpose.dylib"
        echo "  killall Finder"
        echo ""
        echo "Or load the launchd agent:"
        echo "  launchctl load $LAUNCHD_DIR/com.classetta.classicfinder.plist"
        echo ""
        echo "Backend: $BACKEND_DEFAULT (override with CLASSATTA_BACKEND=systemless|classetta)"
        ;;
        
    uninstall)
        echo "=== Uninstalling Classic launcher ==="
        launchctl unload "$LAUNCHD_DIR/com.classetta.classicfinder.plist" 2>/dev/null || true
        rm -f /usr/local/bin/classic_launcher
        rm -f /usr/local/lib/ls_interpose.dylib
        rm -f "$LAUNCHD_DIR/com.classetta.classicfinder.plist"
        echo "Done."
        ;;
        
    test)
        echo "=== Testing classic_launcher ==="
        if [ -x /usr/local/bin/classic_launcher ]; then
            echo "classic_launcher: OK"
        else
            echo "classic_launcher: NOT INSTALLED"
        fi
        if [ -f /usr/local/lib/ls_interpose.dylib ]; then
            echo "ls_interpose.dylib: OK"
        else
            echo "ls_interpose.dylib: NOT INSTALLED"
        fi
        if [ -x /opt/homebrew/bin/systemless ]; then
            echo "systemless: OK (at /opt/homebrew/bin/systemless)"
        else
            echo "systemless: NOT FOUND"
        fi
        if [ -x /opt/homebrew/opt/python@3.14/bin/python3.14 ]; then
            echo "python3.14: OK"
        else
            echo "python3.14: NOT FOUND"
        fi
        ;;
        
    *)
        echo "Usage: $0 {install|uninstall|test}"
        exit 1
        ;;
esac

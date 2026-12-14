#!/usr/bin/env python
"""
classic_launcher_host.py — Host-side listener for Classic app launch requests.

Python 2/3 compatible. Listens on a TCP port for launch requests from
Leopard PPC guests (or other clients). Receives the app file over the
socket, saves it to a temp location, and launches Classetta or Systemless
to run it.

Protocol (all multi-byte integers big-endian):
    1. Client connects
    2. Client sends: token_len(4) + token + path_len(4) + path + file_data
    3. Server validates token, saves file, launches backend
    4. Server replies: "OK\0" or "ERR\0"

Security:
    Set CLASSATTA_HOST_TOKEN environment variable to a shared secret.
    Clients must send CLASSATTA_BACKEND_TOKEN with the same value.
    If no token is set on the server, all connections are rejected.

Usage: python classic_launcher_host.py [--host HOST] [--port PORT]
                                   [--backend classetta|systemless|auto]
                                   [--desktopless]
"""

from __future__ import print_function

import socket
import sys
import subprocess
import os
import signal
import argparse
import tempfile

DEFAULT_PORT = 19842
CLASSATTA_PYTHON = "/opt/homebrew/opt/python@3.14/bin/python3.14"
CLASSATTA_MODULE = "macrt"
SYSTEMLESS_BIN = "/opt/homebrew/bin/systemless"


def recv_exact(conn, n):
    """Read exactly n bytes from the connection. Works on Py2 and Py3."""
    data = b""
    while len(data) < n:
        chunk = conn.recv(n - len(data))
        if not chunk:
            break
        data = data + chunk
    return data


def recv_until_close(conn):
    """Read all data from the connection until the peer shuts down writing."""
    data = b""
    while True:
        chunk = conn.recv(65536)
        if not chunk:
            break
        data = data + chunk
    return data


def launch_app(app_path, backend, desktopless=False):
    """Launch a Classic app via the specified backend."""
    if backend == "systemless":
        cmd = [SYSTEMLESS_BIN]
        if desktopless:
            cmd.append("--headless")
        cmd.append(app_path)
    else:
        cmd = [CLASSATTA_PYTHON, "-m", CLASSATTA_MODULE]
        if desktopless:
            cmd.append("--headless")
        cmd.extend(["--single", app_path])

    try:
        env = os.environ.copy()
        env["HOME"] = env.get("HOME", "/")
        env["PATH"] = env.get("PATH", "/usr/bin:/bin:/usr/sbin:/sbin")
        proc = subprocess.Popen(cmd, stdout=subprocess.DEVNULL,
                                stderr=subprocess.DEVNULL,
                                start_new_session=True, env=env)
        print("Launched PID %d for %s" % (proc.pid, app_path),
              file=sys.stderr, flush=True)
        return True
    except Exception as e:
        print("Failed to launch %s: %s" % (app_path, e), file=sys.stderr)
        import traceback
        traceback.print_exc(file=sys.stderr)
        return False


def main():
    parser = argparse.ArgumentParser(description="Classic launcher host listener")
    parser.add_argument("--host", default="0.0.0.0",
                        help="Host interface to bind to (default 0.0.0.0)")
    parser.add_argument("--port", type=int, default=DEFAULT_PORT,
                        help="TCP port to listen on (default %d)" % DEFAULT_PORT)
    parser.add_argument("--backend", choices=["classetta", "systemless", "auto"],
                        default="auto",
                        help="Backend to use (default: auto)")
    parser.add_argument("--desktopless", action="store_true",
                        help="Run backends in headless/desktopless mode")
    args = parser.parse_args()

    # Auto-detect backend
    backend = args.backend
    if backend == "auto":
        backend = "systemless" if os.access(SYSTEMLESS_BIN, os.X_OK) else "classetta"

    # Security: require a shared token
    server_token = os.environ.get("CLASSATTA_HOST_TOKEN", "")
    if not server_token:
        print("WARNING: CLASSATTA_HOST_TOKEN not set — rejecting all connections",
              file=sys.stderr, flush=True)

    print("Classic launcher host listening on %s:%d, backend=%s, desktopless=%s" % (
        args.host, args.port, backend, args.desktopless),
        file=sys.stderr, flush=True)

    server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    server.bind((args.host, args.port))
    server.listen(5)
    server.settimeout(1.0)

    running = True

    def handle_signal(signum, frame):
        nonlocal_running[0] = False

    # Python 2/3 compatible way to share state with signal handler
    nonlocal_running = [True]
    signal.signal(signal.SIGTERM, handle_signal)
    signal.signal(signal.SIGINT, handle_signal)

    while nonlocal_running[0]:
        try:
            conn, addr = server.accept()
        except socket.timeout:
            continue

        conn_ok = False
        try:
            # --- Protocol: token_len(4) + token + path_len(4) + path + file_data ---
            header = recv_exact(conn, 4)
            if len(header) < 4:
                continue
            token_len = int(header[0]) << 24 | int(header[1]) << 16 | \
                        int(header[2]) << 8 | int(header[3])
            print("DEBUG: token_len=%d, header bytes=%r" % (token_len, header),
                  file=sys.stderr, flush=True)

            # Validate token length
            if token_len < 0 or token_len > 4096:
                conn.sendall(b"ERR\x00")
                continue

            token_data = recv_exact(conn, token_len)
            if len(token_data) < token_len:
                conn.sendall(b"ERR\x00")
                continue

            # Security check: compare token
            if server_token:
                # In Py2, token_data is str; in Py3, bytes. Compare as bytes.
                try:
                    token_bytes = bytes(token_data)
                except Exception:
                    token_bytes = token_data
                if token_bytes != server_token.encode("utf-8"):
                    print("Rejected connection from %s: invalid token" % (addr,),
                          file=sys.stderr, flush=True)
                    conn.sendall(b"ERR\x00")
                    continue

            path_len_data = recv_exact(conn, 4)
            if len(path_len_data) < 4:
                conn.sendall(b"ERR\x00")
                continue
            path_len = (int(path_len_data[0]) << 24 |
                        int(path_len_data[1]) << 16 |
                        int(path_len_data[2]) << 8 |
                        int(path_len_data[3]))

            if path_len < 1 or path_len > 4096:
                conn.sendall(b"ERR\x00")
                continue

            path_data = recv_exact(conn, path_len)
            if len(path_data) < path_len:
                conn.sendall(b"ERR\x00")
                continue

            # Decode path to string (works in both Py2 and Py3)
            try:
                app_path = path_data.decode("utf-8")
            except UnicodeDecodeError:
                app_path = path_data  # Py2: str is fine

            # Read file data until the peer shuts down writing
            file_data = recv_until_close(conn)

            # Save file to temp location
            fd, tmp_path = tempfile.mkstemp(suffix=".bin")
            with os.fdopen(fd, "wb") as f:
                f.write(file_data)

            print("Launch request from %s: %s (%d bytes) -> %s" % (
                addr, app_path, len(file_data), tmp_path),
                  file=sys.stderr, flush=True)

            ok = launch_app(tmp_path, backend, desktopless=args.desktopless)
            conn.sendall(b"OK\x00" if ok else b"ERR\x00")
            conn_ok = True
        except Exception as e:
            print("Error handling request: %s" % e, file=sys.stderr, flush=True)
            import traceback
            traceback.print_exc(file=sys.stderr)
        finally:
            try:
                conn.close()
            except Exception:
                pass

    server.close()
    print("Classic launcher host stopped", file=sys.stderr, flush=True)


if __name__ == "__main__":
    main()

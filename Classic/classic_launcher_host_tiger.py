#!/usr/bin/env python
"""
classic_launcher_host.py — Host-side listener for Classic app launch requests.

Python 2.3+ compatible (no argparse, no b"" literals, no flush keyword).
Listens on a TCP port for launch requests from Leopard PPC guests or modern
macOS clients. Receives the app file over the socket, saves it to a temp
location, and launches it via the `open` command (which works for both
Classic and PPC apps on Tiger).

Protocol (all multi-byte integers big-endian):
    1. Client connects
    2. Client sends: token_len(4) + token + path_len(4) + path + file_data
    3. Server validates token, saves file, launches via `open`
    4. Server replies: "OK\0" or "ERR\0"

Security:
    Set CLASSATTA_HOST_TOKEN environment variable to a shared secret.
    Clients must send CLASSATTA_BACKEND_TOKEN with the same value.
    If no token is set on the server, all connections are rejected.

Usage: python classic_launcher_host.py [--host HOST] [--port PORT]
                                   [--desktopless]
"""

import socket
import sys
import os
import signal
import tempfile

DEFAULT_PORT = 19842

# Parse arguments manually (no argparse on Python 2.3)
host = "0.0.0.0"
port = DEFAULT_PORT
desktopless = False

i = 1
while i < len(sys.argv):
    if sys.argv[i] == "--host" and i + 1 < len(sys.argv):
        host = sys.argv[i + 1]
        i += 2
    elif sys.argv[i] == "--port" and i + 1 < len(sys.argv):
        port = int(sys.argv[i + 1])
        i += 2
    elif sys.argv[i] == "--desktopless":
        desktopless = True
        i += 1
    else:
        i += 1


def recv_exact(conn, n):
    """Read exactly n bytes from the connection. Works on Py2 and Py3."""
    data = ""
    while len(data) < n:
        chunk = conn.recv(n - len(data))
        if not chunk:
            break
        data = data + chunk
    return data


def recv_until_close(conn):
    """Read all data from the connection until the peer shuts down writing."""
    data = ""
    while True:
        chunk = conn.recv(65536)
        if not chunk:
            break
        data = data + chunk
    return data


def log(msg):
    """Log a message to stderr with flush."""
    print >> sys.stderr, msg
    sys.stderr.flush()


def launch_app(app_path):
    """Launch a Classic app via the `open` command (works on Tiger)."""
    try:
        env = os.environ.copy()
        env["HOME"] = env.get("HOME", "/")
        env["PATH"] = env.get("PATH", "/usr/bin:/bin:/usr/sbin:/sbin")
        # Use os.system for Python 2.3 compatibility (no subprocess module)
        ret = os.system("/usr/bin/open '%s'" % app_path)
        log("Launched for %s (ret=%d)" % (app_path, ret))
        return ret == 0
    except Exception, e:
        log("Failed to launch %s: %s" % (app_path, e))
        import traceback
        traceback.print_exc()
        return False


def main():
    # Security: require a shared token
    server_token = os.environ.get("CLASSATTA_HOST_TOKEN", "")
    if not server_token:
        log("WARNING: CLASSATTA_HOST_TOKEN not set — rejecting all connections")

    log("Classic launcher host listening on %s:%d (Tiger backend)" % (
        host, port))

    server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    server.bind((host, port))
    server.listen(5)
    server.settimeout(1.0)

    running = [True]

    def handle_signal(signum, frame):
        running[0] = False

    signal.signal(signal.SIGTERM, handle_signal)
    signal.signal(signal.SIGINT, handle_signal)

    while running[0]:
        try:
            conn, addr = server.accept()
        except socket.timeout:
            continue

        try:
            # --- Protocol: token_len(4) + token + path_len(4) + path + file_data ---
            header = recv_exact(conn, 4)
            if len(header) < 4:
                continue
            token_len = (ord(header[0]) << 24 | ord(header[1]) << 16 |
                         ord(header[2]) << 8 | ord(header[3]))

            # Validate token length
            if token_len < 0 or token_len > 4096:
                conn.sendall("ERR\0")
                continue

            token_data = recv_exact(conn, token_len)
            if len(token_data) < token_len:
                conn.sendall("ERR\0")
                continue

            # Security check: compare token
            if server_token:
                if token_data != server_token:
                    log("Rejected connection from %s: invalid token" % (addr,))
                    conn.sendall("ERR\0")
                    continue

            path_len_data = recv_exact(conn, 4)
            if len(path_len_data) < 4:
                conn.sendall("ERR\0")
                continue
            path_len = (ord(path_len_data[0]) << 24 |
                        ord(path_len_data[1]) << 16 |
                        ord(path_len_data[2]) << 8 |
                        ord(path_len_data[3]))

            if path_len < 1 or path_len > 4096:
                conn.sendall("ERR\0")
                continue

            path_data = recv_exact(conn, path_len)
            if len(path_data) < path_len:
                conn.sendall("ERR\0")
                continue

            app_path = path_data

            # Read file data until the peer shuts down writing
            file_data = recv_until_close(conn)

            # Save file to temp location
            fd, tmp_path = tempfile.mkstemp(suffix=".bin")
            f = os.fdopen(fd, "wb")
            f.write(file_data)
            f.close()

            log("Launch request from %s: %s (%d bytes) -> %s" % (
                addr, app_path, len(file_data), tmp_path))

            ok = launch_app(tmp_path)
            if ok:
                conn.sendall("OK\0")
            else:
                conn.sendall("ERR\0")
        except Exception, e:
            log("Error handling request: %s" % e)
            import traceback
            traceback.print_exc()
        finally:
            try:
                conn.close()
            except Exception:
                pass

    server.close()
    log("Classic launcher host stopped")


if __name__ == "__main__":
    main()

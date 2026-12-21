#!/usr/bin/env python3
"""A stand-in Umbriel that hangs up once, so the module's reconnect path can be
watched without touching the real compositor.

Kill the real umbriel to test a reconnect and the owner's whole session goes down
with it. This takes the same socket path the module dials and does the smallest
rude thing that proves the client recovers: accept, subscribe, send one valid
snapshot, hold two seconds, close. Then it listens again and waits for the module
to come back and re-subscribe.

    python3 test/fake_socket.py /tmp/umbriel-fake.sock
    UMBRIEL_SOCKET=/tmp/umbriel-fake.sock waybar -c /tmp/throwaway/config.jsonc

Every line is timestamped, because the thing under test is the gap between the drop
and the redial: it has to be about a second, not zero and not thirty.
"""

import json
import os
import socket
import sys
import time

PATH = sys.argv[1] if len(sys.argv) > 1 else "/tmp/umbriel-fake.sock"
ROUNDS = int(sys.argv[2]) if len(sys.argv) > 2 else 2
HOLD_SECONDS = float(sys.argv[3]) if len(sys.argv) > 3 else 2.0

# One round of real Umbriel snapshots, in the order the compositor sends them.
# Outputs first: with no output named HDMI-A-1 the module refuses to draw, so a
# fake that only sends workspaces can prove the reconnect but never the redraw.
SNAPSHOTS = [
    {
        "event": "outputs",
        "data": [
            {
                "name": "HDMI-A-1",
                "enabled": True,
                "usable_area": {"x": 0, "y": 20, "width": 2560, "height": 1420},
            }
        ],
    },
    {
        "event": "workspaces",
        "data": [
            {"id": "1", "output": "HDMI-A-1", "active": True, "urgent": False},
            {"id": "2", "output": "HDMI-A-1", "active": False, "urgent": False},
        ],
    },
    {
        "event": "windows",
        "data": [
            {
                "id": "win-1",
                "workspace": "1",
                "x": 37,
                "y": 32,
                "w": 1240,
                "h": 1400,
                "active": True,
                "urgent": False,
                "floating": False,
                "pinned": False,
                "minimized": False,
                "tab_hidden": False,
                "scratchpad": "",
                "fullscreen": False,
            },
            {
                "id": "win-2",
                "workspace": "1",
                "x": 1287,
                "y": 32,
                "w": 1250,
                "h": 690,
                "active": False,
                "urgent": True,
                "floating": False,
                "pinned": False,
                "minimized": False,
                "tab_hidden": False,
                "scratchpad": "",
                "fullscreen": False,
            },
            # A floating window the overlay has to draw, and one scrolled off the near
            # edge that it has to drop. Without these the whole floating path -- the
            # overlay, the reuse table, the off-bar skip -- never runs.
            {
                "id": "float-1",
                "workspace": "1",
                "x": 1400,
                "y": 800,
                "w": 600,
                "h": 400,
                "active": False,
                "urgent": False,
                "floating": True,
                "pinned": False,
                "minimized": False,
                "tab_hidden": False,
                "scratchpad": "",
                "fullscreen": False,
            },
            {
                "id": "float-2",
                "workspace": "1",
                "x": -6000,
                "y": 800,
                "w": 600,
                "h": 400,
                "active": False,
                "urgent": False,
                "floating": True,
                "pinned": False,
                "minimized": False,
                "tab_hidden": False,
                "scratchpad": "",
                "fullscreen": False,
            },
        ],
    },
]


def log(msg):
    print(f"[fake {time.strftime('%H:%M:%S')}] {msg}", flush=True)


def serve_once(server, round_no, hang_up_after=None):
    conn, _ = server.accept()
    log(f"accept #{round_no}")
    conn.settimeout(60)
    buf = b""
    try:
        while True:
            chunk = conn.recv(4096)
            if not chunk:
                log(f"client went away on #{round_no}")
                break
            buf += chunk
            while b"\n" in buf:
                line, buf = buf.split(b"\n", 1)
                if not line.strip():
                    continue
                log(f"recv #{round_no}: {line.decode(errors='replace')}")
                try:
                    req = json.loads(line)
                except json.JSONDecodeError:
                    log(f"  not JSON, ignored")
                    continue
                if req.get("cmd") == "subscribe":
                    for snap in SNAPSHOTS:
                        conn.sendall((json.dumps(snap) + "\n").encode())
                    log(f"  sent {len(SNAPSHOTS)} snapshots (outputs, workspaces, windows)")
                    if hang_up_after:
                        log(f"  holding {hang_up_after} s, then hanging up on purpose")
                        time.sleep(hang_up_after)
                        return
                else:
                    conn.sendall((json.dumps({"ok": None}) + "\n").encode())
    except socket.timeout:
        log(f"#{round_no}: no traffic for 60 s")
    except OSError as exc:
        log(f"#{round_no}: socket error: {exc}")
    finally:
        conn.close()


def main():
    if os.path.exists(PATH):
        os.unlink(PATH)
    server = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    server.bind(PATH)
    server.listen(1)
    log(f"listening on {PATH}")
    try:
        for round_no in range(1, ROUNDS + 1):
            # Only the first round is rude. If the module comes back, the second
            # round stays open so you can see it is actually drawing again.
            serve_once(server, round_no, HOLD_SECONDS if round_no == 1 else None)
            if round_no == 1:
                log("closed; the module should redial within about a second")
            else:
                log(f"round {round_no} ended")
    finally:
        server.close()
        os.unlink(PATH)
        log("done")


if __name__ == "__main__":
    main()

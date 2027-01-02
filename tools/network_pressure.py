"""Native scheduler replay: bounded codec pressure, exact byte order and cancellation."""
import pathlib
import socket
import subprocess
import sys
import threading
import time

binary, output, mode = sys.argv[1:]
payload = bytes(255 if i % 31 == 0 else 65 + i % 26 for i in range(512 * 1024))
expected = b"Hello\r\n\xff!"

def decode(wire):
    """Strip TELNET negotiation, preserving escaped application IAC."""
    data = bytearray()
    options = []
    i = 0
    while i < len(wire):
        b = wire[i]
        i += 1
        if b != 255:
            data.append(b)
            continue
        if i == len(wire):
            break
        cmd = wire[i]
        i += 1
        if cmd == 255:
            data.append(255)
        elif cmd in (251, 252, 253, 254):
            if i == len(wire):
                break
            options.append(bytes((cmd, wire[i])))
            i += 1
        elif cmd == 250:
            end = wire.find(b"\xff\xf0", i)
            if end < 0:
                break
            options.append(bytes((cmd,)) + wire[i:end])
            i = end + 2
    return bytes(data), options

errors = []
with socket.socket() as server:
    server.bind(("127.0.0.1", 0))
    server.listen()
    server.settimeout(10)
    def peer():
        try:
            conn, _ = server.accept()
            with conn:
                conn.settimeout(10)
                conn.sendall(b"\xff\xfd\x1f")
                if mode == "cancel":
                    # Leave the connection open; the client must cancel read
                    # and any suspended write without relying on peer EOF.
                    time.sleep(0.2)
                    return
                for b in b"Hello\r\n\xff\xff!":
                    conn.sendall(bytes((b,)))
                # Allow the producer to fill several codec-sized chunks.
                time.sleep(0.1)
                wire = bytearray()
                while True:
                    part = conn.recv(65536)
                    if not part:
                        raise AssertionError("premature EOF")
                    wire.extend(part)
                    if len(wire) >= len(payload) + payload.count(255):
                        data, options = decode(wire)
                        if len(data) >= len(payload) and b"\xfa\x1f\x00\x50\x00\x18" in options:
                            assert data == payload, (len(data), len(payload))
                            assert b"\xfb\x1f" in options, options
                            break
                conn.shutdown(socket.SHUT_WR)
        except Exception as exc:
            errors.append(exc)
    thread = threading.Thread(target=peer)
    thread.start()
    result = subprocess.run([binary, f"tcp://127.0.0.1:{server.getsockname()[1]}", output, mode],
                            timeout=15)
    thread.join(timeout=12)
    if thread.is_alive():
        raise RuntimeError("peer did not terminate")
    if errors:
        raise errors[0]
    if result.returncode:
        raise RuntimeError(f"replay exited with {result.returncode}")
    if mode == "pressure":
        assert pathlib.Path(output).read_bytes() == expected
    print(f"PASS: {mode}")

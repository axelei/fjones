"""
Checks the host's WebSocket door (src/net_ws.c) with a hand-made client: the upgrade handshake (with the
RFC's own example key), a binary frame carrying the game's "tell me about your game" query, and the
host's answer coming back as a binary frame.  Runs `fjones -testhost` on the loopback, silent.
"""
import base64, os, socket, struct, subprocess, sys, tempfile, time, hashlib

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
exe = os.path.join(root, "build", "windows", "Release", "fjones.exe")
if len(sys.argv) > 1:
    exe = sys.argv[1]

# the RFC 6455 example
key = "dGhlIHNhbXBsZSBub25jZQ=="
want = base64.b64encode(hashlib.sha1((key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode()).digest()).decode()
assert want == "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=", want

run = tempfile.mkdtemp(prefix="fjws-", dir=os.path.join(root, "build", "test-runs"))
env = dict(os.environ, FJ_TEST="1", FJ_NET_WS="1", FJ_NET_LOCAL="1", SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy",
           FJ_SAVE_DIR=os.path.join(run, "save"))
os.makedirs(env["FJ_SAVE_DIR"])
host = subprocess.Popen([exe, "-testhost", "27960", "1", "700", "1"], cwd=run, env=env,
                        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
ok = False
try:
    s = None
    for _ in range(60):
        try:
            s = socket.create_connection(("127.0.0.1", 27961), timeout=2)
            break
        except OSError:
            time.sleep(0.5)
    assert s, "the host does not listen on 27961"
    s.sendall(("GET / HTTP/1.1\r\nHost: x\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
               "Sec-WebSocket-Key: %s\r\nSec-WebSocket-Version: 13\r\n\r\n" % key).encode())
    head = b""
    while b"\r\n\r\n" not in head:
        head += s.recv(1024)
    assert b"101" in head.split(b"\r\n")[0], head
    assert want.encode() in head, head
    # OOB_INFO: 4 x 0xFF then the code (the guest's info query)
    payload = b"\xff\xff\xff\xff" + bytes([6])
    mask = b"\x01\x02\x03\x04"
    s.sendall(bytes([0x82, 0x80 | len(payload)]) + mask + bytes(b ^ mask[i & 3] for i, b in enumerate(payload)))
    data = b""
    s.settimeout(5)
    while len(data) < 2 or len(data) < 2 + (data[1] & 0x7F):
        data += s.recv(1024)
    assert data[0] == 0x82, data[:4]
    body = data[2:2 + (data[1] & 0x7F)]
    assert body[:4] == b"\xff\xff\xff\xff" and body[4] == 7, body[:8]
    print("info reply over the WebSocket:", body[5:])
    # a ping must be answered with a pong
    s.sendall(bytes([0x89, 0x84]) + mask + bytes(b ^ mask[i & 3] for i, b in enumerate(b"ping")))
    pong = s.recv(64)
    assert pong[0] == 0x8A and pong[2:] == b"ping", pong
    print("pong ok")
    ok = True
except Exception as e:
    print("FAIL:", e)
finally:
    host.terminate()
print("test_ws:", "PASS" if ok else "FAIL")
sys.exit(0 if ok else 1)

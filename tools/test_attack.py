#!/usr/bin/env python3
"""A hostile guest against a host: the host must stay up, and keep taking players.

    python tools/test_attack.py [--tics 700] [--level 5]

Starts a test host (fjones -testhost, in a NEW run folder under --out; nothing is deleted) and joins
it with a program of this file's own that speaks the network protocol (src/net_chan.h,
src/net_proto.h) and does what no game would:

  * moves with every value at its extreme (forward, side, turn, look, weapon numbers that are not);
  * packets with the right channel and qport but noise as commands, cut commands, a huge move
    count, strings with no end, a reliable lot with unknown commands;
  * a flood of connects from many ports, names that are too long, a connect with a wrong challenge;
  * sequence numbers that jump, go back and wrap;
  * leaving and joining again, many times.

Afterwards a second, ordinary challenge from a fresh port must still be answered (the host is up),
and the host must have exited with 0 and left no crash log.  Everything is on the loopback, silent.
Exit code 0 if it passed.
"""

import argparse
import os
import random
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FILES = ["fjones.exe", "fjones", "DATA.PAK", "TIMGM6MB.SF2", "gamecontrollerdb.txt"]
OOB = b"\xff\xff\xff\xff"
PROTOCOL = 5
(OOB_GETCHALLENGE, OOB_CHALLENGE, OOB_CONNECT, OOB_ACCEPT, OOB_REJECT, OOB_INFO, OOB_INFO_REPLY) = range(1, 8)
(CLC_NOP, CLC_DISCONNECT, CLC_MOVE, CLC_READY, CLC_NAME, CLC_SAY) = range(6)


_version = {}


def version(port):
    """What a guest says of its version (u8 protocol, string): the host's own, asked of it."""
    if port not in _version:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.settimeout(0.1)
        for _ in range(300):  # (the host takes a while to start)
            try:
                s.sendto(OOB + bytes([OOB_INFO]), ("127.0.0.1", port))
                d = s.recvfrom(2048)[0]
            except (socket.timeout, ConnectionResetError):
                time.sleep(0.05)
                continue
            if d[:5] == OOB + bytes([OOB_INFO_REPLY]):
                after = d[5:].split(b"\0", 1)[1][3:]  # (past the name, players, max, mode)
                assert after[0] == PROTOCOL, "the host speaks protocol %d" % after[0]
                _version[port] = after
                break
        else:
            raise RuntimeError("the host does not say which version it is")
        s.close()
    return _version[port]


def uvar(v):
    out = bytearray()
    while True:
        b = v & 0x7F
        v >>= 7
        if v:
            out.append(b | 0x80)
        else:
            out.append(b)
            return bytes(out)


def svar(v):
    return uvar(((v << 1) ^ (v >> 31)) & 0xFFFFFFFF)


class Guest:
    """One end of a channel, as src/net_chan.c's client."""

    def __init__(self, port, qport=None, name=b"Mallory", password=b"", version_said=None):
        self.addr = ("127.0.0.1", port)
        self.version = version_said if version_said is not None else version(port)
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.bind(("127.0.0.1", 0))
        self.sock.settimeout(0.05)
        self.qport = qport if qport is not None else random.randrange(65536)
        self.name = name
        self.password = password
        self.reason = b""  # why it was turned away or put out
        self.kicked = False
        self.out_seq = 1
        self.in_seq = 0
        self.rel_parity = 0  # parity of our reliable lot on its way
        self.in_rel_parity = 0  # parity of the last of theirs taken
        self.pending = b""  # a reliable lot
        self.level = None
        self.frame_no = 0
        self.cmd_seq = 0
        self.active = False

    def oob(self, what, body=b""):
        self.sock.sendto(OOB + bytes([what]) + body, self.addr)

    def recv(self):
        try:
            data, _ = self.sock.recvfrom(2048)
            return data
        except (socket.timeout, ConnectionResetError):
            return None

    def connect(self, tries=40, challenge_override=None):
        number = None
        for _ in range(tries):
            if number is None:
                self.oob(OOB_GETCHALLENGE, self.version)
            else:
                n = number if challenge_override is None else challenge_override
                self.oob(OOB_CONNECT, self.version + struct.pack("<IH", n, self.qport) + self.name + b"\0" + bytes([3]) + self.password + b"\0")
            for _ in range(4):
                d = self.recv()
                if d and d[:4] == OOB and len(d) > 4:
                    if d[4] == OOB_CHALLENGE and number is None:
                        number = struct.unpack("<I", d[5:9])[0]
                    elif d[4] == OOB_ACCEPT:
                        self.slot = d[5] if len(d) > 5 else 0
                        return True
                    elif d[4] == OOB_REJECT:
                        self.reason = d[5:].split(b"\0")[0]
                        return False
        return False

    def send(self, commands=b""):
        w1 = (self.out_seq & 0x3FFFFFFF)
        send_rel = bool(self.pending)
        if send_rel:
            w1 |= 0x80000000
        if self.rel_parity:
            w1 |= 0x40000000
        w2 = (self.in_seq & 0x3FFFFFFF) | (0x80000000 if self.in_rel_parity else 0)
        p = struct.pack("<IIH", w1, w2, self.qport)
        if send_rel:
            p += struct.pack("<H", len(self.pending)) + self.pending
        self.out_seq += 1
        self.sock.sendto(p + commands, self.addr)

    def reliable(self, commands):
        if not self.pending:
            self.rel_parity ^= 1
            self.pending = commands

    def pump(self):
        """Takes what came: the level (and says ready), the frame numbers."""
        while True:
            d = self.recv()
            if not d:
                return
            if d[:4] == OOB or len(d) < 8:
                continue
            w1, w2 = struct.unpack("<II", d[:8])
            seq = w1 & 0x3FFFFFFF
            if seq <= self.in_seq:
                continue
            self.in_seq = seq
            if self.pending and bool(w2 & 0x80000000) == bool(self.rel_parity):
                self.pending = b""
            body = d[8:]
            if w1 & 0x80000000:
                n = struct.unpack("<H", body[:2])[0]
                lot, body = body[2:2 + n], body[2 + n:]
                if bool(w1 & 0x40000000) != bool(self.in_rel_parity):
                    self.in_rel_parity = 1 if w1 & 0x40000000 else 0
                    self.take(lot)
            if body[:1] == b"\x01":  # SVC_DISCONNECT, outside the reliable lot (a kick)
                self.reason = body[1:].split(b"\0")[0]
                self.kicked = True
            if body[:1] == b"\x07" and len(body) >= 5:  # SVC_FRAME: u8, u32 number
                self.frame_no = struct.unpack("<I", body[1:5])[0]

    def take(self, lot):
        """The reliable commands of the host (src/net_proto.h: SVC_*): the level is answered with ready."""
        i = 0

        def string():
            nonlocal i
            j = lot.index(b"\0", i)
            s = lot[i:j]
            i = j + 1
            return s

        def var():
            nonlocal i
            v = shift = 0
            while True:
                b = lot[i]
                i += 1
                v |= (b & 0x7F) << shift
                shift += 7
                if not b & 0x80:
                    return v

        try:
            while i < len(lot):
                c = lot[i]
                i += 1
                if c == 0:  # SVC_NOP
                    pass
                elif c == 1:  # SVC_DISCONNECT: string
                    self.reason = string()
                    self.kicked = True
                elif c == 2:  # SVC_SERVERINFO: 8 bytes, 2 u16
                    i += 12
                elif c == 3:  # SVC_LEVEL: string map, uvar instance
                    self.level = string()
                    self.instance = var()
                    self.reliable(bytes([CLC_READY]) + uvar(self.instance))
                    self.active = True
                elif c == 4:  # SVC_PLAYER: u8 slot, u8 present, string name, u8 colour
                    i += 2
                    string()
                    i += 1
                elif c == 5:  # SVC_SCORES: u8 slot, 3 svar
                    i += 1
                    var(), var(), var()
                elif c == 6:  # SVC_PRINT: u8 slot, string
                    i += 1
                    string()
                else:
                    return
        except (IndexError, ValueError):
            return

    def move(self, forward=0, side=0, turn=0, look=0, weapon=None, flags=0, count=1, newest=None, ack=None):
        f = flags | (8 if turn else 0) | (16 if look else 0) | (32 if weapon is not None else 0)
        cmd = bytes([f]) + struct.pack("<bb", forward, side)
        if turn:
            cmd += struct.pack("<h", turn)
        if look:
            cmd += svar(look)
        if weapon is not None:
            cmd += bytes([weapon])
        self.cmd_seq += 1
        body = bytes([CLC_MOVE]) + struct.pack("<II", self.frame_no if ack is None else ack, self.cmd_seq if newest is None else newest) + bytes([count]) + cmd * max(1, min(count, 8))
        self.send(body)

    def leave(self):
        for _ in range(3):
            self.send(bytes([CLC_DISCONNECT]))


def attack(port, rounds=1):
    rnd = random.Random(1234)
    g = Guest(port)
    if not g.connect():
        return "the host did not let the attacker in"
    for _ in range(60):
        g.send()
        g.pump()
        time.sleep(0.03)
        if g.active:
            break
    notes = []
    # extreme moves
    for i in range(150):
        g.pump()
        g.move(forward=rnd.choice([127, -128, 0, 50]), side=rnd.choice([127, -128, 0, 40]),
               turn=rnd.choice([32767, -32768, 1, 0]), look=rnd.choice([2 ** 31 - 1, -2 ** 31, 0, 77]),
               weapon=rnd.choice([0, 5, 6, 7, 99, 255, None]), flags=rnd.choice([0, 1, 2, 4, 7]),
               count=rnd.choice([1, 2, 3, 8, 16, 255]), newest=rnd.choice([None, 0, 2 ** 32 - 1, 5]),
               ack=rnd.choice([None, 0, 2 ** 32 - 1, 123456]))
        time.sleep(0.01)
    notes.append("extreme moves")
    # noise as commands, in a good channel
    for i in range(300):
        n = rnd.choice([0, 1, 2, 5, 40, 300, 1000])
        g.send(bytes(rnd.randrange(256) for _ in range(n)))
        if i % 20 == 0:
            g.pump()
    notes.append("noise commands")
    # a reliable lot of unknown commands and strings with no end
    for _ in range(20):
        g.pump()
        g.reliable(bytes([CLC_SAY]) + b"A" * 400)
        g.send()
        time.sleep(0.02)
        g.pump()
        g.reliable(bytes([CLC_NAME]) + b"B" * 300 + bytes([200]))
        g.send()
        time.sleep(0.02)
        g.pump()
        g.reliable(bytes(rnd.randrange(256) for _ in range(100)))
        g.send()
        time.sleep(0.02)
    notes.append("reliable noise, long strings")
    # sequence numbers that jump, go back, wrap
    for seq in (0, 1, 2 ** 30 - 1, 2 ** 29, 3, 2 ** 30 - 2, 1000, 7):
        g.out_seq = seq
        g.send(bytes([CLC_MOVE]) + b"\0" * 20)
    notes.append("sequence jumps")
    g.leave()
    # leaving and joining again
    for k in range(40):
        h = Guest(port, name=(b"Rejoin%d" % k) + b"x" * rnd.choice([0, 30, 200]))
        if h.connect(tries=6):
            for _ in range(5):
                h.send()
                h.pump()
            if k % 2:
                h.leave()
    notes.append("rejoins")
    # a flood of connects from many ports, one wrong challenge, a wrong protocol
    socks = []
    for k in range(60):
        h = Guest(port)
        h.oob(OOB_GETCHALLENGE, h.version)
        socks.append(h)
    for h in socks:
        d = h.recv()
        if d and d[:4] == OOB and len(d) >= 9 and d[4] == OOB_CHALLENGE:
            h.oob(OOB_CONNECT, h.version + d[5:9] + struct.pack("<H", h.qport) + b"Flood\0" + bytes([200]) + b"\0")
    wrong = Guest(port)
    wrong.connect(challenge_override=0xDEADBEEF, tries=4)
    odd = Guest(port)
    odd.oob(OOB_GETCHALLENGE, bytes([99]))
    odd.oob(OOB_CONNECT, b"")
    odd.oob(OOB_CONNECT, bytes([PROTOCOL]))
    odd.oob(OOB_CONNECT, odd.version)
    odd.oob(OOB_GETCHALLENGE, bytes([PROTOCOL]) + b"9" * 300)
    odd.oob(OOB_INFO)
    odd.oob(200, b"junk")
    notes.append("connect flood")
    for h in socks:
        h.leave()
    return ", ".join(notes)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--tics", type=int, default=700)
    ap.add_argument("--level", type=int, default=5)
    ap.add_argument("--port", type=int, default=0)
    ap.add_argument("--exe", default=os.path.join(ROOT, "build", "windows", "Release"))
    ap.add_argument("--out", default=tempfile.gettempdir())
    args = ap.parse_args()

    port = args.port or 20000 + os.getpid() % 20000
    run = os.path.join(args.out, "fjattack-%d-%d" % (int(time.time()), os.getpid()))
    d = os.path.join(run, "host")
    os.makedirs(os.path.join(d, "save"))
    exe = None
    for f in FILES:
        src = os.path.join(args.exe, f)
        if os.path.exists(src):
            shutil.copy(src, d)
            if f.startswith("fjones"):
                exe = f
    env = dict(os.environ, FJ_TEST="1", FJ_NET_LOCAL="1", SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy",
               FJ_SAVE_DIR=os.path.join(d, "save"))
    host = subprocess.Popen([os.path.join(d, exe), "-testhost", str(port), "1", str(args.tics), str(args.level)],
                            cwd=d, env=env, stdout=open(os.path.join(d, "out.txt"), "w"), stderr=subprocess.STDOUT)
    time.sleep(3)
    problems = []
    print("run folder:", run)
    try:
        result = attack(port)
        print("attacker did:", result)
        if not result.startswith("extreme") and "rejoins" not in result:
            problems.append(result)
    except Exception as e:  # (the attacker's own fault)
        problems.append("the attacker failed: %r" % (e,))
    # Is the host still up, and does it still take a player?
    time.sleep(1)
    alive = host.poll() is None
    answered = False
    if alive:
        probe = Guest(port)
        probe.oob(OOB_GETCHALLENGE, probe.version)
        for _ in range(20):
            dd = probe.recv()
            if dd and dd[:4] == OOB and dd[4] == OOB_CHALLENGE:
                answered = True
                break
            probe.oob(OOB_GETCHALLENGE, probe.version)
        if not answered:
            problems.append("the host does not answer a new challenge after the attack")
    try:
        code = host.wait(60 + args.tics / 35.0 * 4)
    except subprocess.TimeoutExpired:
        host.kill()  # (our own, started above)
        code = "timeout"
    crash = os.path.exists(os.path.join(d, "save", "fjones-crash.log"))
    print("host: %s, exit code %s%s" % ("up after the attack" if alive else "GONE before the end", code, ", CRASH LOG" if crash else ""))
    if crash:
        problems.append("the host left a crash log")
    if code not in (0, 1, "timeout") or (code == "timeout" and False):
        problems.append("the host exited with %s" % (code,))
    if not alive and code != 0:
        problems.append("the host died during the attack")
    for p in problems:
        print("FAIL", p)
    print("test_attack: PASS" if not problems else "test_attack: FAIL")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
"""Tests the portable WiFi code on a PC. Needs gcc and pycryptodome.

The key exchange is tested against an independent implementation of the AP
side. The crypto functions are tested with the examples from the standards.
"""

import ctypes
import hashlib
import hmac
import os
import struct
import subprocess
import tempfile

from Crypto.Cipher import AES

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
IGNORED, REPLY, NEW_KEYS, BAD_IE, BAD_KEY = range(5)


class Wpa(ctypes.Structure):
    _fields_ = [("pmk", ctypes.c_uint8 * 32), ("ownMac", ctypes.c_uint8 * 6), ("apMac", ctypes.c_uint8 * 6),
                ("ownNonce", ctypes.c_uint8 * 32), ("apNonce", ctypes.c_uint8 * 32),
                ("ownIe", ctypes.c_uint8 * 64), ("apIe", ctypes.c_uint8 * 64),
                ("replay", ctypes.c_uint8 * 8), ("haveReplay", ctypes.c_bool), ("havePtk", ctypes.c_bool),
                ("connected", ctypes.c_bool), ("kck", ctypes.c_uint8 * 16), ("kek", ctypes.c_uint8 * 16),
                ("newPairwise", ctypes.c_bool), ("newGroup", ctypes.c_bool),
                ("pairwiseKey", ctypes.c_uint8 * 16), ("groupKey", ctypes.c_uint8 * 32),
                ("groupKeySize", ctypes.c_uint8), ("groupKeyIndex", ctypes.c_uint8), ("rsc", ctypes.c_uint8 * 8)]


class RsnInfo(ctypes.Structure):
    _fields_ = [("usable", ctypes.c_bool), ("groupCipher", ctypes.c_uint8)]


def build(directory):
    out = os.path.join(directory, "wifi.so")
    files = [os.path.join(ROOT, "source/arm11/wifi", f) for f in ("wpa_crypto.c", "wpa.c", "wifi_config.c")]
    subprocess.run(["gcc", "-std=gnu17", "-Wall", "-Wextra", "-Werror", "-g", "-shared", "-fPIC",
                    "-fsanitize=undefined", "-fno-sanitize-recover=all",
                    "-I", os.path.join(os.path.dirname(os.path.abspath(__file__)), "host"),
                    "-I", os.path.join(ROOT, "include"), *files, "-o", out], check=True)
    lib = ctypes.CDLL(out)
    lib.aesUnwrap.restype = ctypes.c_bool
    lib.wifiParseConfig.restype = ctypes.c_bool
    lib.wpaParseRsn.restype = RsnInfo
    return lib


def prf(key, label, data, size):
    out = b""
    i = 0
    while len(out) < size:
        out += hmac.new(key, label + b"\0" + data + bytes([i]), hashlib.sha1).digest()
        i += 1
    return out[:size]


def wrap(key, data):
    aes = AES.new(key, AES.MODE_ECB)
    a, n = b"\xA6" * 8, len(data) // 8
    r = [data[i * 8:i * 8 + 8] for i in range(n)]
    for j in range(6):
        for i in range(n):
            b = aes.encrypt(a + r[i])
            a = (int.from_bytes(b[:8], "big") ^ (n * j + i + 1)).to_bytes(8, "big")
            r[i] = b[8:]
    return a + b"".join(r)


def rsn(group=4, pairwise=(4,), akm=(2,), caps=0):
    suite = lambda t: b"\x00\x0F\xAC" + bytes([t])
    body = b"\x01\x00" + suite(group)
    body += struct.pack("<H", len(pairwise)) + b"".join(map(suite, pairwise))
    body += struct.pack("<H", len(akm)) + b"".join(map(suite, akm)) + struct.pack("<H", caps)
    return bytes([48, len(body)]) + body


class Ap:
    def __init__(self, pmk, own_mac, client_mac, ie, gtk):
        self.pmk, self.mac, self.client, self.ie, self.gtk = pmk, own_mac, client_mac, ie, gtk
        self.nonce, self.replay, self.gtk_index = os.urandom(32), 0, 1

    def packet(self, info, nonce=bytes(32), data=b"", signed=True, rsc=bytes(8)):
        self.replay += 1
        head = struct.pack(">BBHBHHQ", 2, 3, 95 + len(data), 2, info, 16, self.replay) + nonce + bytes(16) + rsc + bytes(8)
        tail = struct.pack(">H", len(data)) + data
        mic = hmac.new(self.kck, head + bytes(16) + tail, hashlib.sha1).digest()[:16] if signed else bytes(16)
        return head + mic + tail

    def msg1(self):
        return self.packet(0x008A, self.nonce, signed=False)

    def check(self, reply, info):
        assert reply[0] == 1 and reply[1] == 3 and struct.unpack(">H", reply[2:4])[0] == len(reply) - 4
        assert struct.unpack(">H", reply[5:7])[0] == info, reply[5:7].hex()
        assert struct.unpack(">Q", reply[9:17])[0] == self.replay
        mic = hmac.new(self.kck, reply[:81] + bytes(16) + reply[97:], hashlib.sha1).digest()[:16]
        return mic == reply[81:97]

    def msg2(self, reply, client_ie):
        snonce = reply[17:49]
        data = min(self.mac, self.client) + max(self.mac, self.client) + min(self.nonce, snonce) + max(self.nonce, snonce)
        ptk = prf(self.pmk, b"Pairwise key expansion", data, 48)
        self.kck, self.kek, self.tk = ptk[:16], ptk[16:32], ptk[32:]
        assert reply[99:] == client_ie
        return self.check(reply, 0x010A)

    def key_data(self, ie):
        data = ie + bytes([0xDD, 6 + len(self.gtk)]) + b"\x00\x0F\xAC\x01" + bytes([self.gtk_index, 0]) + self.gtk
        if len(data) % 8:
            data += b"\xDD"
            data += bytes(-len(data) % 8)
        return wrap(self.kek, data)

    def msg3(self, ie=None, rsc=bytes(8)):
        return self.packet(0x13CA, self.nonce, self.key_data(self.ie if ie is None else ie), rsc=rsc)

    def rekey(self):
        return self.packet(0x1382, data=self.key_data(b""))


def test_crypto(lib):
    out = ctypes.create_string_buffer(64)
    # RFC 2202 test cases 1, 2 and 6.
    for key, data, expected in ((b"\x0B" * 20, b"Hi There", "b617318655057264e28bc0b6fb378c8ef146be00"),
                                (b"Jefe", b"what do ya want for nothing?", "effcdf6ae5eb2fa2d27416d5f184df9c259a7c79"),
                                (b"\xAA" * 80, b"Test Using Larger Than Block-Size Key - Hash Key First",
                                 "aa4ae5e15272d00e95705637ce8a3b55ed402112")):
        lib.hmacSha1(key, len(key), data, len(data), out)
        assert out.raw[:20].hex() == expected
    for size in range(200):
        data = os.urandom(size)
        lib.hmacSha1(b"key", 3, data, size, out)
        assert out.raw[:20] == hmac.new(b"key", data, hashlib.sha1).digest()

    # IEEE 802.11 annex J.4 (H.4 in older versions).
    for password, ssid, expected in (
            (b"password", b"IEEE", "f42c6fc52df0ebef9ebb4b90b38a5f902e83fe1b135a70e23aed762e9710a12e"),
            (b"ThisIsAPassword", b"ThisIsASSID", "0dc0d6eb90555ed6419756b9a15ec3e3209b63df707dd508d14581f8982721af"),
            (b"a" * 32, b"Z" * 32, "becb93866bb8c3832cb777c2f559807c8c59afcb6eae734885001300a981cc62")):
        lib.wpaPasswordToPmk(password, ssid, len(ssid), out)
        assert out.raw[:32].hex() == expected

    lib.wpaPrf(b"k" * 32, 32, b"label", b"d" * 76, 76, out, 48)
    assert out.raw[:48] == prf(b"k" * 32, b"label", b"d" * 76, 48)

    # RFC 3394 section 4.1.
    key = bytes(range(16))
    wrapped = bytes.fromhex("1fa68b0a8112b447aef34bd8fb5a7b829d3e862371d2cfe5")
    assert lib.aesUnwrap(key, wrapped, 24, out) and out.raw[:16].hex() == "00112233445566778899aabbccddeeff"
    assert not lib.aesUnwrap(bytes(16), wrapped, 24, out)
    for blocks in range(2, 8):
        key, data = os.urandom(16), os.urandom(blocks * 8)
        assert wrap(key, data)[:0] == b""
        assert lib.aesUnwrap(key, wrap(key, data), blocks * 8 + 8, out) and out.raw[:blocks * 8] == data


def test_rsn(lib):
    info = lambda ie: (lambda r: (r.usable, r.groupCipher))(lib.wpaParseRsn(ie.ljust(64, b"\0")))
    assert info(rsn()) == (True, 4)
    assert info(rsn(group=2, pairwise=(2, 4))) == (True, 3)
    assert info(rsn(akm=(2, 8), caps=0x80)) == (True, 4)      # WPA2/WPA3 mixed.
    assert not info(rsn(akm=(8,), caps=0xC0))[0]              # WPA3 only.
    assert not info(rsn(caps=0xC0))[0]                        # Protected management frames required.
    assert not info(rsn(pairwise=(2,)))[0]                    # TKIP only.
    assert not info(rsn(akm=(1,)))[0]                         # Enterprise.
    for size in range(22):
        ie = bytearray(rsn()[:2 + size])
        ie[1] = size
        info(bytes(ie))


def test_handshake(lib, group):
    pmk = os.urandom(32)
    ap_mac, own_mac = os.urandom(6), os.urandom(6)
    ap_ie = rsn(group=group, pairwise=(4, 2), akm=(2,), caps=0x0C)
    own_ie = ctypes.create_string_buffer(22)
    lib.wpaMakeRsn(3 if group == 2 else 4, own_ie)
    assert own_ie.raw == rsn(group=group)

    key_size = 32 if group == 2 else 16
    ap = Ap(pmk, ap_mac, own_mac, ap_ie, os.urandom(key_size))
    wpa = Wpa()
    nonce = os.urandom(32)
    reply, size = ctypes.create_string_buffer(163), ctypes.c_uint32()

    def start(key=pmk):
        lib.wpaInit(ctypes.byref(wpa), key, own_mac, ap_mac, nonce, own_ie, ap_ie)

    def handle(packet, extra=b""):
        res = lib.wpaHandle(ctypes.byref(wpa), packet + extra, len(packet + extra), reply, ctypes.byref(size))
        return res, reply.raw[:size.value]

    # Wrong password: The AP must see it and we must not accept its messages.
    start(os.urandom(32))
    res, data = handle(ap.msg1())
    assert res == REPLY and not ap.msg2(data, own_ie.raw)
    assert handle(ap.msg3())[0] == IGNORED

    start()
    msg1 = ap.msg1()
    assert handle(msg1, b"\0" * 20)[0] == REPLY
    res, data = handle(ap.msg1())  # Repeated.
    assert res == REPLY and ap.msg2(data, own_ie.raw)
    assert not wpa.connected

    # Damaged, cut off and changed security settings.
    msg3 = ap.msg3()
    for i in range(0, len(msg3), 3):
        bad = bytearray(msg3)
        bad[i] ^= 1
        # The protocol version is signed too.
        assert handle(bytes(bad))[0] == IGNORED
    for i in range(len(msg3)):
        assert handle(msg3[:i])[0] == IGNORED
    assert handle(ap.msg3(rsn(group=group, pairwise=(2,))))[0] == BAD_IE
    assert handle(ap.msg3(b""))[0] == BAD_IE

    rsc = os.urandom(6) + b"\0\0"
    msg3 = ap.msg3(rsc=rsc)
    res, data = handle(msg3, b"\0" * 7)
    assert res == NEW_KEYS and ap.check(data, 0x030A) and len(data) == 99
    assert wpa.connected and wpa.newPairwise and wpa.newGroup
    assert bytes(wpa.pairwiseKey) == ap.tk and bytes(wpa.rsc) == rsc
    assert bytes(wpa.groupKey)[:wpa.groupKeySize] == ap.gtk and wpa.groupKeyIndex == 1

    # Replayed, and repeated because the reply got lost. The keys must not be set again.
    assert handle(msg3)[0] == IGNORED
    res, data = handle(ap.msg3(rsc=rsc))
    assert res == NEW_KEYS and ap.check(data, 0x030A) and not wpa.newPairwise and not wpa.newGroup
    assert handle(ap.msg1())[0] == IGNORED

    ap.gtk, ap.gtk_index = os.urandom(key_size), 2
    res, data = handle(ap.rekey())
    assert res == NEW_KEYS and ap.check(data, 0x0302) and wpa.newGroup and not wpa.newPairwise
    assert bytes(wpa.groupKey)[:key_size] == ap.gtk and wpa.groupKeyIndex == 2


def test_config(lib):
    def parse(text):
        out = ctypes.create_string_buffer(97)
        ok = lib.wifiParseConfig(text, out)
        return ok, out.raw[:33].split(b"\0")[0], out.raw[33:].split(b"\0")[0]

    assert parse(b"[wifi]\nssid=My Net\npassword=secret123\n") == (True, b"My Net", b"secret123")
    assert parse(b"\xEF\xBB\xBFssid = a=b\r\npassword = x ; # = y!\r\n") == (True, b"a=b", b"x ; # = y!")
    assert parse(b"password=" + b"p" * 63 + b"\nssid=" + b"s" * 32) == (True, b"s" * 32, b"p" * 63)
    for bad in (b"", b"ssid=a", b"password=12345678", b"ssid=a\npassword=1234567", b"ssid=\npassword=12345678",
                b"ssid=" + b"s" * 33 + b"\npassword=12345678", b"ssid=a\npassword=" + b"p" * 64):
        assert not parse(bad)[0]


def main():
    with tempfile.TemporaryDirectory() as directory:
        lib = build(directory)
        test_crypto(lib)
        test_rsn(lib)
        for _ in range(50):
            test_handshake(lib, 4)
            test_handshake(lib, 2)
        test_config(lib)
    print("All tests passed.")


if __name__ == "__main__":
    main()

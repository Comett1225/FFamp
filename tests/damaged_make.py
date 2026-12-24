import math
import os
import struct
import subprocess
import sys


def ffmpeg(*args):
    subprocess.run([os.environ.get("FFMPEG", "ffmpeg"), "-nostdin", "-v", "error", "-y", *args], check=True)


def flv(target):
    ffmpeg("-f", "lavfi", "-i", "testsrc2=size=64x64:rate=10", "-frames:v", "1", "-c:v", "libx264", "-pix_fmt", "yuv420p", target)
    data = open(target, "rb").read()
    head, at, tags = data[:13], 13, []
    while at + 11 <= len(data):
        size = int.from_bytes(data[at + 1:at + 4], "big")
        tags.append(data[at:at + 11 + size])
        at += 15 + size
    video = [tag for tag in tags if tag[0] == 9]
    config = next(tag for tag in video if tag[12] == 0)
    picture = next(tag for tag in video if tag[12] == 1)
    out = bytearray(head)

    def put(tag):
        out.extend(tag + struct.pack(">I", len(tag)))

    for i in range(4097):
        body = config[11:] + struct.pack(">H", i)
        put(config[:1] + len(body).to_bytes(3, "big") + config[4:11] + body)
    put(picture)
    open(target, "wb").write(out)


def magic(target):
    ffmpeg("-f", "lavfi", "-i", "testsrc2=size=16x16:rate=10", "-frames:v", "1", "-c:v", "magicyuv", "-pix_fmt", "yuv444p", target)
    data = bytearray(open(target, "rb").read())
    at = data.rindex(b"MAGY\x20\0\0\0")
    data[at + 28:at + 32] = b"\xf8\xff\xff\xff"
    data[at + 36] = 3
    open(target, "wb").write(data)


def huff(target, height="2"):
    flags = ["-flags", "+ildct"] if height == "4" else []
    ffmpeg("-f", "lavfi", "-i", "testsrc2=size=4x%s:rate=10" % height, "-frames:v", "1", "-c:v", "ffvhuff", "-pred", "median", "-pix_fmt", "yuv420p", *flags, target)


def order(target):
    bits = ""

    def ue(value):
        nonlocal bits
        code = bin(value + 1)[2:]
        bits += "0" * (len(code) - 1) + code

    bits += "01000010" "11000000" "00011110"
    for value in (0, 0, 0, 0x70000000, 1):
        ue(value)
    bits += "0"
    ue(3)
    ue(3)
    bits += "1" "1" "0" "0" "1"
    bits += "0" * (-len(bits) % 8)
    raw = int(bits, 2).to_bytes(len(bits) // 8, "big")
    nal, zeros = bytearray(b"\x67"), 0
    for byte in raw:
        if zeros >= 2 and byte <= 3:
            nal.append(3)
            zeros = 0
        nal.append(byte)
        zeros = zeros + 1 if byte == 0 else 0
    slices = b"".join(b"\0\0\0\1" + bytes([kind]) + b"\xb8\x40\xff\xee" * 8 for kind in [0x65] + [0x41] * 40)
    open(target, "wb").write(b"\0\0\0\1" + bytes(nal) + b"\0\0\0\1\x68\xce\x38\x80" + slices)


def lpcm(target, wave):
    pcm = [int(400000 * math.sin(i * 0.05)) for i in range(960 * 40)]
    out = bytearray()
    for frame in range(40):
        clock = frame * 1800 + 9000
        out += b"\0\0\1\xba" + bytes([0x44 | clock >> 27 & 0x38 | clock >> 28 & 3, clock >> 20 & 255, 4 | clock >> 12 & 0xF8 | clock >> 13 & 3, clock >> 5 & 255, 4 | clock << 3 & 0xF8, 1, 0, 0x27, 0x13, 0xF8])
        stamp = clock + 9000
        head = bytes([0x81, 0x80, 5, 0x21 | stamp >> 29 & 14, stamp >> 22 & 255, 1 | stamp >> 14 & 254, stamp >> 7 & 255, 1 | stamp << 1 & 254]) + bytes([0xA0, 1, 0, 4, 0, 0x40, 0x80])
        body = bytearray()
        for i in range(0, 960, 2):
            a, b = (v & 0xFFFFF for v in pcm[frame * 960 + i:frame * 960 + i + 2])
            body += struct.pack(">HH", a >> 4, b >> 4) + bytes([(a & 15) << 4 | b & 15])
        out += b"\0\0\1\xbd" + struct.pack(">H", len(head) + len(body)) + head + body
    open(target, "wb").write(out + b"\0\0\1\xb9")
    open(wave, "wb").write(b"".join(struct.pack("<f", v / 524288) for v in pcm))


if __name__ == "__main__":
    {"flv": flv, "magic": magic, "huff": huff, "order": order, "lpcm": lpcm}[sys.argv[1]](*sys.argv[2:])

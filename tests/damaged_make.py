import math
import os
import random
import struct
import subprocess
import sys


def ffmpeg(*args):
    subprocess.run([os.environ.get("FFMPEG", "ffmpeg"), "-nostdin", "-v", "error", "-y", *args], check=True)


def flv(target, change=None):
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

    def put(tag, body):
        out.extend(tag[:1] + len(body).to_bytes(3, "big") + tag[4:11] + body + struct.pack(">I", 11 + len(body)))

    for i in range(0 if change else 4097):
        put(config, config[11:] + struct.pack(">H", i))
    if change:
        put(config, config[11:])
    put(picture, picture[11:16] + (change or b"") + picture[16:])
    open(target, "wb").write(out)


def stranger(target):
    unit = parameters(0x90000000, 0, 0, 0, 1)
    flv(target, struct.pack(">I", len(unit)) + unit)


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


def parameters(*values):
    bits = ""

    def ue(value):
        nonlocal bits
        code = bin(value + 1)[2:]
        bits += "0" * (len(code) - 1) + code

    bits += "01000010" "11000000" "00011110"
    for value in values:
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
    return bytes(nal)


def order(target):
    slices = b"".join(b"\0\0\0\1" + bytes([kind]) + b"\xb8\x40\xff\xee" * 8 for kind in [0x65] + [0x41] * 40)
    open(target, "wb").write(b"\0\0\0\1" + parameters(0, 0, 0, 0x70000000, 1) + b"\0\0\0\1\x68\xce\x38\x80" + slices)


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


def loud(target):
    pcm = [0.3 * math.sin(i * 0.06) for i in range(44100)]
    pcm[9000], pcm[15000], pcm[20000], pcm[30000] = float("nan"), float("inf"), 3e38, -1e10
    body = struct.pack("<44100f", *pcm)
    head = struct.pack("<4sI8sIHHIIHH4sI", b"RIFF", 36 + len(body), b"WAVEfmt ", 16, 3, 1, 44100, 176400, 4, 32, b"data", len(body))
    open(target, "wb").write(head + body)


def stereo(target, rate, pairs):
    body = b"".join(struct.pack("<hh", *pair) for pair in pairs)
    head = struct.pack("<4sI8sIHHIIHH4sI", b"RIFF", 36 + len(body), b"WAVEfmt ", 16, 1, 2, rate, rate * 4, 4, 16, b"data", len(body))
    open(target, "wb").write(head + body)


def clicks(target):
    stereo(target, 48000, ([535 if i % 1172 == 0 else 0] * 2 for i in range(24576)))


def noise(target, rate):
    pick = random.Random(5)
    stereo(target, int(rate), ((pick.randint(-32000, 32000), pick.randint(-32000, 32000)) for _ in range(48000)))


def hiss(target, rate):
    pick = random.Random(5)
    stereo(target, int(rate), ([pick.randint(-32000, 32000)] * 2 for _ in range(48000)))


def fields(target):
    sets = "67640015ac562444d8088000000300800000190f8a14c4c0", "68f88a3cb22c"
    open(target, "wb").write(b"".join(b"\0\0\0\1" + bytes.fromhex(unit) for unit in (*sets, "658882031fd7", "658882031fd7", "65888202dfd7eab0")))


def vast(target):
    key = bytes.fromhex("824983422ffffffff0000780") + bytes(range(1, 256)) * 2
    open(target, "wb").write(b"DKIF\0\0\x20\0VP90" + struct.pack("<HHIIIIIQ", 64, 64, 30, 1, 1, 0, len(key), 0) + key)


def hevc(clean, target):
    ffmpeg("-f", "lavfi", "-i", "testsrc2=size=640x360:rate=30", "-frames:v", "90", "-c:v", "libx265", "-preset", "veryfast", "-x265-params", "log-level=none:keyint=90:min-keyint=90:scenecut=0:no-wpp=1:slices=1:bframes=0", "-pix_fmt", "yuv420p", "-tag:v", "hvc1", clean)
    data = bytearray(open(clean, "rb").read())
    packets = subprocess.run([os.environ.get("FFPROBE", "ffprobe"), "-v", "error", "-select_streams", "v", "-show_entries", "packet=pos,size", "-of", "csv=p=0", clean], check=True, capture_output=True, text=True).stdout.split()
    size, at = (int(value) for value in packets[40].strip(",").split(",")[:2])
    data[at + size // 3:at + size * 2 // 3] = bytes(size * 2 // 3 - size // 3)
    open(target, "wb").write(data)


def held(tool, clean, target, *more):
    def pictures(name, *extra):
        shown = subprocess.run([tool, "frames", name, "--list", ",".join(map(str, range(90))), *extra], capture_output=True)
        size = 640 * 360 * 3 // 2
        fed = sum(int(line.split()[5]) for line in shown.stderr.decode().splitlines() if line.startswith("seek "))
        return [shown.stdout[i:i + size] for i in range(0, len(shown.stdout), size)], fed
    whole, damaged = pictures(clean, "--software")[0], pictures(target, *more)
    first = next(i for i in range(90) if damaged[0][i] != whole[i])
    back = [i for i in range(first, 90) if damaged[0][i] in whole[:first - 1]]
    print(len(damaged[0]), "pictures, damaged from", first, "stepping back at", back, "samples fed", damaged[1])
    sys.exit(0 if len(damaged[0]) == 90 and first > 5 and not back and damaged[1] < 600 else 1)


if __name__ == "__main__":
    {"flv": flv, "stranger": stranger, "magic": magic, "huff": huff, "order": order, "lpcm": lpcm, "loud": loud, "clicks": clicks, "noise": noise, "hiss": hiss, "fields": fields, "vast": vast, "hevc": hevc, "held": held}[sys.argv[1]](*sys.argv[2:])

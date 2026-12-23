import os
import random
import struct
import subprocess
import sys
import zlib

FFMPEG = os.environ.get("FFMPEG", "ffmpeg")
OUT = sys.argv[1]
MOVE = "testsrc2=size=%s:rate=%s:duration=%s,noise=alls=12:allf=t"
BEEP = "aevalsrc='0.4*sin(2*PI*440*t)*lt(mod(t\\,1)\\,0.3)|0.3*sin(2*PI*880*t)*lt(mod(t\\,0.7)\\,0.2)':s=%d:d=%s"


def video(size="320x240", rate="25", seconds="3"):
    return ["-f", "lavfi", "-i", MOVE % (size, rate, seconds)]


def sound(rate=48000, seconds="3"):
    return ["-f", "lavfi", "-i", BEEP % (rate, seconds)]


def make(name, *words):
    path = os.path.join(OUT, name)
    if os.path.exists(path):
        return
    if subprocess.run([FFMPEG, "-nostdin", "-v", "error", "-y", *words, path], stderr=subprocess.PIPE).returncode != 0 and os.path.exists(path):
        os.remove(path)


def data(name):
    path = os.path.join(OUT, name)
    return open(path, "rb").read() if os.path.exists(path) else b""


def craft(name, bytes_):
    if bytes_:
        with open(os.path.join(OUT, name), "wb") as out:
            out.write(bytes_)


X264 = ["-c:v", "libx264", "-preset", "veryfast", "-pix_fmt", "yuv420p", "-g", "25", "-bf", "2"]


def flv():
    make("flv_h264_aac.flv", *video(), *sound(44100), *X264, "-c:a", "aac")
    make("flv_h264_mp3.flv", *video("640x360", "30000/1001"), *sound(44100), *X264, "-c:a", "libmp3lame")
    make("flv_hevc_aac.flv", *video(), *sound(), "-c:v", "libx265", "-x265-params", "log-level=error", "-pix_fmt", "yuv420p", "-c:a", "aac")
    make("flv_av1_opus.flv", *video(), *sound(), "-c:v", "libsvtav1", "-pix_fmt", "yuv420p", "-g", "25", "-c:a", "libopus")
    make("flv_vp9_flac.flv", *video(), *sound(), "-c:v", "libvpx-vp9", "-deadline", "realtime", "-cpu-used", "8", "-pix_fmt", "yuv420p", "-c:a", "flac")
    make("flv_spark_mp3.flv", *video(), *sound(44100), "-c:v", "flv", "-g", "25", "-q:v", "2", "-c:a", "libmp3lame")
    make("flv_spark_odd.flv", *video("330x250", "15"), *sound(22050), "-c:v", "flv", "-g", "40", "-q:v", "12", "-mbd", "rd", "-flags", "+mv4", "-c:a", "adpcm_swf")
    make("flv_spark_low.flv", *video("176x144", "10"), *sound(11025), "-c:v", "flv", "-g", "300", "-q:v", "31", "-ac", "1", "-c:a", "adpcm_swf")
    make("flv_spark_high.flv", *video("352x288", "25", "1"), *sound(44100, "1"), "-c:v", "flv", "-g", "10", "-qmin", "1", "-q:v", "1", "-c:a", "pcm_s16le")
    make("flv_spark_law.flv", *video(seconds="1"), *sound(8000, "1"), "-c:v", "flv", "-ac", "1", "-c:a", "pcm_mulaw")
    make("flv_late_sound.flv", *video(), "-itsoffset", "0.5", *sound(44100), *X264, "-map", "0:v", "-map", "1:a", "-c:a", "aac")
    make("flv_two_sounds.flv", *video(), *sound(), "-f", "lavfi", "-i", "sine=1000:r=48000:d=3", *X264, "-map", "0:v", "-map", "1:a", "-map", "2:a", "-c:a", "aac")
    plain = data("flv_spark_mp3.flv")
    craft("flv_cut.flv", plain[:len(plain) * 2 // 3])
    craft("flv_joined.flv", plain + plain[13:])
    where = 13
    for _ in range(40):
        where += 15 + int.from_bytes(plain[where + 1:where + 4], "big") if where + 4 < len(plain) else 0
    craft("flv_garbage.flv", plain[:where] + bytes(range(1, 200)) * 9 + plain[where:])


MPEG2 = ["-c:v", "mpeg2video", "-g", "15", "-bf", "2", "-b:v", "6M", "-maxrate", "9M", "-bufsize", "1835k"]
DVD = ["-f", "dvd"]
NTSC = "30000/1001"


def pulldown(stream):
    at = group = base = shown = 0
    while (at := stream.find(b"\0\0\1", at)) >= 0:
        code = stream[at + 3]
        if code == 0xB8:
            base, group = base + group, 0
        elif code == 0:
            shown = base + (stream[at + 4] << 2 | stream[at + 5] >> 6)
            group += 1
        elif code == 0xB5 and stream[at + 4] >> 4 == 8:
            top, again = ((1, 1), (0, 0), (0, 1), (1, 0))[shown % 4]
            stream[at + 7] = stream[at + 7] & ~0x82 | top << 7 | again << 1
            stream[at + 8] |= 0x80
        at += 4
    return bytes(stream)


def core(name, plain, frames):
    count = len(frames) // 1792
    out, counter, sent = bytearray(), 0, 0
    for at in range(0, len(plain) - 191, 192):
        packet = bytearray(plain[at:at + 192])
        if (packet[5] & 31) << 8 | packet[6] == 0x1100:
            begin = 8 + (1 + packet[8] if packet[7] & 0x20 else 0)
            while packet[5] & 0x40 and sent < count:
                stamp = 133200 + sent * 2880
                clock = packet[begin + 9:begin + 14]
                if stamp > (clock[0] >> 1 & 7) << 30 | clock[1] << 22 | clock[2] >> 1 << 15 | clock[3] << 7 | clock[4] >> 1:
                    break
                mark = bytes([0x21 | stamp >> 29 & 14, stamp >> 22 & 255, stamp >> 14 & 254 | 1, stamp >> 7 & 255, stamp << 1 & 254 | 1])
                body = b"\0\0\1\xfd" + (1792 + 11).to_bytes(2, "big") + b"\x84\x81\x08" + mark + b"\x01\x81\x76" + frames[sent * 1792:sent * 1792 + 1792]
                for piece in range(0, len(body), 184):
                    load = body[piece:piece + 184]
                    pad = 184 - len(load)
                    field = b"" if not pad else bytes([pad - 1]) + (b"\0" + b"\xff" * (pad - 2) if pad > 1 else b"")
                    out += packet[:4] + bytes([0x47, (0 if piece else 0x40) | 0x11, 0, (0x30 if pad else 0x10) | counter]) + field + load
                    counter = counter + 1 & 15
                sent += 1
            packet[7] = packet[7] & 0xF0 | counter
            counter = counter + 1 & 15
        out += packet
    craft(name, bytes(out))


def ps():
    make("ps_mpeg1.mpg", *video("352x240", NTSC), *sound(44100), "-c:v", "mpeg1video", "-g", "15", "-bf", "2", "-b:v", "2M", "-c:a", "mp2", "-f", "mpeg")
    make("ps_vcd.mpg", *video("352x288"), *sound(44100), "-target", "pal-vcd")
    make("ps_mpeg2.mpg", *video("720x480", NTSC), *sound(), *MPEG2, "-c:a", "mp2", *DVD)
    make("ps_ac3.vob", *video("720x576"), *sound(), *MPEG2, "-flags", "+ildct+ilme", "-c:a", "ac3", *DVD)
    make("ps_low.vob", *video("352x288"), *sound(), "-c:v", "mpeg2video", "-g", "15", "-bf", "0", "-b:v", "300k", "-maxrate", "2M", "-bufsize", "1835k", "-c:a", "ac3", *DVD)
    make("ps_dts.vob", *video("720x576"), *sound(), *MPEG2, "-c:a", "dca", "-strict", "-2", "-b:a", "768k", *DVD)
    make("ps_lpcm.vob", *video("720x576"), *sound(), *MPEG2, "-c:a", "pcm_dvd", *DVD)
    make("ps_lpcm24.vob", *video("720x576"), *sound(), *MPEG2, "-ac", "2", "-c:a", "pcm_dvd", "-sample_fmt", "s32", *DVD)
    make("ps_lpcm_mono24.vob", *video("720x576"), "-f", "lavfi", "-i", "sine=600:r=96000:d=3", *MPEG2, "-c:a", "pcm_dvd", "-sample_fmt", "s32", *DVD)
    make("ps_two_sounds.vob", *video("720x576"), *sound(), "-f", "lavfi", "-i", "sine=1000:r=48000:d=3", *MPEG2, "-map", "0:v", "-map", "1:a", "-map", "2:a", "-c:a:0", "ac3", "-c:a:1", "mp2", *DVD)
    make("ps_h264.mpg", *video(), *sound(), *X264, "-c:a", "mp2", "-f", "vob")
    make("ps_late.vob", *video("720x576"), "-itsoffset", "0.5", *sound(), *MPEG2, "-map", "0:v", "-map", "1:a", "-c:a", "ac3", *DVD)
    make("ts_mpeg2.ts", *video("720x576"), *sound(), *MPEG2, "-c:a", "mp2")
    make("ts_mpeg1.ts", *video("352x240", NTSC), *sound(), "-c:v", "mpeg1video", "-g", "15", "-bf", "2", "-b:v", "2M", "-c:a", "mp2")
    make("ts_dts.ts", *video(), *sound(), *X264, "-c:a", "dca", "-strict", "-2", "-b:a", "768k")
    for name, words in (("lpcm", ["-c:a", "pcm_bluray"]), ("lpcm24", ["-c:a", "pcm_bluray", "-sample_fmt", "s32"]), ("lpcm51", ["-ac", "6", "-c:a", "pcm_bluray"]),
                        ("lpcm_mono", ["-ac", "1", "-c:a", "pcm_bluray"]), ("truehd", ["-c:a", "truehd", "-strict", "-2"])):
        make("bd_%s.m2ts" % name, *video(), *sound(), *X264, *words, "-mpegts_m2ts_mode", "1")
    make("ps_film0.m2v", *video("720x480", NTSC), *MPEG2, "-flags", "+ildct+ilme")
    craft("ps_film.m2v", pulldown(bytearray(data("ps_film0.m2v"))))
    make("ps_film.vob", "-fflags", "+genpts", "-i", os.path.join(OUT, "ps_film.m2v"), "-c", "copy", "-f", "vob")
    make("bd_core.ac3", *sound(), "-ac", "2", "-c:a", "ac3", "-b:a", "448k")
    core("bd_truehd_core.m2ts", data("bd_truehd.m2ts"), data("bd_core.ac3"))
    whole = data("ps_ac3.vob")
    craft("ps_cut.vob", whole[:len(whole) * 2 // 3 + 77])
    craft("ps_joined.vob", whole + whole)
    middle = len(whole) // 2 // 2048 * 2048
    craft("ps_garbage.vob", whole[:middle] + bytes(range(3, 200)) * 9 + whole[middle:])


def avi(name, tag, width, height, bits, extra, frames):
    def box(kind, *parts):
        body = b"".join(parts)
        return kind + struct.pack("<I", len(body)) + body + b"\0" * (len(body) & 1)
    size = max(map(len, frames))
    main = struct.pack("<14I", 40000, 0, 0, 0x10, len(frames), 0, 1, size, width, height, 0, 0, 0, 0)
    head = b"vids" + tag + struct.pack("<10I4H", 0, 0, 0, 1, 25, 0, len(frames), size, 0, 0, 0, 0, width, height)
    form = struct.pack("<IiiHH4sIiiII", 40 + len(extra), width, height, 1, bits, tag, size, 0, 0, 0, 0) + extra
    movie, index = b"movi", b""
    for frame in frames:
        index += b"00dc" + struct.pack("<3I", 0x10, len(movie), len(frame))
        movie += box(b"00dc", frame)
    lists = box(b"LIST", b"hdrl", box(b"avih", main), box(b"LIST", b"strl", box(b"strh", head), box(b"strf", form)))
    craft(name, box(b"RIFF", b"AVI ", lists, box(b"LIST", movie), box(b"idx1", index)))


def huff():
    quick = lambda size="320x240": video(size, "25", "0.4")
    for predict in ("left", "plane", "median"):
        make("hf_422_%s.avi" % predict, *quick(), "-c:v", "huffyuv", "-pix_fmt", "yuv422p", "-pred", predict)
        make("hf_422_tall_%s.avi" % predict, *quick("352x576"), "-c:v", "huffyuv", "-pix_fmt", "yuv422p", "-pred", predict)
        make("hf_420_%s.avi" % predict, *quick(), "-c:v", "ffvhuff", "-pix_fmt", "yuv420p", "-pred", predict)
        make("hf_420_tall_%s.mkv" % predict, *quick("352x576"), "-c:v", "ffvhuff", "-pix_fmt", "yuv420p", "-pred", predict, "-context", "1")
        make("hf_422p10_%s.mkv" % predict, *quick("352x576"), "-c:v", "ffvhuff", "-pix_fmt", "yuv422p10le", "-pred", predict)
    for predict in ("left", "plane"):
        make("hf_rgb_%s.avi" % predict, *quick(), "-c:v", "huffyuv", "-pix_fmt", "rgb24", "-pred", predict)
        make("hf_rgba_%s.avi" % predict, *video("352x576", "25", "0.4"), "-vf", "format=rgba,geq=r='r(X,Y)':g='g(X,Y)':b='b(X,Y)':a='mod(X*3+Y,256)'", "-c:v", "huffyuv", "-pix_fmt", "bgra", "-pred", predict)
    for kind in ("yuv444p", "yuv411p", "yuv410p", "yuv440p", "gray", "gray16le", "yuva420p", "yuva422p10le", "yuva444p", "gbrp", "gbrap", "gbrp10le", "gbrp12le", "gbrp16le", "yuv420p9le", "yuv420p10le",
                 "yuv422p12le", "yuv444p14le", "yuv444p16le"):
        veil = ["-vf", "format=%s,geq=lum='lum(X,Y)':cb='cb(X,Y)':cr='cr(X,Y)':a='mod(X*3+Y,%d)'" % (kind, 1024 if "10" in kind else 256)] if kind.startswith("yuva") else []
        make("hf_%s.mkv" % kind, *quick(), *veil, "-c:v", "ffvhuff", "-pix_fmt", kind, "-pred", "median")
    make("hf_context.avi", *quick(), "-c:v", "huffyuv", "-pix_fmt", "yuv422p", "-context", "1", "-pred", "median")
    noise = random.Random(5)
    for bits in (16, 17, 18, 19, 20, 24, 25, 26, 27, 32, 33, 34, 35):
        tall = 304 if bits % 2 else 96
        avi("hf_old_%d.avi" % bits, b"HFYU", 128, tall, bits, b"", [noise.randbytes(128 * tall * 6) for _ in range(3)])
    for source, predict in (("hf_422_left.avi", "yuv"), ("hf_rgb_left.avi", "rgb")):
        plain = data(source)
        at = plain.find(b"strf") + 8
        room = struct.unpack("<I", plain[at:at + 4])[0]
        slices, table = b"", b""
        for _ in range(4):
            table += struct.pack("<2I", len(slices), 200000)
            slices += noise.randbytes(200000)
        frame = slices + table + struct.pack("<4I", 0, 4, 60, len(slices))
        avi("hf_mt_%s.avi" % predict, b"HYMT", 320, 240, struct.unpack("<H", plain[at + 14:at + 16])[0], plain[at + 40:at + room], [frame] * 2)


def cfhd():
    make("cf_422.mov", *video("640x352", "25", "1"), "-c:v", "cfhd", "-pix_fmt", "yuv422p10le")
    make("cf_422.avi", *video("640x352", "25", "0.4"), *sound(48000, "0.4"), "-c:v", "cfhd", "-pix_fmt", "yuv422p10le")
    make("cf_422.mkv", *video("640x352", "25", "0.4"), "-c:v", "cfhd", "-pix_fmt", "yuv422p10le")
    make("cf_hd.mov", *video("1920x1080", "25", "0.2"), "-c:v", "cfhd", "-pix_fmt", "yuv422p10le", "-quality", "film3+")
    make("cf_small.mov", *video("160x98", "25", "0.4"), "-c:v", "cfhd", "-pix_fmt", "yuv422p10le", "-quality", "low")
    make("cf_444.mov", *video("640x352", "25", "0.4"), "-c:v", "cfhd", "-pix_fmt", "gbrp12le")
    make("cf_4444.mov", *video("640x352", "25", "0.4"), "-vf", "format=gbrap12le,geq=r='r(X,Y)':g='g(X,Y)':b='b(X,Y)':a='mod(X*8+Y,4096)'", "-c:v", "cfhd", "-pix_fmt", "gbrap12le", "-quality", "film3+")
    for name, old, new in (("fields", b"\0\x44\0\1", b"\0\x44\0\0"), ("steps", b"\0\x48\0\1", b"\0\x48\0\x12"), ("plain", b"\0\x34\0\3", b"\0\x34\0\5")):
        craft("cf_%s.mov" % name, data("cf_422.mov").replace(old, new))



def klv(b):
    at = 0
    while at + 17 <= len(b):
        size, lead = b[at + 16], 17
        if size & 128:
            lead += size & 127
            size = int.from_bytes(b[at + 17:at + lead], "big")
        yield b[at:at + 16], b[at + lead:at + lead + size], b[at:at + lead + size]
        at += lead + size


def mxf():
    tone = lambda t: sound(48000, t)
    make("mx_long.mxf", *video("640x352"), *tone("3"), "-c:v", "mpeg2video", "-g", "12", "-bf", "2", "-b:v", "6M", "-c:a", "pcm_s16le")
    make("mx_intra.mxf", *video("640x352", "30000/1001", "1"), *tone("1"), "-c:v", "mpeg2video", "-g", "1", "-b:v", "20M", "-c:a", "pcm_s24le")
    make("mx_xdcam.mxf", *video("1920x1080", "25", "1"), *tone("1"), *tone("1"), "-map", "0", "-map", "1", "-map", "2", "-c:v", "mpeg2video", "-pix_fmt", "yuv422p", "-b:v", "50M", "-bf", "2", "-flags", "+ildct+ilme", "-c:a", "pcm_s24le")
    make("mx_h264.mxf", *video("640x352", "50"), *tone("3"), *X264, "-c:a", "pcm_s16le")
    make("mx_h264_open.mxf", *video("640x352", "24000/1001"), *X264, "-x264-params", "open-gop=1:b-pyramid=2:bframes=5:b-adapt=0")
    for name, fields, params in (("p", "", ""), ("i", "interlace,", ":tff=1")):
        make("mx_avci_%s.mxf" % name, *video("1920x1080", "25", "0.4"), "-vf", fields + "format=yuv422p10le", "-c:v", "libx264", "-x264-params", "avcintra-class=100:keyint=1" + params, "-r", "25")
    make("mx_dnx.mxf", *video("1920x1080", "25", "0.4"), *tone("0.4"), "-c:v", "dnxhd", "-pix_fmt", "yuv422p", "-b:v", "120M", "-c:a", "pcm_s16le")
    make("mx_dnx_i.mxf", *video("1920x1080", "25", "0.4"), "-c:v", "dnxhd", "-pix_fmt", "yuv422p10le", "-b:v", "185M", "-flags", "+ildct+ilme")
    make("mx_dnxhr.mxf", *video("1280x720", "25", "0.4"), "-c:v", "dnxhd", "-profile:v", "dnxhr_hqx", "-pix_fmt", "yuv422p10le")
    make("mx_prores.mxf", *video("640x352", "25", "1"), *tone("1"), "-c:v", "prores_ks", "-profile:v", "hq", "-c:a", "pcm_s24le")
    make("mx_prores_i.mxf", *video("720x576", "25", "0.4"), "-c:v", "prores_ks", "-flags", "+ildct+ilme")
    make("mx_dv.mxf", *video("720x576", "25", "1"), *tone("1"), "-c:v", "dvvideo", "-pix_fmt", "yuv420p", "-c:a", "pcm_s16le")
    make("mx_dv50.mxf", *video("720x480", "30000/1001", "1"), "-c:v", "dvvideo", "-pix_fmt", "yuv422p")
    make("mx_dvhd.mxf", *video("1440x1080", "25", "0.4"), "-c:v", "dvvideo", "-pix_fmt", "yuv422p")
    make("mx_d10.mxf", *video("720x576", "25", "1"), "-f", "lavfi", "-i", "anoisesrc=r=48000:d=1:a=0.1", "-ac", "4", *"-c:v mpeg2video -pix_fmt yuv422p -g 1 -intra_vlc 1 -non_linear_quant 1 -qmin 1 -qmax 12 -b:v 50M -minrate 50M -maxrate 50M -bufsize 2000000 -rc_init_occupancy 2000000 -flags +ildct+low_delay -intra_dc_precision 2 -ps 1 -c:a pcm_s16le -f mxf_d10".split())
    make("mx_atom.mxf", *video("1920x1080", "25", "0.4"), "-c:v", "dnxhd", "-pix_fmt", "yuv422p", "-b:v", "120M", "-f", "mxf_opatom")
    make("mx_atom_sound.mxf", *tone("2"), "-c:a", "pcm_s16le", "-ac", "1", "-f", "mxf_opatom")
    make("mx_jp2.mxf", *video("320x240", "25", "0.4"), "-c:v", "jpeg2000", "-pix_fmt", "yuv422p10le")
    for name in ("mx_long.mxf", "mx_h264.mxf"):
        whole = data(name)
        if not whole:
            continue
        parts, at, clip, table = list(klv(whole)), 0, b"", b""
        flags = []
        for key, value, _ in parts:
            if key[4:10] == bytes.fromhex("025301010d01") and key[12:14] == b"\1\x10":
                spot = value.find(b"\x3f\x0a")
                count, step = struct.unpack(">2I", value[spot + 4:spot + 12])
                flags += [value[spot + 12 + i * step:spot + 15 + i * step] for i in range(count)]
        out, wrote, index = b"", False, 0
        for key, value, _ in parts:
            if key[4:12] == bytes.fromhex("010201010d010301") and key[12] == 0x15:
                table += flags[index] + struct.pack(">Q", len(clip))
                clip += value
                index += 1
        for key, value, raw in parts:
            if key[4:12] == bytes.fromhex("010201010d010301"):
                if key[12] == 0x15 and not wrote:
                    wrote = True
                    out += key + b"\x88" + struct.pack(">Q", len(clip)) + clip
                continue
            if key[4:10] == bytes.fromhex("025301010d01") and key[12:14] == b"\1\x10":
                if table is None:
                    continue
                body = value[:value.find(b"\x3f\x0a")].replace(b"\x3f\x0d\0\x08" + value[value.find(b"\x3f\x0d") + 4:][:8], b"\x3f\x0d\0\x08" + struct.pack(">Q", index))
                entries = struct.pack(">2I", index, 11) + table
                body += b"\x3f\x0a" + struct.pack(">H", min(len(entries), 65535)) + entries
                raw = key + b"\x83" + len(body).to_bytes(3, "big") + body
                table = None
            out += raw
        craft(name.replace(".mxf", "_clip.mxf"), out)
    whole = data("mx_avci_p.mxf")
    for name in ("p", "i"):
        whole = bytearray(data("mx_avci_%s.mxf" % name))
        for at in range(len(whole) - 4):
            if whole[at:at + 3] == b"\0\0\1" and whole[at + 3] & 31 in (7, 8) and whole[at + 3] & 128 == 0:
                whole[at + 3] = 12
        craft("mx_avci_%s_bare.mxf" % name, bytes(whole))


def tape():
    noise = ["-f", "lavfi", "-i", "anoisesrc=r=48000:d=3:a=0.3", "-ac", "2"]
    make("dv_pal.dv", *video("720x576"), *noise, "-c:v", "dvvideo", "-pix_fmt", "yuv420p")
    make("dv_ntsc.dv", *video("720x480", "30000/1001"), *noise, "-c:v", "dvvideo", "-pix_fmt", "yuv411p")
    make("dv_50.dv", *video("720x480", "30000/1001"), *noise, "-c:v", "dvvideo", "-pix_fmt", "yuv422p")
    make("dv_1080.dv", *video("1280x1080", "30000/1001", "0.5"), *noise, "-c:v", "dvvideo", "-pix_fmt", "yuv422p", "-shortest")
    make("dv_720.dv", *video("960x720", "60000/1001", "0.5"), "-c:v", "dvvideo", "-pix_fmt", "yuv422p")
    make("dv_mute.dv", *video("720x576"), "-c:v", "dvvideo", "-pix_fmt", "yuv420p")
    pal = data("dv_pal.dv")
    craft("dv_quiet.dv", b"".join(pal[i * 144000:(i + 1) * 144000].replace(b"\x50", b"\x51") if 20 <= i < 30 else pal[i * 144000:(i + 1) * 144000] for i in range(75)))


def plain():
    make("ra_avc.h264", *video("640x352"), *X264)
    make("ra_avc_film.h264", *video("640x352", "24000/1001"), *X264, "-x264-params", "open-gop=1:bframes=5:b-pyramid=2:b-adapt=0:aud=1")
    make("ra_avc_tff.h264", *video("720x576"), *X264, "-x264-params", "tff=1")
    make("ra_hevc.hevc", *video("640x352", "24000/1001"), "-c:v", "libx265", "-preset", "ultrafast", "-x265-params", "log-level=none:bframes=4:b-pyramid=1:open-gop=1:keyint=24", "-pix_fmt", "yuv420p")
    make("ra_hevc10.hevc", *video("640x352", "50", "1"), "-c:v", "libx265", "-preset", "ultrafast", "-x265-params", "log-level=none:bframes=3", "-pix_fmt", "yuv420p10le")
    make("ra_two.m2v", *video("720x576"), "-c:v", "mpeg2video", "-bf", "2", "-b:v", "6M")
    make("ra_core.dts", *sound(48000), "-ac", "6", "-c:a", "dca", "-strict", "-2")
    make("ra_loud.thd", *sound(48000), "-ac", "6", "-c:a", "truehd", "-strict", "-2")
    make("ra_loud96.thd", *sound(96000), "-c:a", "truehd", "-strict", "-2")
    make("ra_loud.mlp", *sound(48000), "-c:a", "mlp", "-strict", "-2")
    make("ra_one.m1v", *video("352x288"), "-c:v", "mpeg1video", "-bf", "2", "-b:v", "2M")


def magic():
    for name, fmt, pred in (("420", "yuv420p", "left"), ("422", "yuv422p", "gradient"), ("444", "yuv444p", "median"), ("rgb", "gbrp", "gradient"), ("rgb_left", "gbrp", "left"), ("gray", "gray", "median")):
        make("mg_%s.avi" % name, *video("638x354", "25", "0.4"), "-c:v", "magicyuv", "-pix_fmt", fmt, "-pred", pred, "-slices", "4")
    make("mg_420.mkv", *video("640x352", "25", "0.4"), "-c:v", "magicyuv", "-pix_fmt", "yuv420p", "-pred", "median")
    make("mg_hd.avi", *video("1920x1080", "25", "0.2"), "-vf", "noise=alls=20", "-c:v", "magicyuv", "-pix_fmt", "yuv420p", "-pred", "median")
    veil = "format=gbrap,geq=r='r(X,Y)':g='g(X,Y)':b='b(X,Y)':a='mod(X*3+Y,256)'"
    make("mg_rgba.avi", *video("640x352", "25", "0.4"), "-vf", veil, "-c:v", "magicyuv", "-pix_fmt", "gbrap", "-pred", "median")
    make("mg_yuva.avi", *video("640x352", "25", "0.4"), "-vf", veil + ",format=yuva444p", "-c:v", "magicyuv", "-pix_fmt", "yuva444p")
    noise = random.Random(5)
    kinds = ((0x65, 8, 3, 0, 0), (0x69, 8, 3, 1, 1), (0x6A, 8, 4, 0, 0), (0x6B, 8, 1, 0, 0), (0x6C, 10, 3, 1, 0), (0x76, 10, 3, 0, 0), (0x6D, 10, 3, 0, 0), (0x6E, 10, 4, 0, 0),
             (0x6F, 12, 3, 0, 0), (0x71, 14, 3, 0, 0), (0x73, 10, 1, 0, 0), (0x7B, 10, 3, 1, 1))
    for code, bits, planes, sx, sy in kinds:
        frames = []
        for field in (0, 2, 0):
            width, height, tall = 160, 96, 40
            parts = [(p, i) for p in range(planes) for i in range(3)]
            body, places = b"", []
            for p, i in parts:
                small = p in (1, 2)
                w, h = width >> (sx if small else 0), min(tall, height - i * tall) >> (sy if small else 0)
                places.append(len(body))
                body += bytes([noise.randrange(2), noise.randrange(1, 4)]) + noise.randbytes((w * h * bits + 7) // 8)
            table = bytes([planes]) + bytes(len(parts)) + (b"".join(b"%c%c" % (128 | bits, 255) for _ in range((1 << bits) // 256))) * planes
            first = 32 + 4 + 4 * len(parts) + len(table) - 4
            header = 32
            shift = 32 + 4 * len(parts) + 4 + len(table) - header
            frames.append(b"MAGY" + struct.pack("<I", header) + bytes([7, code, 0, 2, field, 0, 0, 0]) + struct.pack("<4I", width, height, width, tall) + b"\0\0\0\0" + b"".join(struct.pack("<I", at + shift) for at in places) + table + body)
        avi("mg_x%02x.avi" % code, b"MAGY", 160, 96, 24, b"", frames)


def apng():
    clear = "format=rgba,geq=r='r(X,Y)':g='g(X,Y)':b='b(X,Y)':a='if(lt(hypot(X-160-60*sin(T*3),Y-120),50),255,if(lt(X,40),128,0))'"
    make("ap_rgba.apng", "-f", "lavfi", "-i", "testsrc=size=320x240:rate=10:duration=2", "-vf", clear, "-c:v", "apng", "-plays", "0")
    make("ap_rgb.apng", "-f", "lavfi", "-i", "testsrc=size=320x240:rate=30000/1001:duration=1", "-c:v", "apng", "-pix_fmt", "rgb24")
    make("ap_pal.apng", "-f", "lavfi", "-i", "smptebars=size=320x240:rate=25:duration=1", "-vf", "drawbox=x='mod(t*200\\,280)':y=100:w=30:h=30:color=red:t=fill,format=pal8", "-c:v", "apng", "-pix_fmt", "pal8")
    make("ap_gray.apng", "-f", "lavfi", "-i", "testsrc=size=160x120:rate=25:duration=1", "-c:v", "apng", "-pix_fmt", "gray")
    make("ap_deep.apng", *video("160x120", "25", "0.4"), "-c:v", "apng", "-pix_fmt", "rgb48be")
    make("ap_still.png", *video("160x120", "1", "1"), "-c:v", "png", "-pix_fmt", "rgb24")
    noise = random.Random(9)
    chunk = lambda kind, body: struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))
    for name, hidden in (("mix", False), ("hidden", True)):
        out, seq = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">2I5B", 96, 64, 8, 6, 0, 0, 0)) + chunk(b"acTL", struct.pack(">2I", 40, 0)), 0
        if hidden:
            out += chunk(b"IDAT", zlib.compress(bytes(64 * (96 * 4 + 1))))
        for i in range(40):
            w, h = (96, 64) if i in (0, 20) else (noise.randrange(1, 97), noise.randrange(1, 65))
            x, y = noise.randrange(97 - w), noise.randrange(65 - h)
            out += chunk(b"fcTL", struct.pack(">5I2H2B", seq, w, h, x, y, noise.choice((1, 2, 5)), 25, noise.choice((0, 1)) if i == 0 else noise.randrange(3), 0 if i in (0, 20) else noise.randrange(2)))
            seq += 1
            colour = noise.randbytes(3)
            rows = b"".join(b"\0" + b"".join(colour + bytes([noise.choice((0, 255, 90, 200))]) for _ in range(w)) for _ in range(h))
            packed = zlib.compress(rows)
            half = len(packed) // 2
            for part in (packed[:half], packed[half:]):
                out += chunk(b"IDAT", part) if i == 0 and not hidden else chunk(b"fdAT", struct.pack(">I", seq) + part)
                seq += i > 0 or hidden
        craft("ap_%s.apng" % name, out + chunk(b"IEND", b""))


def simple():
    noise = ["-f", "lavfi", "-i", "anoisesrc=r=44100:d=2:a=0.4", "-ac", "2"]
    for kind in ("s8", "s16be", "s24be", "s32be", "f32be", "f64be", "mulaw", "alaw"):
        make("si_%s.au" % kind, *noise, "-c:a", "pcm_" + kind)
    for kind in ("u8", "s16le", "s24le", "f32le", "mulaw"):
        make("si_%s.w64" % kind, *noise, "-c:a", "pcm_" + kind)
    make("si_six.w64", "-f", "lavfi", "-i", "anoisesrc=r=48000:d=1:a=0.4", "-ac", "6", "-c:a", "pcm_s24le")
    make("si_ms.w64", *noise, "-c:a", "adpcm_ms")
    for kind in ("u8p", "s16p", "s32p", "fltp"):
        make("si_%s.wv" % kind, *noise, "-metadata", "title=Noise", "-metadata", "artist=Nobody", "-c:a", "wavpack", "-sample_fmt", kind)
    make("si_24.wv", *noise, "-c:a", "wavpack", "-sample_fmt", "s32p", "-bits_per_raw_sample", "24", "-compression_level", "3")
    make("si_six.wv", "-f", "lavfi", "-i", "anoisesrc=r=48000:d=3:a=0.4", "-ac", "6", "-c:a", "wavpack")
    make("si_mono.wv", "-f", "lavfi", "-i", "sine=r=96000:d=3", "-ac", "1", "-c:a", "wavpack")
    for kind in ("u8", "s16"):
        make("si_%s.tta" % kind, *noise, "-metadata", "title=Noise", "-metadata", "artist=Nobody", "-c:a", "tta", "-sample_fmt", kind)
    make("si_24.tta", "-f", "lavfi", "-i", "anoisesrc=r=48000:d=3:a=0.4", "-ac", "6", "-c:a", "tta", "-sample_fmt", "s32", "-bits_per_raw_sample", "24")
    picture = ["-f", "lavfi", "-i", "testsrc2=size=320x180:rate=25:duration=3", "-c:v", "libx264", "-pix_fmt", "yuv420p", "-bf", "2"]
    for count in (1, 2, 6):
        make("si_opus%d.ts" % count, "-f", "lavfi", "-i", "anoisesrc=r=48000:d=3:a=0.3:c=pink", *picture, "-ac", str(count), "-c:a", "libopus", "-b:a", "96k")
    make("si_opus_short.ts", "-f", "lavfi", "-i", "sine=r=48000:d=3", *picture, "-ac", "2", "-c:a", "libopus", "-b:a", "24k", "-frame_duration", "2.5")


def rleframe(noise, depth, width, height, whole):
    step, row = (2, (width + 15) // 16) if depth & 31 == 1 else (4, (width * (depth & 31) + 31) // 32)
    first, lines = (0, height) if whole else (noise.randrange(height // 2), noise.randrange(1, height // 2))
    out = b"" if whole else struct.pack(">4H", first, 0, lines, 0)
    for _ in range(lines):
        at, begin = 0, True
        if step == 4:
            at = 0 if whole else noise.randrange(row)
            out += bytes([at + 1])
        while at < row:
            count = noise.randrange(1, min(row - at, 90) + 1)
            kind = noise.randrange(1 if whole else 0, 3)
            kind = 2 if kind == 1 and count == 1 else kind
            if step == 2:
                out += bytes([(128 if begin else 0) | (count if kind == 0 else 0)])
                out += b"\xff" if kind == 0 else bytes([256 - count]) + noise.randbytes(2) if kind == 1 else bytes([count]) + noise.randbytes(2 * count)
                begin = False
            else:
                out += bytes([0, count + 1]) if kind == 0 else bytes([256 - count]) + noise.randbytes(4) if kind == 1 else bytes([count]) + noise.randbytes(4 * count)
            at += count
        if step == 4:
            out += b"\xff"
    out += b"\0\0" if step == 2 else b"\0"
    return struct.pack(">IH", len(out) + 6, 0 if whole else 8) + out


def quicktime(name, depth, width, height, colors, frames):
    box = lambda kind, *body: struct.pack(">I", 8 + sum(map(len, body))) + kind + b"".join(body)
    full = lambda kind, *body: box(kind, b"\0\0\0\0", *body)
    n, square = len(frames), struct.pack(">9I", 65536, 0, 0, 0, 65536, 0, 0, 0, 1 << 30)
    table = b"" if colors is None else struct.pack(">I2H", 0, 0x8000, len(colors) - 1) + b"".join(struct.pack(">4H", 0, *(v * 257 for v in c)) for c in colors)
    entry = box(b"rle ", bytes(6), struct.pack(">H", 1), bytes(16), struct.pack(">2H2I", width, height, 72 << 16, 72 << 16), bytes(4), struct.pack(">H", 1), bytes(32),
                struct.pack(">2H", depth, 65535 if colors is None else 0), table)
    head = box(b"ftyp", b"qt  \0\0\0\0qt  ")
    stbl = box(b"stbl", full(b"stsd", struct.pack(">I", 1), entry), full(b"stts", struct.pack(">3I", 1, n, 1)), full(b"stss", struct.pack(">2I", 1, 1)),
               full(b"stsc", struct.pack(">4I", 1, 1, n, 1)), full(b"stsz", struct.pack(">2I", 0, n), *(struct.pack(">I", len(f)) for f in frames)), full(b"stco", struct.pack(">2I", 1, len(head) + 8)))
    minf = box(b"minf", box(b"vmhd", struct.pack(">I4H", 1, 0, 0, 0, 0)), box(b"dinf", full(b"dref", struct.pack(">I", 1), box(b"url ", b"\0\0\0\1"))), stbl)
    mdia = box(b"mdia", full(b"mdhd", struct.pack(">4I2H", 0, 0, 25, n, 0, 0)), full(b"hdlr", b"mhlrvide", bytes(13)), minf)
    tkhd = box(b"tkhd", struct.pack(">6I", 15, 0, 0, 1, 0, n), bytes(16), square, struct.pack(">2I", width << 16, height << 16))
    mvhd = full(b"mvhd", struct.pack(">4I", 0, 0, 25, n), struct.pack(">IH", 65536, 256), bytes(10), square, bytes(24), struct.pack(">I", 2))
    craft(name, head + box(b"mdat", *frames) + box(b"moov", mvhd, box(b"trak", tkhd, mdia)))


def palette():
    noise = random.Random(4)
    for depth in (1, 2, 4, 8, 33, 34, 36, 40):
        for colors in (None, [tuple(noise.randbytes(3)) for _ in range(1 << (depth & 31))]):
            for width in (160, 158):
                frames = [rleframe(noise, depth, width, 90, i == 0) for i in range(12)]
                quicktime("pl_%d_%s_%d.mov" % (depth, "own" if colors else "mac", width), depth, width, 90, colors, frames)
    make("pl_gray.mov", "-f", "lavfi", "-i", "testsrc2=size=320x180:rate=25:duration=1", "-c:v", "qtrle", "-pix_fmt", "gray")

os.makedirs(OUT, exist_ok=True)
for group in sys.argv[2:]:
    globals()[group]()

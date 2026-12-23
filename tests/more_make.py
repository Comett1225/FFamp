import os
import subprocess
import sys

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


os.makedirs(OUT, exist_ok=True)
for group in sys.argv[2:]:
    globals()[group]()

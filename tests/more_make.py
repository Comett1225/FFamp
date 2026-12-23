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


os.makedirs(OUT, exist_ok=True)
for group in sys.argv[2:]:
    globals()[group]()

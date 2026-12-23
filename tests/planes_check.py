import os
import subprocess
import sys
import numpy

HERE = os.path.dirname(os.path.abspath(__file__))
AMEDIA = os.environ.get("AMEDIA", os.path.join(HERE, "..", "build", "ffamp"))
FFMPEG = os.environ.get("FFMPEG", "ffmpeg")
path, stepx, stepy = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
words = subprocess.run([AMEDIA, "videoinfo", path], capture_output=True, text=True, check=True).stdout.split()
found = dict(zip(words[0::2], words[1::2]))
width, height = map(int, found["size"].split("x"))
if sys.argv[4:5] == ["alpha"]:
    ours = numpy.frombuffer(subprocess.run([AMEDIA, "decode", path, "--bgra"], capture_output=True, check=True).stdout, dtype=numpy.uint8)[3::4].astype(int)
    raw = subprocess.run([FFMPEG, "-v", "error", "-i", path, "-vf", "extractplanes=a", "-fps_mode", "passthrough", "-f", "rawvideo", "-"], capture_output=True).stdout
    theirs = numpy.frombuffer(raw, dtype=numpy.uint8).astype(int) if len(raw) == len(ours) else numpy.frombuffer(raw, dtype="<u2").astype(int) / int(sys.argv[5]) * 255
    gap = float(numpy.abs(ours - theirs).max()) if len(ours) == len(theirs) else 999.0
    print(f"alpha {os.path.basename(path)}: {len(ours)} values from {int(theirs.min())} to {int(theirs.max())}, largest difference {gap:.2f}")
    sys.exit(0 if gap <= (0 if len(raw) == len(ours) else 1.5) else 1)
cw, ch = map(int, found["chroma"].split("x"))
deep = int(found["bits"]) > 8
kind = numpy.dtype("<u2") if deep else numpy.uint8
ours = numpy.frombuffer(subprocess.run([AMEDIA, "decode", path], capture_output=True, check=True).stdout, dtype=kind).reshape(-1, width * height + 2 * cw * ch)
good = len(ours) > 0
notes = []
for plane, name in enumerate("gbr" if sys.argv[4:5] == ["rgb"] else "yuv" if stepx else "y"):
    raw = subprocess.run([FFMPEG, "-v", "error", "-i", path, "-vf", "extractplanes=" + name, "-fps_mode", "passthrough", "-f", "rawvideo", "-"], capture_output=True).stdout
    w, h = (width, height) if plane == 0 else (cw // stepx, ch // stepy)
    size = raw and len(raw) // (len(ours) * w * h)
    theirs = numpy.frombuffer(raw, dtype="<u2" if size == 2 else numpy.uint8).reshape(-1, h, w).astype(int)
    start = 0 if plane == 0 else width * height + (plane - 1) * cw * ch
    mine = ours[:, start:start + (width * height if plane == 0 else cw * ch)].reshape(len(ours), height if plane == 0 else ch, -1).astype(int)
    if plane:
        mine = mine[:, ::stepy, ::stepx]
    wide = size == 2 and theirs.max() > 1023
    if wide:
        mine = mine << 6
    gap = int(numpy.abs(mine - theirs).max())
    notes.append(f"{name} largest difference {gap}")
    good = good and gap <= (63 if wide else 0)
print(f"planes {os.path.basename(path)}: {len(ours)} frames, " + ", ".join(notes))
sys.exit(0 if good else 1)

echo "== MPEG program streams (.mpg, .vob) and MPEG-1/2, DTS, LPCM and TrueHD in transport streams, judged against ffmpeg"
have_ffmpeg || { skip "the MPEG program stream corpus (ffmpeg makes it)"; return 0; }
PS=$O/mpegps
python3 more_make.py $PS ps
PS_FUZZ=12
[ -n "${QUICK:-}" ] && PS_FUZZ=4
while read f picture sound; do
    [ -f $PS/$f ] || { skip "$f (this ffmpeg cannot write it)"; continue; }
    check "decode $f within $picture dB of ffmpeg (0 is bit-exact)" python3 comparex.py decode $PS/$f $picture --software
    check "random frames of $f equal the straight decode" python3 comparex.py selfseek $PS/$f 12 3 --software
    check "frame times of $f follow ffprobe's" python3 avi_check.py times $PS/$f
    check "picture and sound of $f start where ffprobe's packets start" python3 avi_check.py starts $PS/$f
    [ $sound = none ] && continue
    if [ $sound = exact ]; then check "sound of $f bit-exact against ffmpeg" python3 audio.py against $PS/$f 200 0 0 exact
    else check "sound of $f within $sound dB of ffmpeg, same length" python3 audio.py against $PS/$f $sound 0 0; fi
done <<TABLE
ps_mpeg1.mpg 58 55
ps_vcd.mpg 58 55
ps_mpeg2.mpg 58 55
ps_ac3.vob 58 50
ps_low.vob 58 50
ps_dts.vob 58 120
ps_lpcm.vob 58 exact
ps_lpcm24.vob 58 exact
ps_lpcm_mono24.vob 58 exact
ps_two_sounds.vob 58 50
ps_late.vob 58 50
ps_h264.mpg 0 55
ps_film.vob 58 none
ps_garbage.vob 58 50
ts_mpeg2.ts 58 55
ts_mpeg1.ts 58 55
ts_dts.ts 0 120
bd_lpcm.m2ts 0 exact
bd_lpcm24.m2ts 0 exact
bd_lpcm51.m2ts 0 exact
bd_lpcm_mono.m2ts 0 exact
bd_truehd.m2ts 0 exact
bd_truehd_core.m2ts 0 exact
TABLE
ps_tracks() { [ "$($A packets $PS/$1 | grep -c '^track')" = "$2" ]; }
check "both sound tracks of a VOB are listed" ps_tracks ps_two_sounds.vob 3
check "TrueHD and the AC-3 core interleaved in its PID are two tracks" ps_tracks bd_truehd_core.m2ts 3
check "the AC-3 core keeps every frame" [ "$($A packets $PS/bd_truehd_core.m2ts --track $((0x761100)) --raw | md5)" = "$(md5 < $PS/bd_core.ac3)" ]
check "the TrueHD next to it keeps every frame" [ "$($A packets $PS/bd_truehd_core.m2ts --track $((0x721100)) --raw | md5)" = "$($A packets $PS/bd_truehd.m2ts --track $((0x721100)) --raw | md5)" ]
check "two VOBs joined end to end play one after the other" [ "$($A decode $PS/ps_joined.vob --times | wc -l | tr -d ' ')" = 150 ]
check "times never fall back across the join" python3 -c "import subprocess,sys; t=[float(x) for x in subprocess.run(['$A','decode','$PS/ps_joined.vob','--times'],capture_output=True,text=True).stdout.split()]; sys.exit(t != sorted(set(t)))"
check "a cut-off VOB decodes up to the cut" python3 comparex.py selfseek $PS/ps_cut.vob 8 3 --software
check "damaged files never crash the reader" python3 fuzz.py $O/ps_fuzz.bin $PS_FUZZ $PS/ps_low.vob $PS/ps_lpcm24.vob $PS/ps_h264.mpg $PS/bd_lpcm51.m2ts $PS/bd_truehd.m2ts $PS/ts_mpeg1.ts
for f in ps_low.vob ps_vcd.mpg bd_truehd.m2ts; do check "damaged copies of $f decode or fail cleanly" python3 comparex.py fuzz $PS/$f $PS_FUZZ 7 --software; done
for f in $PS/ps_mpeg2.mpg $PS/ps_dts.vob $PS/ts_dts.ts $PS/ps_two_sounds.vob; do check "codec, pixel format and layout of $(basename $f)" python3 probe_check.py compare $f $LOOSE; done

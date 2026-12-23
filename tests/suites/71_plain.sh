echo "== streams without a container (.h264, .hevc, .m2v, .m1v, .dts, .thd), judged against ffmpeg"
have_ffmpeg || { skip "the plain stream corpus (ffmpeg makes it)"; return 0; }
PL=$O/plain
python3 more_make.py $PL plain
for f in ra_avc.h264 ra_avc_film.h264 ra_avc_tff.h264; do check "decode $f bit-exact" python3 comparex.py decode $PL/$f 0 --software; done
for f in ra_hevc.hevc ra_hevc10.hevc; do check "decode $f" python3 comparex.py decode $PL/$f 60 --software; done
for f in ra_two.m2v ra_one.m1v; do check "decode $f above 58 dB" python3 comparex.py decode $PL/$f 58 --software; done
for f in ra_avc.h264 ra_avc_film.h264 ra_hevc.hevc ra_two.m2v ra_one.m1v; do check "random frames of $f equal the straight decode" python3 comparex.py selfseek $PL/$f 12 3 --software; done
check "frame rate of ra_avc_film.h264" sh -c "$A probe $PL/ra_avc_film.h264 | grep -q 'frames 72 duration 3.003 fps 23.976'"
for f in ra_loud.thd ra_loud96.thd ra_loud.mlp; do check "sound of $f bit-exact" python3 audio.py against $PL/$f 200 0 0; done
check "ra_loud.thd names its six channels" sh -c "$A probe $PL/ra_loud.thd | grep -q '48000 Hz 6 ch'"
check "sound of ra_core.dts" python3 audio.py against $PL/ra_core.dts 120 0 0
for f in ra_avc.h264 ra_hevc.hevc ra_two.m2v ra_loud.thd; do check "damaged copies of $f decode or fail cleanly" python3 comparex.py fuzz $PL/$f 8 7; done
for f in $PL/ra_core.dts $PL/ra_loud.thd $PL/ra_avc.h264; do check "codec, pixel format and layout of $(basename $f)" python3 probe_check.py compare $f $LOOSE; done

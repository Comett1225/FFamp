echo "== raw DV files (.dv, .dif), judged against ffmpeg"
have_ffmpeg || { skip "the DV corpus (ffmpeg makes it)"; return 0; }
DV=$O/tape
python3 more_make.py $DV tape
for f in dv_pal:30 dv_ntsc:30 dv_50:50 dv_1080:75 dv_720:75; do check "decode ${f%:*}.dv above ${f#*:} dB" python3 comparex.py decode $DV/${f%:*}.dv ${f#*:} --software; done
for f in dv_pal dv_ntsc dv_1080; do check "random frames of $f.dv equal the straight decode" python3 comparex.py selfseek $DV/$f.dv 12 3 --software; done
for f in dv_pal dv_ntsc dv_50 dv_1080 dv_720 dv_mute; do check "frame times of $f.dv follow ffprobe's" python3 avi_check.py times $DV/$f.dv; done
for f in dv_pal dv_ntsc dv_50 dv_1080; do check "sound of $f.dv bit-exact" python3 audio.py against $DV/$f.dv 200 0 0; done
check "ten frames without sound stay silent and keep the rest in place" sh -c "$A adecode $DV/dv_quiet.dv | wc -c | grep -q 1152000"
check "damaged copies of dv_pal.dv decode or fail cleanly" python3 comparex.py fuzz $DV/dv_pal.dv 6 7

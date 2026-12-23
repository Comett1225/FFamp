echo "== animated PNG, judged against ffmpeg"
have_ffmpeg || { skip "the animated PNG corpus (ffmpeg makes it)"; return 0; }
AP=$O/apng
python3 more_make.py $AP apng
for f in rgba rgb pal gray mix hidden; do check "decode ap_$f.apng bit-exact" python3 comparex.py decode $AP/ap_$f.apng; done
check "decode ap_deep.apng, 16 bits cut to 8" python3 comparex.py decode $AP/ap_deep.apng 50
for f in rgba mix hidden; do check "alpha of ap_$f.apng" python3 planes_check.py $AP/ap_$f.apng 0 0 alpha 255; done
for f in rgba mix; do check "random frames of ap_$f.apng equal the straight decode" python3 comparex.py selfseek $AP/ap_$f.apng 12 3; done
for f in rgba rgb mix; do check "frame times of ap_$f.apng follow ffprobe's" python3 avi_check.py times $AP/ap_$f.apng; done
check "a still PNG is not a video" sh -c "! $A probe $AP/ap_still.png 2>/dev/null"
for f in rgba pal mix; do check "damaged copies of ap_$f.apng decode or fail cleanly" python3 comparex.py fuzz $AP/ap_$f.apng 12 7; done
for f in $AP/ap_rgba.apng $AP/ap_rgb.apng $AP/ap_deep.apng; do check "codec, pixel format and layout of $(basename $f)" python3 probe_check.py compare $f $LOOSE; done

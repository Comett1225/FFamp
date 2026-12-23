echo "== CineForm in MOV, AVI and Matroska, judged against ffmpeg"
have_ffmpeg || { skip "the CineForm corpus (ffmpeg makes it)"; return 0; }
CF=$O/cfhd
python3 more_make.py $CF cfhd
CF_FUZZ=12
[ -n "${QUICK:-}" ] && CF_FUZZ=4
[ -f $CF/cf_422.mov ] || { skip "CineForm (this ffmpeg cannot write it)"; return 0; }
for f in cf_422.mov cf_422.avi cf_422.mkv cf_hd.mov cf_small.mov; do check "decode $f bit-exact" python3 comparex.py decode $CF/$f; done
check "interlaced pictures bit-exact" python3 comparex.py decode $CF/cf_fields.mov
check "straight coefficients and running differences bit-exact" python3 comparex.py decode $CF/cf_steps.mov
check "coefficients without quantiser bit-exact" python3 comparex.py decode $CF/cf_plain.mov
for f in cf_444.mov cf_4444.mov; do check "decode $f, 12 bits rounded to 10" python3 comparex.py decode $CF/$f 64; done
check "alpha of cf_4444.mov" python3 planes_check.py $CF/cf_4444.mov 0 0 alpha 4095
for f in cf_422.mov cf_4444.mov; do check "random frames of $f equal the straight decode" python3 comparex.py selfseek $CF/$f 12 3; done
check "frame times of CineForm in AVI follow ffprobe's" python3 avi_check.py times $CF/cf_422.avi
for f in cf_small.mov cf_4444.mov cf_fields.mov; do check "damaged copies of $f decode or fail cleanly" python3 comparex.py fuzz $CF/$f $CF_FUZZ 7; done
for f in $CF/cf_422.mov $CF/cf_444.mov $CF/cf_4444.mov $CF/cf_422.avi; do check "codec, pixel format and layout of $(basename $f)" python3 probe_check.py compare $f $LOOSE; done

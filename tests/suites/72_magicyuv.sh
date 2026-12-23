echo "== MagicYUV, judged against ffmpeg"
have_ffmpeg || { skip "the MagicYUV corpus (ffmpeg makes it)"; return 0; }
MG=$O/magic
python3 more_make.py $MG magic
for f in mg_420.avi mg_422.avi mg_444.avi mg_rgb.avi mg_rgb_left.avi mg_rgba.avi mg_yuva.avi mg_420.mkv mg_hd.avi; do check "decode $f bit-exact" python3 comparex.py decode $MG/$f; done
for f in 65 69 6a 6c 6d 76 7b; do check "random bits, picture format $f, bit-exact" python3 comparex.py decode $MG/mg_x$f.avi; done
for f in 6f 71; do check "random bits, picture format $f, rounded to 10 bits" python3 comparex.py decode $MG/mg_x$f.avi 62; done
for f in gray x6b x73; do check "brightness of mg_$f.avi" python3 planes_check.py $MG/mg_$f.avi 0 0; done
for f in x6e rgba; do check "colours of mg_$f.avi" python3 planes_check.py $MG/mg_$f.avi 1 1 rgb; done
check "alpha of mg_x6e.avi" python3 planes_check.py $MG/mg_x6e.avi 0 0 alpha 1023
for f in rgba yuva; do check "alpha of mg_$f.avi" python3 planes_check.py $MG/mg_$f.avi 0 0 alpha 255; done
check "random frames of mg_420.avi equal the straight decode" python3 comparex.py selfseek $MG/mg_420.avi 12 3
for f in mg_420.avi mg_rgba.avi mg_x6c.avi; do check "damaged copies of $f decode or fail cleanly" python3 comparex.py fuzz $MG/$f 12 7; done
for f in $MG/mg_420.avi $MG/mg_rgba.avi $MG/mg_x6c.avi $MG/mg_x73.avi; do check "codec, pixel format and layout of $(basename $f)" python3 probe_check.py compare $f $LOOSE; done

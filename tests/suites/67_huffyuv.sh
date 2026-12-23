echo "== HuffYUV, FFVHUFF and HuffYUV MT, judged against ffmpeg"
have_ffmpeg || { skip "the HuffYUV corpus (ffmpeg makes it)"; return 0; }
HF=$O/huff
python3 more_make.py $HF huff
HF_FUZZ=12
[ -n "${QUICK:-}" ] && HF_FUZZ=4
for f in $HF/hf_4*.avi $HF/hf_4*.mkv $HF/hf_rgb*.avi $HF/hf_old_*.avi $HF/hf_mt_*.avi $HF/hf_context.avi $HF/hf_yuv444p.mkv $HF/hf_yuva*.mkv $HF/hf_gbrp.mkv $HF/hf_gbrap.mkv $HF/hf_gbrp10le.mkv $HF/hf_yuv420p9le.mkv $HF/hf_yuv420p10le.mkv; do
    [ -f $f ] || { skip "$(basename $f) (this ffmpeg cannot write it)"; continue; }
    if [ $(basename $f) = hf_yuv420p9le.mkv ]; then check "decode $(basename $f): 9 bits, all of them kept" python3 comparex.py decode $f 60
    else check "decode $(basename $f) bit-exact" python3 comparex.py decode $f; fi
done
for f in gbrp12le gbrp16le yuv422p12le yuv444p14le yuv444p16le; do check "$f comes out rounded to 10 bits" python3 comparex.py decode $HF/hf_$f.mkv 64; done
while read f x y; do check "planes of $f as stored" python3 planes_check.py $HF/hf_$f.mkv $x $y; done <<TABLE
gray 0 0
gray16le 0 0
yuv411p 2 1
yuv410p 2 2
yuv440p 1 2
TABLE
for f in hf_rgba_left.avi hf_rgba_plane.avi hf_yuva420p.mkv hf_yuva444p.mkv hf_yuva422p10le.mkv; do check "alpha of $f" python3 planes_check.py $HF/$f 0 0 alpha 1023; done
for f in hf_422_median.avi hf_420_tall_median.mkv hf_rgba_plane.avi hf_mt_yuv.avi; do check "random frames of $f equal the straight decode" python3 comparex.py selfseek $HF/$f 12 3; done
check "frame times of HuffYUV in AVI follow ffprobe's" python3 avi_check.py times $HF/hf_422_median.avi
for f in hf_422_median.avi hf_420_tall_median.mkv hf_rgba_plane.avi hf_context.avi hf_mt_yuv.avi hf_old_19.avi hf_gbrp16le.mkv; do check "damaged copies of $f decode or fail cleanly" python3 comparex.py fuzz $HF/$f $HF_FUZZ 7; done
for f in $HF/hf_422_left.avi $HF/hf_gbrap.mkv $HF/hf_yuva422p10le.mkv $HF/hf_yuv411p.mkv $HF/hf_rgba_left.avi $HF/hf_old_24.avi; do check "codec, pixel format and layout of $(basename $f)" python3 probe_check.py compare $f $LOOSE; done

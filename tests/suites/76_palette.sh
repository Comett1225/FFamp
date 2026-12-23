echo "== QuickTime Animation with a palette, judged against ffmpeg"
have_ffmpeg || { skip "QuickTime Animation with a palette (ffmpeg is the judge)"; return 0; }
PA=$O/palette
python3 more_make.py $PA palette
for f in $PA/pl_*.mov; do check "decode $(basename $f) bit-exact" python3 comparex.py decode $f; done
for f in 1_own 4_mac 8_own; do check "random frames of pl_${f}_158.mov equal the straight decode" python3 comparex.py selfseek $PA/pl_${f}_158.mov 12 3; done
for f in 1_own 2_own 8_mac 40_mac; do
    $A remux $PA/pl_${f}_160.mov $PA/copy_$f.mov > /dev/null
    check "a copy of pl_${f}_160.mov keeps its colours" python3 comparex.py decode $PA/copy_$f.mov
    check "the same pictures from the copy of pl_${f}_160.mov" bash -c "cmp <($A decode $PA/pl_${f}_160.mov) <($A decode $PA/copy_$f.mov)"
    check "codec and pixel format of pl_${f}_160.mov" python3 probe_check.py compare $PA/pl_${f}_160.mov $LOOSE
done
for f in 1_own 8_own; do check "damaged copies of pl_${f}_160.mov decode or fail cleanly" python3 comparex.py fuzz $PA/pl_${f}_160.mov 12 7; done
rm -f $PA/copy_*.mov

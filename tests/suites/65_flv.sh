echo "== FLV: H.264, HEVC, AV1, VP9 and Sorenson Spark with every sound ffmpeg writes, judged against ffmpeg"
have_ffmpeg || { skip "the FLV corpus (ffmpeg makes it)"; return 0; }
FL=$O/flv
python3 more_make.py $FL flv
FL_FUZZ=12
[ -n "${QUICK:-}" ] && FL_FUZZ=4
on_mac && FL_DB=45 || FL_DB=100
while read f picture sound; do
    [ -f $FL/$f.flv ] || { skip "$f.flv (this ffmpeg cannot write it)"; continue; }
    check "decode $f.flv bit-exact" python3 comparex.py decode $FL/$f.flv
    check "random frames of $f.flv equal the straight decode" python3 comparex.py selfseek $FL/$f.flv 12 3
    check "frame times of $f.flv follow ffprobe's" python3 avi_check.py times $FL/$f.flv
    check "picture and sound of $f.flv start where ffprobe's packets start" python3 avi_check.py starts $FL/$f.flv
    if [ $sound = exact ]; then check "sound of $f.flv bit-exact against ffmpeg" python3 audio.py against $FL/$f.flv 200 0 0 exact
    else check "sound of $f.flv within $sound dB of ffmpeg, same length" python3 audio.py against $FL/$f.flv $sound 0 0; fi
done <<TABLE
flv_h264_aac 0 45
flv_h264_mp3 0 55
flv_hevc_aac 0 45
flv_av1_opus 0 80
flv_vp9_flac 0 exact
flv_spark_mp3 0 55
flv_spark_odd 0 exact
flv_spark_low 0 exact
flv_spark_high 0 exact
flv_spark_law 0 exact
flv_late_sound 0 45
flv_two_sounds 0 45
TABLE
flv_streams() { [ "$($A packets $FL/$1 | grep -c '^track')" = "$2" ]; }
check "both sound tracks of a multitrack FLV are listed" flv_streams flv_two_sounds.flv 3
check "garbage between tags costs nothing" [ "$($A packets $FL/flv_garbage.flv --track 1 --raw | md5)" = "$($A packets $FL/flv_spark_mp3.flv --track 1 --raw | md5)" ]
check "two FLV files joined end to end play one after the other" [ "$($A decode $FL/flv_joined.flv --times | wc -l | tr -d ' ')" = 150 ]
check "a cut-off FLV decodes up to the cut" python3 comparex.py selfseek $FL/flv_cut.flv 8 3
check "damaged FLV files never crash the reader" python3 fuzz.py $O/flv_fuzz.bin $FL_FUZZ $FL/flv_h264_aac.flv $FL/flv_av1_opus.flv $FL/flv_two_sounds.flv $FL/flv_spark_odd.flv
for f in flv_spark_mp3 flv_spark_high flv_h264_aac; do check "damaged copies of $f.flv decode or fail cleanly" python3 comparex.py fuzz $FL/$f.flv $FL_FUZZ 7; done

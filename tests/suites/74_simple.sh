echo "== Sun AU and Sony Wave64 sound, judged against ffmpeg"
have_ffmpeg || { skip "the AU and Wave64 corpus (ffmpeg makes it)"; return 0; }
SI=$O/simple
python3 more_make.py $SI simple
for f in si_s8.au si_s16be.au si_s24be.au si_s32be.au si_f32be.au si_mulaw.au si_alaw.au si_u8.w64 si_s16le.w64 si_s24le.w64 si_f32le.w64 si_mulaw.w64 si_six.w64; do check "sound of $f" python3 audio.py against $SI/$f 140 0 0; done
for f in si_f64be.au si_ms.w64; do check "sound of $f" python3 audio.py against $SI/$f 90 0 0; done
for f in si_s16be.au si_s16le.w64; do check "damaged copies of $f open or fail cleanly" python3 fuzz.py $O/simple.bin 24 $SI/$f; done

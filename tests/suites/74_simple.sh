echo "== Sun AU, Sony Wave64, WavPack and TTA files, Opus in transport streams, judged against ffmpeg"
have_ffmpeg || { skip "the corpus of small sound formats (ffmpeg makes it)"; return 0; }
SI=$O/simple
python3 more_make.py $SI simple
for f in si_s8.au si_s16be.au si_s24be.au si_s32be.au si_f32be.au si_mulaw.au si_alaw.au si_u8.w64 si_s16le.w64 si_s24le.w64 si_f32le.w64 si_mulaw.w64 si_six.w64; do check "sound of $f" python3 audio.py against $SI/$f 140 0 0; done
for f in si_u8p.wv si_s16p.wv si_s32p.wv si_fltp.wv si_24.wv si_six.wv si_mono.wv si_u8.tta si_s16.tta si_24.tta; do check "sound of $f" python3 audio.py against $SI/$f 140 0 0; done
for f in si_opus1.ts si_opus_short.ts; do check "sound of $f" python3 audio.py against $SI/$f 90 0 0; done
for f in si_opus2 si_opus6; do
    $F -i $SI/$f.ts -map 0:a -c copy $SI/$f.mka
    check "sound of $f.ts equals the same packets in Matroska" bash -c "cmp <($A adecode $SI/$f.ts) <($A adecode $SI/$f.mka) && [ \$($A adecode $SI/$f.ts | wc -c) -gt 1000000 ]"
done
for f in si_s16p.wv si_s16.tta; do check "fields of $f" python3 probe_check.py compare $SI/$f; done
for f in si_opus2.ts si_opus_short.ts; do check "starts of $f follow ffprobe's" python3 avi_check.py starts $SI/$f; done
for f in si_f64be.au si_ms.w64; do check "sound of $f" python3 audio.py against $SI/$f 90 0 0; done
for f in si_s16be.au si_s16le.w64 si_s16p.wv si_six.wv si_s16.tta si_opus2.ts; do check "damaged copies of $f open or fail cleanly" python3 fuzz.py $O/simple.bin 24 $SI/$f; done

echo "== MXF (XDCAM, D-10, DNxHD, AVC-Intra, ProRes, DV), judged against ffmpeg"
have_ffmpeg || { skip "the MXF corpus (ffmpeg makes it)"; return 0; }
MX=$O/mxf
python3 more_make.py $MX mxf
MX_FUZZ=12
[ -n "${QUICK:-}" ] && MX_FUZZ=4
same_frames() { cmp <($A decode "$1" --software) <($A decode "$2" --software); }
for f in mx_h264 mx_h264_open mx_avci_p mx_avci_i mx_avci_p_bare mx_avci_i_bare mx_dnx mx_dnx_i mx_dnxhr mx_atom; do check "decode $f.mxf bit-exact" python3 comparex.py decode $MX/$f.mxf 0 --software; done
for f in mx_long:60 mx_intra:60 mx_xdcam:60 mx_d10:60 mx_prores:65 mx_prores_i:65 mx_dv:30 mx_dv50:50 mx_dvhd:75; do check "decode ${f%:*}.mxf above ${f#*:} dB" python3 comparex.py decode $MX/${f%:*}.mxf ${f#*:} --software; done
for f in mx_long mx_h264; do check "one clip in one element shows the frames of $f.mxf" same_frames $MX/$f.mxf $MX/${f}_clip.mxf; done
for f in mx_long mx_xdcam mx_h264 mx_h264_open mx_dnx mx_avci_i_bare mx_atom mx_dvhd mx_long_clip mx_h264_clip; do check "random frames of $f.mxf equal the straight decode" python3 comparex.py selfseek $MX/$f.mxf 12 3 --software; done
for f in mx_long mx_intra mx_xdcam mx_d10 mx_dnx mx_atom mx_dv; do check "frame times of $f.mxf follow ffprobe's" python3 avi_check.py times $MX/$f.mxf; done
for f in mx_long mx_xdcam mx_d10 mx_dv; do check "track starts of $f.mxf follow ffprobe's" python3 avi_check.py starts $MX/$f.mxf; done
for f in mx_long mx_intra mx_xdcam mx_h264 mx_d10 mx_dnx mx_prores mx_dv mx_atom_sound; do check "sound of $f.mxf bit-exact" python3 audio.py against $MX/$f.mxf 200 0 0; done
check "JPEG 2000 in MXF is named, not decoded" sh -c "$A probe $MX/mx_jp2.mxf | grep -q 'video mjp2 320x240'"
for f in mx_long mx_h264 mx_dnx; do check "damaged copies of $f.mxf decode or fail cleanly" python3 comparex.py fuzz $MX/$f.mxf $MX_FUZZ 7; done
for f in $MX/mx_dnx.mxf $MX/mx_dnxhr.mxf $MX/mx_long.mxf $MX/mx_d10.mxf $MX/mx_avci_i.mxf $MX/mx_dvhd.mxf $MX/mx_atom_sound.mxf; do check "codec, pixel format and layout of $(basename $f)" python3 probe_check.py compare $f $LOOSE; done

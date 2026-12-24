echo "== HEVC on the graphics card through Direct3D 11 (Windows without the HEVC extension) and in software, every frame bit-exact against ffmpeg"
if [ "$SYSTEM" != Windows ]; then
    skip "Direct3D 11 decoding (Windows only)"
    return 0
fi
have_ffmpeg || { skip "HEVC clips encoded by ffmpeg at test time"; return 0; }
D3D_SET="
plain.mp4||bframes=4
ten.mp4|format=yuv420p10le|bframes=4
odd.mp4|crop=634:354|bframes=3
weight.mp4|fade=in:0:45|weightp=1:weightb=1:bframes=3
slices.mp4|scale=1280x720|slices=4:bframes=3
ctu32.mp4||ctu=32:max-tu-size=16
scaling.mp4||scaling-list=default:bframes=3
lossless.mp4||lossless=1
refs.mp4||ref=6:bframes=8:b-pyramid=1
open.mp4||open-gop=1:bframes=4
layers.mp4||temporal-layers=3:bframes=8
"
d3d_backend() { $A videoinfo "$1" | sed -n 's/.*backend \([^ ]*\).*/\1/p'; }
while IFS="|" read name filter options; do
    [ -n "$name" ] || continue
    out=$O/d3d_$name
    $F -f lavfi -i "testsrc2=size=640x360:rate=30,noise=alls=12:allf=t${filter:+,$filter}" -frames:v 60 -c:v libx265 -preset medium -x265-params log-level=error:keyint=30:$options -tag:v hvc1 $out
    check "$name in software: every frame bit-exact against ffmpeg" python3 comparex.py decode $out --software
    export FFAMP_D3D11VA=1
    if [ "$(d3d_backend $out)" = d3d11va ]; then
        check "$name on the graphics card: every frame bit-exact against ffmpeg" python3 comparex.py decode $out
        check "random frames of $name on the graphics card equal the straight decode" python3 comparex.py selfseek $out 12 5
    else
        skip "$name on the graphics card (no HEVC decoder in this machine's driver)"
    fi
    unset FFAMP_D3D11VA
done <<< "$D3D_SET"
d3d_part() { $F -f lavfi -i "testsrc2=size=$1:rate=30" -frames:v 20 -pix_fmt yuv420p -c:v libx265 -x265-params log-level=error:bframes=0:$2 -f hevc -; }
{ d3d_part 640x360 ref=3; d3d_part 640x360 ctu=32:ref=1; d3d_part 1280x720 ref=5:rect=1; d3d_part 320x240 ref=3; } > $O/d3d_joined.hevc
$F -r 30 -i $O/d3d_joined.hevc -c copy $O/d3d_joined.mkv
check "HEVC whose size and settings change midway equals the software decoder" [ "$(FFAMP_D3D11VA=1 $A decode $O/d3d_joined.mkv 2> /dev/null | md5)" = "$($A decode $O/d3d_joined.mkv --software 2> /dev/null | md5)" ]
rm -f $O/d3d_*

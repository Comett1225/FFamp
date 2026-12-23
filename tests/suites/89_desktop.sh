
echo "== desktop layer: the Windows and Linux decoder front, built on the Mac around a pretend GPU decoder (no FFmpeg)"
if on_mac; then
    mkdir -p $O/desktop
    ../build/desktop_check fixtures/video/h264_270p.mp4 $O/desktop || failed=1
else
    skip "desktop layer around a pretend GPU decoder (built on the Mac only)"
fi

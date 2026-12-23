# File formats: what opens, what does not

Checked on a Mac with files made by FFmpeg 9.0.2, `ffamp probe`, `ffamp decode` and `ffamp adecode` against ffmpeg's own decode.
"before" is AbsentMotion 5.6's FFamp; "now" is this version. Formats that already worked and still do are listed at the end.

GAP_TABLE

## FLV (`src/flv_read.cpp`, format name `flv`)

- Written from Adobe's FLV specification 10.1 and the Enhanced RTMP document (FourCC tags, multitrack sound, ModEx prefixes).
- Video: H.264, HEVC (FourCC and the older codec id 12), AV1, VP9, VP8, Sorenson Spark (codec `FLV1`, configType 0, backend
  `flv1`: the H.263 decoder with Spark's picture header and escape codes, `src/h263_decode.cpp`). Tracks of the codecs that are not
  decoded keep a name so that probe can report them: `VP6F`, `VP6A`, `FSV1`, `FSV2` (On2 VP6, Screen Video 1 and 2).
- Sound: AAC, MP3, PCM, A-law, mu-law, Shockwave Flash ADPCM (codec `swfa`, configType 0, `src/flash_audio.cpp`), Opus, FLAC, AC-3,
  E-AC-3. Nellymoser (`NELL`) and Speex (`spex`) are named but not decoded.
- Video keeps the tags' milliseconds (time scale 1000, `dts` never goes back, `pts` never below `dts`). Sound runs on its own sample
  count and follows the tags' times again only after a hole of more than 0.1 s, so rounded milliseconds never tear it.
- Times that fall back by more than a second (joined files) go on from the latest time before. Bytes that are no tag are skipped up to
  the next tag whose size matches the size field behind it.
- Several sequence headers: the samples of the one most pictures use are kept, the others are left out.
- Opening reads each tag's first bytes, not the file.

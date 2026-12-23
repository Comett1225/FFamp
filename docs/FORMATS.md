# File formats: what opens, what does not

Checked on a Mac with files made by FFmpeg 9.0.2, `ffamp probe`, `ffamp decode` and `ffamp adecode` against ffmpeg's own decode.
"before" is AbsentMotion 5.6's FFamp; "now" is this version. The rows come from about 170 samples, one line per sort of file.

| What | before | now |
|---|---|---|
| FLV and F4V-style FLV: H.264, HEVC, AV1, VP9, VP8, Sorenson Spark; AAC, MP3, ADPCM, PCM, G.711, Opus, FLAC, AC-3 | refused, or noise | works |
| FLV with VP6, Screen Video, Nellymoser or Speex | refused | opens and names the codec, no picture or no sound |
| MPEG program streams: `.mpg`, `.vob`, MPEG-1/2 or H.264 with MP2, AC-3, DTS, LPCM, TrueHD | refused (with DTS: noise) | works |
| MPEG-1/2 video in transport streams | no picture | works |
| DTS, TrueHD and Blu-ray LPCM in `.ts` and `.m2ts` | no sound | works |
| Opus in `.ts` | no sound | works |
| MXF: XDCAM, D-10, DNxHD/HR, AVC-Intra, XAVC, ProRes, DV, DVCPRO HD, OP1a and OPAtom, PCM | refused (with DV: noise) | works |
| MXF with JPEG 2000 | refused | opens and names the codec, no picture |
| HuffYUV, FFVHUFF, HuffYUV MT | no picture | works |
| CineForm (YUV, RGB, RGBA) | no picture | works |
| CineForm RAW and 3D | no picture | no picture |
| MagicYUV | no picture | works |
| Raw DV: `.dv`, `.dif` | noise | works |
| Bare `.h264`, `.hevc`, `.m1v`, `.m2v` | refused | works |
| Bare `.dts` | noise | works |
| Bare `.thd`, `.mlp` | refused | works |
| Animated PNG | refused | works, with alpha |
| `.au`, `.w64`, `.wv` (WavPack), `.tta` | refused | works |
| JPEG 2000, JPEG-LS, Dirac/VC-2, SpeedHQ, DXV, R210, DPX, EXR, TIFF or Targa in MOV | no picture | no picture |
| QuickTime Animation with a palette or grey, 1 to 8 bits | no picture | works |
| QuickTime Graphics (smc), Apple Video (rpza), Sorenson Video 1 | no picture | no picture |
| Microsoft RLE, Microsoft Video 1, ZMBV, LCL zlib, Snow, H.261, ASUS V1 in AVI | no picture | no picture |
| AVIF, still or animated | no picture | no picture |
| MP4 or MOV whose `moov` was never written | refused | refused |
| Bare `.m4v` (MPEG-4), `.mjpeg`, `.obu`, `.latm`, `.sbc` | refused | refused |
| GIF as video, `.y4m`, `.voc`, `.gxf`, `.nut`, `.rm`, `.wtv` | refused | refused |
| `.swf` | noise | noise |

Could not be tried, because the installed ffmpeg cannot make such files: VP6, Theora, Lagarith, Monkey's Audio (`.ape`), Musepack, Speex,
animated WebP, v308, v408 and v410, bare VC-1. Hap and Hap Q Alpha have a decoder but no sample here either.

Works, but not the same values as ffmpeg, before and now:

- 12-bit HEVC and VP9 come out with 10 bits. HEVC stored as RGB is shown as if it were YCbCr. Lossless JPEG in AVI is wrong.
- Motion JPEG 4:2:2 and 4:4:4 differ because of the range conversion (docs/CONVENTIONS.md).
- DV and MPEG-1/2 decoded by VideoToolbox round differently (about 35 dB for DV, 45 to 68 dB for MPEG); FFamp's own decoders give 61 dB and more.

Worked before and still works: MP4/MOV/3GP/M4A/M4B with H.264 (4:2:0, 4:2:2, 4:4:4, RGB, 10 bits), HEVC (4:2:0 to 4:4:4, 10 bits), AV1, VP9,
ProRes, DNxHD/HR, QuickTime Animation 16, 24 and 32 bits, PNG, Motion JPEG, MPEG-4, H.263, ALAC, AMR, AAC, AC-3, E-AC-3; Matroska, WebM and
`.mka`; AVI; WMV/ASF; H.264 and HEVC in `.ts`, `.mts` and `.m2ts`; bare AAC, AC-3, E-AC-3, MP2, MP3, FLAC; Ogg (Opus, Vorbis, FLAC); WAV, RF64,
AIFF, AIFC and CAF.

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

## MPEG program streams, and what transport streams learned (`src/ts_read.cpp`, format names `mpeg` and `mpegts`)

- Program streams (`.mpg`, `.mpeg`, `.vob`, `.m2p`): MPEG-1 and MPEG-2 packets, program stream map, private stream 1. Video: MPEG-1,
  MPEG-2, H.264, HEVC. Sound: MPEG audio, AC-3, E-AC-3, DTS, DVD LPCM (16, 20 and 24 bits, 1 to 8 channels), TrueHD, AAC when the
  map names it. DVD subtitles, navigation packets and DVD-Audio LPCM and MLP are left out. Encrypted DVD files are not opened up:
  the scrambled packets are skipped.
- The track id is the stream id (`0xE0`, `0xC0`), or `0xBD00` plus the substream number for private stream 1.
- `Sample::offset` is the position in the stream's own bytes, not in the file: a packet is spread over many 2 KB packs. The reader
  keeps the list of packs and searches it for each read.
- Transport streams now also give MPEG-1/2 video, DTS (the core of DTS-HD), Blu-ray LPCM (16 and 24 bits, 1 to 8 channels, put into
  the usual channel order) and TrueHD. TrueHD and the AC-3 core that shares its PID are two tracks: `0x720000` and `0x760000` plus the PID.
- MPEG-1/2 samples hold the bytes as they are, with sequence and group headers in front of the picture they precede; a pair of
  field pictures is one sample. configType 0, codec `mp2v` when there is a sequence extension, else `mp1v`.
- DVDs stamp few pictures. The others get their time from the picture order, the frame rate and `repeat_first_field`, so film with
  3:2 pulldown keeps its uneven steps. H.264 without stamps is ordered by its picture order count (type 0).
- DVD LPCM: a time stamp belongs to an audio frame somewhere in its packet, so a stamp is followed only when it is more than 50 ms
  away from the running sample count.
- A program clock that jumps (title changes, joined files) goes on from the latest time before.
- Opening walks through the whole file, because these files carry no index: pictures can only be found by looking for them. The file
  is read once, in order, and nothing of it is kept. 1 GB took 0.7 s with the file already in memory; from a disk it takes the time
  to read the file.
- FFamp has no pixel aspect ratio, so a 720x576 DVD shows with square pixels.
- Not read: Opus in transport streams.

## HuffYUV, FFVHUFF and HuffYUV MT (`src/huffyuv_decode.cpp`, codecs `HFYU`, `FFVH`, `HYMT`, backend `huffyuv`)

- In AVI and Matroska (as a VFW track). The configuration is the `bmih` block: its bit count tells old files (version 0 and 1, with
  the built-in code tables) apart, the bytes behind it hold the code lengths of the newer ones.
- Every layout FFmpeg reads: 4:2:0 and 4:2:2 packed streams, RGB and RGBA, and FFVHUFF's planar streams at 8 to 16 bits, 4:4:4 to
  4:1:0, gray, with or without alpha; left, plane and median prediction, interlaced, tables per frame, slices of HuffYUV MT.
- Up to 10 bits come out bit for bit; 12, 14 and 16 bits are rounded to 10 like everything deeper than 10 bits in FFamp.
- Every picture is a key frame. Odd picture sizes with subsampled colour are refused.
- One thread per picture except HuffYUV MT, because a picture is one long bit string: about 30 ms for a noisy 1920x1080 picture on
  an M-series Mac, the same as FFmpeg with one thread.

## CineForm (`src/cineform_decode.cpp`, codec `CFHD`, backend `cineform`)

- In MOV, AVI and Matroska. 4:2:2 at 10 bits, RGB and RGBA at 12 bits (rounded to 10 like everything deeper in FFamp), progressive
  and interlaced. Every picture is a key frame.
- Refused: CineForm RAW (Bayer pictures) and the two-picture "3D" transform of old CineForm AVI files. FFmpeg's encoder writes
  neither, so there was nothing to check a decoder against.
- Every band's coefficients are decoded side by side: the parser looks ahead for the band's trailer tag and every band must end
  exactly there, else the picture is read again band after band. A noisy 1920x1080 picture takes about 10 ms on an M-series Mac.
- Not checked against real camera files: peak tables and the second coefficient pass, which GoPro's encoder can write and FFmpeg's
  never does.

## MXF (`src/mxf_read.cpp`, format name `mxf`)

- Video: MPEG-2 (XDCAM, D-10/IMX), H.264 (XAVC, AVC-Intra), HEVC, DNxHD and DNxHR, ProRes, DV, DVCPRO 50 and DVCPRO HD. JPEG 2000 is
  named (`mjp2`) but not decoded. The codec is recognised by the first bytes of the picture, not by the label in the header.
- Sound: PCM of 16, 24 and 32 bits, BWF and AES3, and the AES3 blocks of D-10 with up to 8 channels. Every sound element is a track of
  its own, as in FFmpeg; cameras often store one channel per track. Compressed sound (MPEG audio, Dolby E) is left out.
- One element per picture (OP1a) and one element for the whole clip (OPAtom, P2 cards), cut up by the edit unit size or the index.
- Opening jumps from key to key and reads the first bytes of long-GOP pictures: 1.7 GB of XDCAM opened in 0.04 s. A file that was cut
  off or never finished works up to its last whole picture, because the pictures are found without the index at the end.
- Picture order: MPEG-2 from the picture types, H.264 from its own picture order count, HEVC from the index. Many programs write
  zeros for H.264 into the index, so it is not trusted there.
- AVC-Intra files without parameter sets get the standard ones for their size, as in FFmpeg.
- Not used: material package edits, offsets and origins (every element plays from its first picture), timecode, encrypted essence, the
  bytes that may stand in front of the header (run-in), and pictures spread over several files (OPAtom keeps sound in separate files).
- DVCPRO HD, which macOS refuses, now uses FFamp's own DV decoder on Apple devices too, also in MOV and AVI.

## Raw DV (`src/avi_read.cpp`, format name `dv`)

- `.dv` and `.dif`: DV, DVCPRO, DVCPRO 50 and DVCPRO HD pictures one after the other, as tape capture programs write them. The reader
  is the one for type 1 AVI files, whose picture and sound are packed the same way.
- The first stereo pair is the sound track (16 bits, or 12 bits widened to 16). The second pair of 4-channel tapes is left out.
  Pictures without sound leave a silent gap, so the rest stays in place; FFmpeg's plain decode closes such gaps.
- Opening looks at the first 17 KB of each picture, for its sound packs, no longer at the whole picture; type 1 AVI files gain the same.
  2.1 GB opened in 0.06 s.

## Streams without a container (`src/ts_read.cpp`, format names `h264`, `hevc`, `mpegvideo`, `dts`, `truehd`)

- `.h264`, `.264`, `.hevc`, `.265`, `.m2v`, `.m1v`, `.dts`, `.thd`, `.mlp`: read as one stream of a program stream, so everything said
  there holds, also that opening reads the file once.
- H.264 and HEVC pictures are ordered by their picture order count (type 0). The frame rate comes from the stream's timing fields, or
  is 25 when it has none: such files hold no times.
- HEVC pictures without time stamps in transport and program streams are now ordered the same way.

## MagicYUV (`src/magicyuv_decode.cpp`, codecs `MAGY`, `M8..`, `M0..`, `M2..`, `M4..`, backend `magicyuv`)

- In AVI and Matroska. Every picture format FFmpeg reads: 4:2:0, 4:2:2, 4:4:4, gray, RGB, with and without alpha, 8 to 14 bits, all three
  predictors, interlaced, stored slices. Up to 10 bits bit for bit; 12 and 14 bits are rounded to 10. Every picture is a key frame.
- Slices are decoded side by side, one job per slice.
- FFmpeg only writes the 8-bit formats. The others were checked with crafted files of random bits, not with files of the real encoder.

## Animated PNG (`src/apng.cpp`, format name `apng`, codec `apng`)

- A `.png` or `.apng` file with an animation in it opens as a video track, with alpha when the pictures have it. A PNG without one is
  not opened, as before.
- Each sample is a whole PNG file of the changed rectangle behind the 26 bytes of its frame control; the decoder lays it over the
  picture before. Places, blending and all three ways of disposal are followed.
- Only pictures that cover everything are key frames, often just the first, so a jump decodes from there.
- The still picture for old viewers is left out when it is not part of the animation. The loop count is ignored: the file plays once.
- 16 bits per colour are cut to 8.

## Sun AU and Sony Wave64 (`src/wav_read.cpp`, format names `au` and `w64`)

- `.au` and `.snd`: PCM of 8 to 32 bits, 32 and 64-bit float, mu-law and A-law. `.w64`: every kind of sound
  the WAV reader takes, longer than 4 GB too.

## WavPack, TTA and Opus in transport streams (`src/pack_read.cpp`, `src/ts_read.cpp`, format names `wv` and `tta`)

- `.wv`: every block that makes sound is joined into the frame layout Matroska uses, so the decoder that was there for Matroska reads it.
  Opening reads the 32 bytes in front of each block. Damaged stretches are skipped. DSD is refused.
- `.tta`: opened from its frame table, also behind an ID3v2 tag. Encrypted files are refused by the decoder.
- APEv2 and ID3v1 tags and the cover picture of both are read.
- Opus in `.ts`: the control header in front of each packet is taken off and the channel layout comes from the descriptor. The trims in that
  header are ignored, as ffmpeg does. More than 8 channels are left out.

## QuickTime Animation with a palette (`src/qtrle_decode.cpp`, `src/mp4_read.cpp`)

- 1, 2, 4 and 8 bits, in colour or grey. The palette comes from the sample description, or is the Macintosh one when the file names none.
- The track carries the palette (`configType` `ctab`), so a copied file keeps its colours.
- Palettes of other QuickTime codecs are not read.

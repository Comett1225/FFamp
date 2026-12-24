#include "aac_config.h"
#include "nal.h"
#include "read_common.h"
#include "readers.h"
#include "soft_video.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace absent {

namespace {

const uint32_t kLargestTag = 0xFFFFFF;
const size_t kMostLanes = 32;
const size_t kPeek = 96;

struct Piece {
    const uint8_t* p = nullptr;
    size_t n = 0;
    uint64_t at = 0;
    uint64_t size = 0;

    bool skip(size_t count) {
        if (count > n || count > size) return false;
        p += count;
        n -= count;
        at += count;
        size -= count;
        return true;
    }
};

struct Lane {
    int number = 0;
    Track track;
    std::vector<std::vector<uint8_t>> configs;
    std::vector<uint32_t> chosen;
    int64_t running = 0;
    bool begun = false;
    int packetFrames = 0;
};

double amfNumber(const uint8_t* p) {
    const uint64_t bits = be64(p);
    double value;
    memcpy(&value, &bits, 8);
    return value;
}

class FlvReader : public FileReader {
public:
    bool scan() {
        name = "flv";
        uint8_t head[13];
        if (!source.read(0, head, sizeof head) || memcmp(head, "FLV", 3) != 0) return false;
        uint64_t at = be32(head + 5);
        if (at < 9 || at > source.size()) at = 9;
        at += 4;
        uint32_t near = 0;
        while (at + 11 <= source.size()) {
            uint8_t bytes[11 + kPeek];
            const size_t want = size_t(std::min<uint64_t>(source.size() - at, sizeof bytes));
            if (near < 4096) {
                const uint8_t* seen = source.view(at, want);
                if (!seen) break;
                memcpy(bytes, seen, want);
            } else if (!source.read(at, bytes, want)) {
                break;
            }
            const int type = bytes[0] & 0x1F;
            const uint32_t size = be24(bytes + 1);
            if ((bytes[0] & 0xC0) || (type != 8 && type != 9 && type != 18) || be24(bytes + 8) != 0) {
                const uint64_t next = resync(at + 1);
                if (!next) break;
                at = next;
                near = 0;
                continue;
            }
            if (size > source.size() - at - 11) break;
            if (!(bytes[0] & 0x20) && size) {
                Piece piece{bytes + 11, std::min<size_t>(want - 11, size), at + 11, size};
                const int64_t stamp = settled(int64_t(be24(bytes + 4) | (uint32_t(bytes[7]) << 24)));
                if (type == 18) script(piece);
                else if (type == 8) sound(piece, stamp);
                else picture(piece, stamp);
            }
            near = size;
            at += 11 + uint64_t(size) + 4;
        }
        for (Lane& lane : lanes) close(lane);
        return true;
    }

    double statedSeconds() const override { return stated; }

private:
    std::vector<Lane> lanes;
    int64_t latest = 0;
    int64_t shift = 0;
    bool stamped = false;
    double stated = -1;
    int statedWidth = 0;
    int statedHeight = 0;

    uint64_t resync(uint64_t from) {
        while (from + 15 <= source.size()) {
            const size_t count = size_t(std::min<uint64_t>(source.size() - from, 1 << 16));
            const uint8_t* p = source.view(from, count);
            if (!p) return 0;
            for (size_t i = 0; i + 15 <= count; ++i) {
                if ((p[i] != 8 && p[i] != 9 && p[i] != 18) || p[i + 8] || p[i + 9] || p[i + 10]) continue;
                const uint64_t end = from + i + 11 + be24(p + i + 1);
                uint8_t tail[4];
                if (!source.read(end, tail, 4) || be32(tail) != be24(p + i + 1) + 11) continue;
                return from + i;
            }
            from += count - 14;
        }
        return 0;
    }

    int64_t settled(int64_t stamp) {
        if (stamped && stamp + shift < latest - 1000) shift = latest - stamp;
        stamped = true;
        latest = std::max(latest, stamp + shift);
        return stamp + shift;
    }

    void script(Piece piece) {
        std::vector<uint8_t> whole;
        if (!source.load(piece.at, piece.size, whole, 4 << 20)) return;
        View v{whole.data(), whole.size()};
        if (v.u8() != 2) return;
        View title = v.sub(v.u16());
        if (std::string(reinterpret_cast<const char*>(title.p), title.n) != "onMetaData") return;
        const uint8_t kind = v.u8();
        if (kind == 8) v.skip(4);
        else if (kind != 3) return;
        while (v.left() >= 3) {
            View key = v.sub(v.u16());
            const std::string name(reinterpret_cast<const char*>(key.p), v.ok ? key.n : 0);
            const uint8_t what = v.u8();
            if (what == 0) {
                View number = v.sub(8);
                if (!v.ok) return;
                const double value = amfNumber(number.p);
                if (name == "duration" && value > 0 && value < 1e9) stated = value;
                if (name == "width" && value > 0 && value <= 32768) statedWidth = int(value);
                if (name == "height" && value > 0 && value <= 32768) statedHeight = int(value);
            } else if (what == 1) {
                v.skip(1);
            } else if (what == 2) {
                View text = v.sub(v.u16());
                if (v.ok && text.n && !name.empty() && found.size() < 64) found[name].assign(reinterpret_cast<const char*>(text.p), strnlen(reinterpret_cast<const char*>(text.p), text.n));
            } else if (what == 11) {
                v.skip(10);
            } else if (what != 5 && what != 6) {
                return;
            }
        }
    }

    Lane* lane(Kind kind, int number) {
        for (Lane& each : lanes) if (each.track.kind == kind && each.number == number) return &each;
        if (lanes.size() >= kMostLanes) return nullptr;
        Lane made;
        made.number = number;
        made.track.kind = kind;
        made.track.id = uint32_t(lanes.size() + 1);
        lanes.push_back(std::move(made));
        return &lanes.back();
    }

    static uint32_t codecOf(uint32_t code) {
        switch (code) {
            case fourcc("hvc1"):
            case fourcc("avc1"):
            case fourcc("av01"):
            case fourcc("vp09"):
            case fourcc("vp08"):
            case fourcc("Opus"):
            case fourcc("fLaC"):
            case fourcc("ac-3"):
            case fourcc("ec-3"):
            case fourcc(".mp3"):
            case fourcc("mp4a"): return code;
            default: return 0;
        }
    }

    template <class F>
    void extended(Piece piece, int packet, F use) {
        while (packet == 7) {
            if (piece.n < 2) return;
            size_t length = size_t(piece.p[0]) + 1, lead = 1;
            if (length == 256) {
                if (piece.n < 3) return;
                length = be16(piece.p + 1) + 1;
                lead = 3;
            }
            if (!piece.skip(lead + length) || piece.n < 1) return;
            packet = piece.p[0] & 15;
            piece.skip(1);
        }
        const int multitrack = packet == (kindIsVideo ? 6 : 5) ? 1 : 0;
        if (!multitrack) {
            if (piece.n < 4) return;
            const uint32_t codec = codecOf(be32(piece.p));
            piece.skip(4);
            if (codec) use(piece, packet, codec, 0);
            return;
        }
        if (piece.n < 6) return;
        const int layout = piece.p[0] >> 4;
        packet = piece.p[0] & 15;
        piece.skip(1);
        uint32_t codec = 0;
        if (layout != 2) {
            codec = codecOf(be32(piece.p));
            piece.skip(4);
        }
        while (piece.size) {
            uint8_t head[8];
            const size_t need = size_t(layout == 2 ? 4 : 0) + 1 + (layout ? 3 : 0);
            if (piece.size < need || !source.read(piece.at, head, need)) return;
            const uint8_t* h = head;
            if (layout == 2) {
                codec = codecOf(be32(h));
                h += 4;
            }
            const int number = *h++;
            const uint64_t size = layout ? be24(h) : piece.size - need;
            if (size > piece.size - need) return;
            uint8_t seen[kPeek];
            Piece part{seen, size_t(std::min<uint64_t>(size, kPeek)), piece.at + need, size};
            if (!source.read(part.at, seen, part.n)) return;
            if (codec) use(part, packet, codec, number);
            piece.at += need + size;
            piece.size -= need + size;
        }
    }

    bool kindIsVideo = false;

    void configure(Lane& lane, const Piece& piece, uint32_t type) {
        std::vector<uint8_t> config;
        if (!piece.size || !source.load(piece.at, piece.size, config, 1 << 20)) return;
        Track& t = lane.track;
        if (t.codec == fourcc("fLaC") && config.size() >= 42 && memcmp(config.data(), "fLaC", 4) == 0) config.erase(config.begin(), config.begin() + 8);
        if (t.codec == fourcc("fLaC") && config.size() > 34) config.resize(34);
        auto known = std::find(lane.configs.begin(), lane.configs.end(), config);
        const uint32_t place = uint32_t(known - lane.configs.begin());
        if (known == lane.configs.end()) {
            if (lane.configs.size() >= 4096) return;
            lane.configs.push_back(config);
        }
        current(lane) = place;
        t.configType = type;
    }

    std::map<uint32_t, uint32_t> active;
    uint32_t& current(const Lane& lane) { return active[lane.track.id]; }

    void picture(Piece piece, int64_t stamp) {
        if (piece.n < 1) return;
        const int first = piece.p[0];
        piece.skip(1);
        if (first & 0x80) {
            const int frame = (first >> 4) & 7;
            kindIsVideo = true;
            extended(piece, first & 15, [&](Piece part, int packet, uint32_t codec, int number) {
                Lane* l = lane(Kind::Video, number);
                if (!l || (l->track.codec && l->track.codec != codec)) return;
                l->track.codec = codec;
                const bool nals = codec == fourcc("avc1") || codec == fourcc("hvc1");
                if (packet == 0) {
                    configure(*l, part, codec == fourcc("avc1") ? fourcc("avcC") : codec == fourcc("hvc1") ? fourcc("hvcC") : codec == fourcc("av01") ? fourcc("av1C") : fourcc("vpcC"));
                } else if (packet == 1 || packet == 3) {
                    int64_t late = 0;
                    if (nals && packet == 1) {
                        if (part.n < 3) return;
                        late = int32_t(be24(part.p) << 8) >> 8;
                        part.skip(3);
                    }
                    if (frame != 5) add(*l, part, stamp, late, frame == 1 || frame == 4);
                }
            });
            return;
        }
        const int frame = first >> 4, kind = first & 15;
        if (frame == 5) return;
        Lane* l = lane(Kind::Video, 0);
        if (!l) return;
        const uint32_t codec = kind == 2 ? fourcc("FLV1") : kind == 3 ? fourcc("FSV1") : kind == 4 ? fourcc("VP6F") : kind == 5 ? fourcc("VP6A") : kind == 6 ? fourcc("FSV2") :
            kind == 7 ? fourcc("avc1") : kind == 8 ? fourcc("h263") : kind == 9 ? fourcc("mp4v") : kind == 12 ? fourcc("hvc1") : 0;
        if (!codec || (l->track.codec && l->track.codec != codec)) return;
        l->track.codec = codec;
        if (kind == 7 || kind == 12) {
            if (piece.n < 4) return;
            const int packet = piece.p[0];
            const int64_t late = int32_t(be24(piece.p + 1) << 8) >> 8;
            piece.skip(4);
            if (packet == 0) configure(*l, piece, kind == 7 ? fourcc("avcC") : fourcc("hvcC"));
            else if (packet == 1) add(*l, piece, stamp, late, frame == 1 || frame == 4);
            return;
        }
        if (codec == fourcc("FLV1")) {
            const int seen = flvPictureShape(piece.p, piece.n, l->track.width, l->track.height);
            if (seen < 0) return;
            add(*l, piece, stamp, 0, seen == 0);
            return;
        }
        add(*l, piece, stamp, 0, frame == 1 || frame == 4);
    }

    void add(Lane& lane, const Piece& piece, int64_t stamp, int64_t late, bool key) {
        if (!piece.size) return;
        Sample s;
        s.offset = piece.at;
        s.size = uint32_t(piece.size);
        s.dts = stamp;
        s.pts = stamp + late;
        s.sync = key;
        lane.track.samples.push_back(s);
        lane.chosen.push_back(lane.configs.empty() ? 0 : current(lane));
    }

    void sound(Piece piece, int64_t stamp) {
        if (piece.n < 2) return;
        const int first = piece.p[0];
        const int kind = first >> 4;
        piece.skip(1);
        if (kind == 9) {
            kindIsVideo = false;
            extended(piece, first & 15, [&](Piece part, int packet, uint32_t codec, int number) {
                Lane* l = lane(Kind::Audio, number);
                if (!l || (l->track.codec && l->track.codec != codec)) return;
                l->track.codec = codec;
                if (packet == 0) configure(*l, part, codec == fourcc("mp4a") ? fourcc("ASC ") : codec == fourcc("Opus") ? fourcc("OpHd") : codec == fourcc("fLaC") ? codec : 0);
                else if (packet == 1) hear(*l, part, stamp);
            });
            return;
        }
        static const int rates[4] = {5512, 11025, 22050, 44100};
        Lane* l = lane(Kind::Audio, 0);
        if (!l) return;
        Track& t = l->track;
        const uint32_t codec = kind == 0 || kind == 3 ? fourcc("lpcm") : kind == 1 ? fourcc("swfa") : kind == 2 || kind == 14 ? fourcc(".mp3") : kind >= 4 && kind <= 6 ? fourcc("NELL") :
            kind == 7 ? fourcc("alaw") : kind == 8 ? fourcc("ulaw") : kind == 10 ? fourcc("mp4a") : kind == 11 ? fourcc("spex") : 0;
        if (!codec || (t.codec && t.codec != codec)) return;
        if (!t.codec) {
            t.codec = codec;
            t.sampleRate = kind == 4 || kind == 11 ? 16000 : kind == 5 || kind == 7 || kind == 8 || kind == 14 ? 8000 : rates[(first >> 2) & 3];
            t.channels = kind == 4 || kind == 5 || kind == 11 ? 1 : 1 + (first & 1);
            if (codec == fourcc("lpcm")) t.bits = first & 2 ? 16 : 8;
        }
        if (codec == fourcc("mp4a")) {
            const int packet = piece.p[0];
            piece.skip(1);
            if (packet == 0) configure(*l, piece, fourcc("ASC "));
            else if (packet == 1) hear(*l, piece, stamp);
            return;
        }
        hear(*l, piece, stamp);
    }

    bool shape(Lane& lane, const Piece& piece) {
        Track& t = lane.track;
        const std::vector<uint8_t> none;
        const std::vector<uint8_t>& config = lane.configs.empty() ? none : lane.configs[0];
        if (t.codec == fourcc("mp4a")) {
            AacConfig aac;
            if (!parseAacConfig(View{config.data(), config.size()}, aac) || aac.rate < 1) return false;
            t.sampleRate = aac.rate;
            t.channels = aac.channels;
            lane.packetFrames = aac.frameLength;
        } else if (t.codec == fourcc("Opus")) {
            if (config.size() < 19 || memcmp(config.data(), "OpusHead", 8) != 0) return false;
            t.sampleRate = 48000;
            t.channels = config[9];
            t.mediaStart = le16(config.data() + 10);
        } else if (t.codec == fourcc("fLaC")) {
            FlacInfo info;
            if (!flacInfo(config.data(), config.size(), info)) return false;
            t.sampleRate = info.sampleRate;
            t.channels = info.channels;
            t.bits = info.bits;
        } else if (t.codec == fourcc(".mp3")) {
            MpegAudio m;
            if (piece.n < 4 || !mpegAudio(piece.p, m)) return false;
            t.sampleRate = m.sampleRate;
            t.channels = m.channels;
        } else if (t.codec == fourcc("ac-3") || t.codec == fourcc("ec-3")) {
            DolbyFrame d;
            if (piece.n < 8 || !dolbyFrame(piece.p, d)) return false;
            t.sampleRate = d.rate;
            t.channels = d.channels;
        }
        t.timescale = uint32_t(t.sampleRate);
        return t.sampleRate > 0 && t.channels > 0;
    }

    int64_t framesIn(const Lane& lane, const Piece& piece) {
        const Track& t = lane.track;
        if (lane.packetFrames) return lane.packetFrames;
        if (t.codec == fourcc("Opus")) return opusSamples(piece.p, piece.n);
        if (t.codec == fourcc("lpcm")) return int64_t(piece.size / uint64_t(t.channels * (t.bits / 8)));
        if (t.codec == fourcc("alaw") || t.codec == fourcc("ulaw")) return int64_t(piece.size / uint64_t(t.channels));
        if (t.codec == fourcc("NELL")) return int64_t(piece.size / 64) * 256;
        if (t.codec == fourcc("spex")) return 320;
        if (t.codec == fourcc("swfa")) return flashAdpcmFrames(t.channels, piece.p[0] >> 6, piece.size);
        if (t.codec == fourcc(".mp3")) {
            MpegAudio m;
            return piece.n >= 4 && mpegAudio(piece.p, m) ? m.samples : 0;
        }
        if (t.codec == fourcc("fLaC")) {
            FlacFrame f;
            return flacFrame(piece.p, piece.n, f) ? f.blockSize : 0;
        }
        DolbyFrame d;
        return piece.n >= 8 && dolbyFrame(piece.p, d) ? d.samples : 0;
    }

    void hear(Lane& lane, const Piece& piece, int64_t stamp) {
        if (!piece.size) return;
        Track& t = lane.track;
        if (!t.timescale && !shape(lane, piece)) {
            t.timescale = 0;
            return;
        }
        const int64_t frames = framesIn(lane, piece);
        if (frames <= 0 || frames > (1 << 24)) return;
        const int64_t rate = t.timescale;
        const int64_t wanted = (stamp * rate + 500) / 1000;
        if (!lane.begun || wanted - lane.running > rate / 10) lane.running = wanted;
        lane.begun = true;
        Sample s;
        s.offset = piece.at;
        s.size = uint32_t(piece.size);
        s.pts = s.dts = lane.running;
        s.duration = uint32_t(frames);
        s.sync = true;
        lane.running += frames;
        t.samples.push_back(s);
        lane.chosen.push_back(lane.configs.empty() ? 0 : current(lane));
    }

    void close(Lane& lane) {
        Track& t = lane.track;
        if (t.samples.empty()) return;
        if (!lane.configs.empty()) {
            std::vector<uint32_t> uses(lane.configs.size(), 0);
            for (uint32_t config : lane.chosen) ++uses[config];
            const uint32_t best = uint32_t(std::max_element(uses.begin(), uses.end()) - uses.begin());
            std::vector<Sample> kept;
            for (size_t i = 0; i < t.samples.size(); ++i) if (lane.chosen[i] == best) kept.push_back(t.samples[i]);
            t.samples.swap(kept);
            t.config = lane.configs[best];
        }
        if (t.kind == Kind::Audio) {
            if (!t.timescale) return;
            const int64_t base = t.samples[0].pts;
            for (Sample& s : t.samples) {
                s.pts -= base;
                s.dts -= base;
            }
            t.delay = base;
            indexTrack(t);
            list.push_back(std::move(t));
            return;
        }
        if (!seen(t)) return;
        t.timescale = 1000;
        for (size_t i = 1; i < t.samples.size(); ++i) t.samples[i].dts = std::max(t.samples[i].dts, t.samples[i - 1].dts);
        for (Sample& s : t.samples) s.pts = std::max(s.pts, s.dts);
        t.mediaStart = t.samples[0].pts;
        for (const Sample& s : t.samples) t.mediaStart = std::min(t.mediaStart, s.pts);
        t.delay = t.mediaStart;
        indexTrack(t);
        for (size_t i = 0; i < t.order.size(); ++i) {
            const int64_t gap = i + 1 < t.order.size() ? t.samples[t.order[i + 1]].pts - t.samples[t.order[i]].pts : i ? int64_t(t.samples[t.order[i - 1]].duration) : 40;
            t.samples[t.order[i]].duration = uint32_t(std::clamp<int64_t>(gap, 0, 0x7FFFFFFF));
        }
        list.push_back(std::move(t));
    }

    bool seen(Track& t) {
        StreamShape stream;
        if (t.codec == fourcc("avc1") || t.codec == fourcc("hvc1")) {
            const VideoInfo info = videoInfo(t.configType, t.config);
            if (t.config.empty() || !info.valid) return false;
            t.width = info.width;
            t.height = info.height;
            t.interlaced = info.interlaced;
            return true;
        }
        if (t.codec == fourcc("av01") || t.codec == fourcc("vp09")) {
            const Sample& first = t.samples[0];
            std::vector<uint8_t> bytes, config;
            if (!source.load(first.offset, first.size, bytes, kLargestTag)) return false;
            const bool good = t.codec == fourcc("vp09") ? vp9Shape(bytes.data(), bytes.size(), stream) : av1Config(bytes.data(), bytes.size(), config, stream);
            if (t.codec == fourcc("vp09")) t.config.clear();
            else if (t.config.size() < 4) t.config = config;
            t.width = good ? stream.width : statedWidth;
            t.height = good ? stream.height : statedHeight;
            return t.width > 0 && t.height > 0 && (good || !t.config.empty());
        }
        if (t.width <= 0 || t.height <= 0) {
            t.width = statedWidth;
            t.height = statedHeight;
        }
        return true;
    }
};

}

std::unique_ptr<Reader> openFlv(const std::string& path, std::string* error) {
    auto fail = [&](const char* text) {
        if (error) *error = text;
        return nullptr;
    };
    auto reader = std::make_unique<FlvReader>();
    if (!reader->source.open(path)) return fail("cannot open file");
    if (!reader->scan()) return fail("not an FLV file");
    if (reader->list.empty()) return fail("no supported picture or sound streams in this FLV file");
    return reader;
}

}

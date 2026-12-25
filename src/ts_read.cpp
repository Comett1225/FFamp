#include "bytes.h"
#include "nal.h"
#include "read_common.h"
#include "readers.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include "portable.h"

namespace absent {

namespace {

const int64_t kClockMask = (int64_t(1) << 33) - 1;
const uint64_t kLargestUnit = 64u << 20;
const uint64_t kNowhere = ~uint64_t(0);
const size_t kPacket = 188;

enum class Flavor { Avc, Hevc, Mpeg, Adts, MpegAudio, Dolby, Dts, TrueHd, BluPcm, DvdPcm, Opus, Guess };

struct Place {
    uint64_t file = kNowhere;
    uint8_t skip = 0;
};

struct Where {
    uint32_t raw = 0;
    uint8_t skip = 0;
};

struct Geometry {
    size_t size = kPacket;
    size_t lead = 0;
};

uint32_t sectionCrc(const uint8_t* p, size_t n) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; ++i) {
        crc ^= uint32_t(p[i]) << 24;
        for (int k = 0; k < 8; ++k) crc = (crc & 0x80000000u) ? (crc << 1) ^ 0x04C11DB7u : crc << 1;
    }
    return crc;
}

int64_t stampAt(const uint8_t* b) {
    return (int64_t((b[0] >> 1) & 7) << 30) | (int64_t(b[1]) << 22) | (int64_t(b[2] >> 1) << 15) | (int64_t(b[3]) << 7) | int64_t(b[4] >> 1);
}

int64_t unwrap(int64_t raw, int64_t near) {
    int64_t step = (raw - near) & kClockMask;
    if (step > kClockMask / 2) step -= kClockMask + 1;
    return near + step;
}

struct Pes {
    enum class State { Idle, Header, Payload };
    State state = State::Idle;
    uint8_t head[9 + 255];
    size_t have = 0;
    bool fresh = false;
    bool timed = false;
    int64_t pts = 0;
    int64_t dts = 0;
    int extension = -1;

    int extended() const {
        if (!(head[7] & 1)) return -1;
        size_t at = 9 + ((head[7] >> 6) & 2 ? (head[7] >> 6 & 1 ? 10 : 5) : 0) + (head[7] & 0x20 ? 6 : 0) + (head[7] & 0x10 ? 3 : 0) + (head[7] & 8 ? 1 : 0) + (head[7] & 4 ? 1 : 0) + (head[7] & 2 ? 2 : 0);
        const size_t end = 9 + size_t(head[8]);
        if (at >= end) return -1;
        const int flags = head[at++];
        if (flags & 0x80) at += 16;
        if (flags & 0x40) at += at < end ? 1 + size_t(head[at]) : 1;
        if (flags & 0x20) at += 2;
        if (flags & 0x10) at += 2;
        if (!(flags & 1) || at + 1 >= end || !(head[at] & 0x7F) || (head[at + 1] & 0x80)) return -1;
        return head[at + 1];
    }

    std::pair<const uint8_t*, size_t> feed(const uint8_t* p, size_t n, bool starts) {
        fresh = false;
        if (starts) {
            state = State::Header;
            have = 0;
        }
        if (state == State::Idle) return {p, 0};
        if (state == State::Payload) return {p, n};
        while (n) {
            size_t want = have < 9 ? 9 : 9 + size_t(head[8]);
            size_t take = std::min(n, want - have);
            memcpy(head + have, p, take);
            have += take;
            p += take;
            n -= take;
            if (have < 9) break;
            if (have == 9) {
                uint8_t id = head[3];
                bool plain = id == 0xBC || id == 0xBE || id == 0xBF || id == 0xF0 || id == 0xF1 || id == 0xF2 || id == 0xF8 || id == 0xFF;
                if (head[0] != 0 || head[1] != 0 || head[2] != 1 || plain || (head[6] & 0xC0) != 0x80) {
                    state = State::Idle;
                    return {p, 0};
                }
            }
            if (have == 9 + size_t(head[8])) {
                int flags = head[7] >> 6;
                timed = false;
                if ((flags & 2) && head[8] >= 5) {
                    pts = stampAt(head + 9);
                    dts = flags == 3 && head[8] >= 10 ? stampAt(head + 14) : pts;
                    timed = true;
                }
                extension = extended();
                state = State::Payload;
                fresh = true;
                return {p, n};
            }
        }
        return {p, 0};
    }
};

struct Payload {
    const uint8_t* p = nullptr;
    size_t n = 0;
    uint16_t pid = 0;
    int counter = 0;
    bool starts = false;
    bool scrambled = false;
    bool jump = false;
    bool hollow = false;
};

bool payloadOf(const uint8_t* packet, Payload& out) {
    if (packet[1] & 0x80) return false;
    out.pid = uint16_t(((packet[1] & 0x1F) << 8) | packet[2]);
    out.starts = packet[1] & 0x40;
    out.scrambled = packet[3] >> 6;
    out.counter = packet[3] & 15;
    out.jump = false;
    int control = (packet[3] >> 4) & 3;
    size_t start = 4;
    if (control & 2) {
        size_t length = packet[4];
        if (length > 183) return false;
        if (length > 0) out.jump = packet[5] & 0x80;
        start = 5 + length;
    }
    out.hollow = (control & 1) && start == kPacket;
    if (!(control & 1) || start >= kPacket) return false;
    out.p = packet + start;
    out.n = kPacket - start;
    return true;
}

struct Walker {
    FILE* file = nullptr;
    Geometry shape;
    std::vector<uint8_t> buffer;
    uint64_t base = 0;
    size_t fill = 0;
    size_t at = 0;
    bool synced = true;

    void start(uint64_t offset, size_t room) {
        buffer.resize(room);
        base = offset;
        fill = at = 0;
        synced = true;
        fseeko(file, int64_t(offset), SEEK_SET);
    }
    bool ensure(size_t count) {
        if (fill - at >= count) return true;
        memmove(buffer.data(), buffer.data() + at, fill - at);
        base += at;
        fill -= at;
        at = 0;
        fill += fread(buffer.data() + fill, 1, buffer.size() - fill, file);
        return fill - at >= count;
    }
    bool next(const uint8_t*& packet, uint64_t& offset) {
        for (;;) {
            if (!ensure(shape.size)) return false;
            bool good = buffer[at + shape.lead] == 0x47;
            if (good && !synced && ensure(2 * shape.size)) good = buffer[at + shape.size + shape.lead] == 0x47;
            if (!good) {
                synced = false;
                ++at;
                continue;
            }
            synced = true;
            packet = buffer.data() + at + shape.lead;
            offset = base + at;
            at += shape.size;
            return true;
        }
    }
};

struct AudioFrame {
    uint32_t bytes = 0;
    uint32_t strip = 0;
    uint32_t samples = 0;
    int rate = 0;
    int channels = 0;
    uint32_t codec = 0;
    bool joins = false;
    uint8_t config[2] = {0, 0};
};

bool adtsHeader(const uint8_t* h, AudioFrame& f) {
    static const int rates[13] = {96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350};
    if (h[0] != 0xFF || (h[1] & 0xF6) != 0xF0) return false;
    int object = (h[2] >> 6) + 1;
    int index = (h[2] >> 2) & 15;
    int layout = ((h[2] & 1) << 2) | (h[3] >> 6);
    if (index > 12) return false;
    f.bytes = (uint32_t(h[3] & 3) << 11) | (uint32_t(h[4]) << 3) | (h[5] >> 5);
    f.strip = (h[1] & 1) ? 7 : 9;
    if (f.bytes <= f.strip) return false;
    f.samples = 1024 * ((h[6] & 3) + 1);
    f.rate = rates[index];
    f.channels = layout == 7 ? 8 : layout;
    f.codec = fourcc("mp4a");
    f.config[0] = uint8_t((object << 3) | (index >> 1));
    f.config[1] = uint8_t((index << 7) | (layout << 3));
    return true;
}

bool mpegAudioHeader(const uint8_t* h, AudioFrame& f) {
    static const int rates[3] = {44100, 48000, 32000};
    static const int kilobits[5][15] = {
        {0, 32, 64, 96, 128, 160, 192, 224, 256, 288, 320, 352, 384, 416, 448},
        {0, 32, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384},
        {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320},
        {0, 32, 48, 56, 64, 80, 96, 112, 128, 144, 160, 176, 192, 224, 256},
        {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160},
    };
    if (h[0] != 0xFF || (h[1] & 0xE0) != 0xE0) return false;
    int version = (h[1] >> 3) & 3;
    int layer = 4 - ((h[1] >> 1) & 3);
    int rateIndex = (h[2] >> 2) & 3;
    int bitIndex = h[2] >> 4;
    int padding = (h[2] >> 1) & 1;
    if (version == 1 || layer == 4 || rateIndex == 3 || bitIndex == 0 || bitIndex == 15) return false;
    bool first = version == 3;
    int row = first ? layer - 1 : layer == 1 ? 3 : 4;
    int bits = kilobits[row][bitIndex] * 1000;
    f.rate = rates[rateIndex] >> (first ? 0 : version == 2 ? 1 : 2);
    if (layer == 1) {
        f.bytes = uint32_t((12 * bits / f.rate + padding) * 4);
        f.samples = 384;
    } else if (layer == 2 || first) {
        f.bytes = uint32_t(144 * bits / f.rate + padding);
        f.samples = 1152;
    } else {
        f.bytes = uint32_t(72 * bits / f.rate + padding);
        f.samples = 576;
    }
    f.strip = 0;
    f.channels = (h[3] >> 6) == 3 ? 1 : 2;
    f.codec = layer == 3 ? fourcc(".mp3") : layer == 2 ? fourcc(".mp2") : fourcc(".mp1");
    return f.bytes >= 4;
}

bool dolbyHeader(const uint8_t* h, AudioFrame& f) {
    DolbyFrame d;
    if (!dolbyFrame(h, d)) return false;
    f.strip = 0;
    f.rate = d.rate;
    f.bytes = d.bytes;
    f.channels = d.channels;
    f.samples = d.samples;
    f.codec = d.codec;
    f.joins = d.dependent;
    return true;
}

bool dtsHeader(const uint8_t* h, AudioFrame& f) {
    f.codec = fourcc("dts ");
    f.strip = 0;
    if (be32(h) == 0x64582025) {
        BitReader r{h, 12};
        r.skip(42);
        const bool large = r.bit();
        r.skip(large ? 12 : 8);
        f.bytes = r.bits(large ? 20 : 16) + 1;
        f.joins = true;
        f.rate = 48000;
        return true;
    }
    uint8_t wide[16] = {};
    memcpy(wide, h, 12);
    DolbyFrame core;
    if (!dtsFrame(wide, core)) return false;
    f.samples = core.samples;
    f.bytes = core.bytes;
    f.rate = core.rate;
    f.channels = core.channels;
    return true;
}

bool trueHdHeader(const uint8_t* h, AudioFrame& f) {
    const bool major = h[4] == 0xF8 && h[5] == 0x72 && h[6] == 0x6F && (h[7] == 0xBA || h[7] == 0xBB);
    f.bytes = uint32_t((h[0] & 15) << 8 | h[1]) * 2;
    f.strip = 0;
    f.codec = fourcc("mlpa");
    f.channels = 2;
    if (major) {
        const int code = h[7] == 0xBA ? h[8] >> 4 : h[9] >> 4;
        if ((code & 7) > 2) return false;
        f.rate = (code & 8 ? 44100 : 48000) << (code & 7);
        f.samples = 40u << (code & 7);
    } else {
        f.joins = true;
    }
    return f.bytes >= 10;
}

int opusHeader(const std::vector<uint8_t>& h, AudioFrame& f) {
    if (h[0] != 0x7F || (h.size() > 1 && (h[1] & 0xE0) != 0xE0)) return -1;
    size_t at = 2;
    uint32_t size = 0;
    do {
        if (at >= h.size()) return h.size() < 256 ? 0 : -1;
        size += h[at];
    } while (h[at++] == 255);
    if (!size) return -1;
    at += (h[1] & 0x10 ? 2 : 0) + (h[1] & 8 ? 2 : 0);
    if (h[1] & 4) {
        if (at >= h.size()) return 0;
        at += 1 + size_t(h[at]);
    }
    const size_t need = at + std::min<uint32_t>(size, 2);
    if (h.size() < need) return 0;
    f.codec = fourcc("Opus");
    f.rate = 48000;
    f.samples = opusSamples(h.data() + at, need - at);
    f.strip = uint32_t(at);
    f.bytes = f.strip + size;
    return f.samples ? 1 : -1;
}

std::vector<uint8_t> opusConfig(int code) {
    static const uint8_t streams[9] = {1, 1, 1, 2, 2, 3, 4, 4, 5}, coupled[9] = {1, 0, 1, 1, 2, 2, 2, 3, 3};
    static const uint8_t places[8][8] = {{0}, {0, 1}, {0, 2, 1}, {0, 1, 2, 3}, {0, 4, 1, 2, 3}, {0, 4, 1, 2, 3, 5}, {0, 4, 1, 2, 3, 5, 6}, {0, 6, 1, 2, 3, 4, 5, 7}};
    const int channels = code ? code : 2;
    std::vector<uint8_t> out = {'O', 'p', 'u', 's', 'H', 'e', 'a', 'd', 1, uint8_t(channels), 0, 0, 0x80, 0xBB, 0, 0, 0, 0, uint8_t(code > 2 || !code ? (code ? 1 : 255) : 0)};
    if (out[18]) {
        out.push_back(streams[code]);
        out.push_back(coupled[code]);
        out.insert(out.end(), places[channels - 1], places[channels - 1] + channels);
    }
    return out;
}

struct MpegPicture {
    int type = 0;
    int temporal = -1;
    int structure = 3;
    int span = 2;
    bool stamped = false;
};

struct MpegShape {
    bool valid = false;
    bool second = false;
    bool progressive = true;
    int width = 0;
    int height = 0;
    int64_t up = 1;
    int64_t down = 25;
    Color color;

    void sequence(const uint8_t* p, size_t n) {
        static const int rates[9][2] = {{25, 1}, {24000, 1001}, {24, 1}, {25, 1}, {30000, 1001}, {30, 1}, {50, 1}, {60000, 1001}, {60, 1}};
        if (n < 8) return;
        width = p[1] << 4 | p[2] >> 4;
        height = (p[2] & 15) << 8 | p[3];
        const int code = p[4] & 15;
        down = rates[code > 8 ? 0 : code][0];
        up = rates[code > 8 ? 0 : code][1];
        valid = width > 0 && height > 0;
    }
    void extension(const uint8_t* p, size_t n) {
        const int kind = p[1] >> 4;
        if (kind == 1 && n >= 7) {
            second = true;
            progressive = p[2] & 8;
            width |= ((p[2] & 1) << 1 | p[3] >> 7) << 12;
            height |= (p[3] >> 5 & 3) << 12;
            up *= (p[6] & 31) + 1;
            down *= (p[6] >> 5 & 3) + 1;
        } else if (kind == 2 && n >= 5 && (p[1] & 1)) {
            color.known = true;
            color.primaries = p[2];
            color.transfer = p[3];
            color.matrix = p[4];
        }
    }
};

struct Chunk {
    uint64_t at = 0;
    uint32_t size = 0;
    uint64_t file = 0;
    uint8_t skip = 0;
};

struct Stamp {
    uint64_t at = 0;
    int64_t pts = 0;
    int64_t dts = 0;
};

struct Unit {
    bool open = false;
    uint64_t start = 0;
    Place place;
    uint64_t size = 0;
    bool picture = false;
    bool key = false;
    bool intra = false;
    bool stamped = false;
    int64_t pts = 0;
    int64_t dts = 0;
    bool field = false;
    bool bottom = false;
    uint32_t frameNumber = 0;
    int fields = 0;
    int count = -1;
};

struct Stream {
    int only = -1;
    bool joined = false;
    uint16_t pid = 0;
    uint16_t program = 0;
    Flavor flavor = Flavor::Avc;
    Track track;
    std::vector<Where> where;
    int counter = -1;
    Pes pes;
    uint64_t position = 0;
    std::array<Chunk, 16> recent;
    size_t recentAt = 0;
    std::deque<Stamp> stamps;
    bool clocked = false;
    int64_t clock = 0;
    int64_t placed = 0;
    int64_t stride = 0;

    int zeros = 0;
    bool inside = false;
    uint64_t nalStart = 0;
    uint64_t nalBody = 0;
    Place nalPlace;
    std::vector<uint8_t> head;
    size_t limit = 0;
    Unit current;
    Unit lead;
    NalList vps, sps, pps;
    VideoInfo info;
    HevcFields order;
    bool started = false;
    bool needKey = false;

    uint8_t header[12];
    size_t have = 0;
    uint64_t remaining = 0;
    uint64_t frameStart = 0;
    uint64_t frameEnd = 0;
    Place framePlace;
    AudioFrame frame;
    bool anchored = false;
    int64_t anchor = 0;
    uint64_t sinceAnchor = 0;
    uint64_t unitsJoined = 0;

    MpegShape shape;
    MpegPicture seen;
    std::vector<MpegPicture> pictures;
    uint8_t disc[7];
    uint64_t pcmFrom = 0;
    Place pcmPlace;

    bool video() const { return flavor == Flavor::Avc || flavor == Flavor::Hevc || flavor == Flavor::Mpeg; }

    Place locate(uint64_t position) const {
        if (joined) return {position, 0};
        for (const Chunk& c : recent) {
            if (c.size && position >= c.at && position < c.at + c.size) return {c.file, uint8_t(c.skip + (position - c.at))};
        }
        return {};
    }

    bool stampFor(uint64_t position, Stamp& out) {
        bool found = false;
        while (!stamps.empty() && stamps.front().at <= position) {
            out = stamps.front();
            stamps.pop_front();
            found = true;
        }
        return found;
    }

    void lose() {
        if (current.picture && lead.open) emit(current, lead.start);
        pes.state = Pes::State::Idle;
        stamps.clear();
        inside = false;
        zeros = 0;
        current = Unit();
        lead = Unit();
        pcmPlace = Place();
        needKey = true;
        head.clear();
        have = 0;
        remaining = 0;
        anchored = false;
    }

    void begin(Unit& unit) {
        unit.open = true;
        unit.start = nalStart;
        unit.place = nalPlace;
        Stamp stamp;
        if (stampFor(nalStart, stamp)) {
            unit.stamped = true;
            unit.pts = stamp.pts;
            unit.dts = stamp.dts;
        }
    }

    void emit(Unit& unit, uint64_t end) {
        Unit u = unit;
        unit = Unit();
        if (!u.open || !u.picture || !u.size || end <= u.start) return;
        uint64_t raw = end - u.start;
        if (raw > kLargestUnit || u.size > kLargestUnit || u.place.file == kNowhere) return;
        const MpegPicture shown = seen;
        if (flavor == Flavor::Mpeg) {
            u.size = raw;
            if (!started) {
                if (!u.key || !shape.valid) return;
                started = true;
                needKey = false;
                track.codec = shape.second ? fourcc("mp2v") : fourcc("mp1v");
                track.width = shape.width;
                track.height = shape.height;
                track.interlaced = shape.second && !shape.progressive;
                track.color = shape.color;
            }
        }
        if (!started) {
            if (!u.key && !u.intra) return;
            std::vector<uint8_t> config = flavor == Flavor::Avc ? buildAvcConfig(sps, pps) : buildHevcConfig(vps, sps, pps);
            if (config.empty() || !info.valid) return;
            started = true;
            needKey = false;
            track.codec = flavor == Flavor::Avc ? fourcc("avc1") : fourcc("hvc1");
            track.configType = flavor == Flavor::Avc ? fourcc("avcC") : fourcc("hvcC");
            track.config = std::move(config);
            track.width = info.width;
            track.height = info.height;
            track.interlaced = info.interlaced;
            track.color.known = info.rangeKnown || info.colorKnown;
            track.color.primaries = info.primaries;
            track.color.transfer = info.transfer;
            track.color.matrix = info.matrix;
            track.color.full = info.full;
        }
        if (needKey && !u.key && !u.intra) return;
        needKey = false;
        Sample s;
        s.offset = u.place.file;
        s.size = uint32_t(u.size);
        s.sync = u.key;
        if (u.stamped) {
            s.pts = u.pts;
            s.dts = u.dts;
        } else if (flavor == Flavor::Mpeg) {
            s.pts = s.dts = 0;
        } else if (!track.samples.empty()) {
            size_t n = track.samples.size();
            int64_t step = n > 1 ? track.samples[n - 1].dts - track.samples[n - 2].dts : 3000;
            s.dts = track.samples[n - 1].dts + std::max<int64_t>(step, 1);
            s.pts = s.dts;
        } else {
            return;
        }
        track.samples.push_back(s);
        pictures.push_back(shown);
        pictures.back().stamped = u.stamped;
        if (flavor != Flavor::Mpeg) pictures.back().temporal = u.count;
        where.push_back({uint32_t(raw), u.place.skip});
    }

    void keep(NalList& list) {
        if (started || list.size() >= 32 || head.size() >= 65536) return;
        if (std::find(list.begin(), list.end(), head) == list.end()) list.push_back(head);
    }

    void finishCode() {
        const int code = head[0];
        if (code == 0xB3 || code == 0xB8 || code == 0) {
            const int temporal = head.size() > 2 ? head[1] << 2 | head[2] >> 6 : -1;
            const bool second = code == 0 && current.picture && current.fields == 1 && seen.structure != 3 && temporal == seen.temporal && !lead.open;
            if (second) {
                current.fields = 2;
                return;
            }
            if (current.picture) {
                emit(current, lead.open ? lead.start : nalStart);
                if (lead.open) current = lead;
                lead = Unit();
            }
            if (!current.open) begin(current);
            if (code == 0xB3) shape.sequence(head.data(), head.size());
            if (code != 0) return;
            current.picture = true;
            current.fields = 1;
            current.size = 1;
            seen = MpegPicture();
            seen.temporal = temporal;
            seen.type = head.size() > 2 ? head[2] >> 3 & 7 : 0;
            current.key = seen.type == 1;
        } else if (code == 0xB5 && head.size() > 4) {
            if (head[1] >> 4 != 8) {
                if (!current.picture) shape.extension(head.data(), head.size());
            } else if (current.picture && current.fields == 1) {
                seen.structure = head[3] & 3;
                const bool top = head[4] & 0x80, again = head[4] & 2;
                if (seen.structure == 3 && again) seen.span = shape.progressive ? (top ? 6 : 4) : 3;
            }
        }
    }

    void finishNal(uint64_t end) {
        if (end <= nalBody || head.empty()) return;
        if (flavor == Flavor::Mpeg) return finishCode();
        uint64_t size = end - nalBody;
        if (head.size() > size) head.resize(size_t(size));
        bool picture, starter, key, first, dropped, intra = false;
        bool field = false, bottom = false;
        uint32_t frameNumber = 0;
        int count = -1;
        if (flavor == Flavor::Avc) {
            int type = head[0] & 31;
            picture = type >= 1 && type <= 5;
            dropped = type == 9 || type == 12;
            starter = (type >= 6 && type <= 9) || (type >= 14 && type <= 18);
            key = type == 5;
            first = false;
            if (type == 7) {
                keep(sps);
                if (!info.valid) info = parseAvcSps(head.data(), head.size());
            } else if (type == 8) {
                keep(pps);
            } else if (picture) {
                std::vector<uint8_t> body = unescape(head.data() + 1, head.size() - 1);
                BitReader r{body.data(), body.size()};
                first = r.ue() == 0;
                const uint32_t sliceType = r.ue();
                intra = first && sliceType % 5 == 2;
                r.ue();
                if (info.separatePlanes) r.skip(2);
                frameNumber = r.bits(info.frameNumBits);
                if (info.valid && info.interlaced && r.bit()) {
                    field = true;
                    bottom = r.bit();
                }
                if (!r.ok) field = intra = false;
                if (first && info.orderType == 0) {
                    if (type == 5) r.ue();
                    count = int(r.bits(info.orderBits));
                    if (!r.ok) count = -1;
                }
            }
        } else {
            if (size < 2) return;
            int type = (head[0] >> 1) & 63;
            picture = type < 32;
            dropped = type == 35 || type == 38;
            starter = (type >= 32 && type <= 35) || type == 39 || (type >= 41 && type <= 44) || (type >= 48 && type <= 55);
            key = type >= 16 && type <= 21;
            first = picture && head.size() > 2 && (head[2] & 0x80);
            if (type == 32) keep(vps);
            if (type == 33) {
                keep(sps);
                if (!info.valid) info = parseHevcSps(head.data(), head.size());
                order.countBits = info.orderBits;
                order.separate = info.separatePlanes;
            }
            if (type == 34) {
                if (pps.empty()) hevcPps(head.data(), head.size(), order);
                keep(pps);
            }
            if (first && order.usable && info.valid) count = int(hevcCount(head.data(), head.size(), order));
        }
        uint64_t added = dropped ? 0 : 4 + size;
        if (picture) {
            bool boundary = current.picture && (first || lead.open);
            if (boundary && first && field && current.field && current.fields == 1 && current.bottom != bottom && current.frameNumber == frameNumber) {
                current.size += lead.size;
                current.fields = 2;
                lead = Unit();
                boundary = false;
            }
            if (boundary) {
                emit(current, lead.open ? lead.start : nalStart);
                if (lead.open) {
                    current = lead;
                    lead = Unit();
                }
            }
            if (!current.open) begin(current);
            if (!current.picture) {
                current.field = field;
                current.bottom = bottom;
                current.frameNumber = frameNumber;
                current.fields = 1;
                current.count = count;
            }
            current.size += added;
            current.picture = true;
            current.key = current.key || key;
            current.intra = current.intra || intra;
        } else {
            Unit& target = (starter && current.picture) || lead.open ? lead : current;
            if (!target.open) begin(target);
            target.size += added;
            target.key = target.key || (flavor == Flavor::Avc && (head[0] & 31) == 6 && avcRecoveryPoint(head.data(), head.size()));
        }
    }

    void video(const uint8_t* p, size_t n) {
        for (size_t i = 0; i < n; ++i) {
            uint8_t b = p[i];
            if (zeros >= 2 && b == 1) {
                if (inside) finishNal(position + i - zeros);
                inside = true;
                nalStart = position + i - 2;
                nalPlace = locate(nalStart);
                nalBody = position + i + 1;
                head.clear();
                limit = 0;
                zeros = 0;
                continue;
            }
            if (inside) {
                if (head.empty()) {
                    int type = flavor == Flavor::Avc ? b & 31 : (b >> 1) & 63;
                    bool whole = flavor == Flavor::Avc ? type >= 6 && type <= 8 : type >= 32 && type <= 34;
                    limit = flavor == Flavor::Mpeg ? 12 : whole ? 65536 : 32;
                }
                if (head.size() < limit) {
                    head.push_back(b);
                } else if (b != 0 && zeros == 0) {
                    const void* zero = memchr(p + i, 0, n - i);
                    if (!zero) return;
                    i = size_t(static_cast<const uint8_t*>(zero) - p);
                    zeros = 1;
                    continue;
                }
            }
            zeros = b == 0 ? zeros + 1 : 0;
        }
    }

    void finishFrame() {
        if (track.samples.empty()) {
            track.codec = frame.codec;
            track.sampleRate = frame.rate;
            if (flavor != Flavor::Opus) track.channels = frame.channels;
            if (flavor == Flavor::Adts) {
                track.configType = fourcc("ASC ");
                track.config.assign(frame.config, frame.config + 2);
            }
        }
        if (frame.joins && !track.samples.empty() && frameEnd == frameStart && where.back().raw < (1u << 20)) {
            if (flavor == Flavor::TrueHd) {
                const uint32_t unit = track.sampleRate > 96000 ? 160 : track.sampleRate > 48000 ? 80 : 40;
                Stamp stamp;
                if (stampFor(frameStart, stamp)) {
                    anchor = stamp.pts;
                    sinceAnchor = 0;
                }
                sinceAnchor += unit;
                track.samples.back().duration = uint32_t(++unitsJoined * unit * 90000 / uint64_t(track.sampleRate));
            }
            track.samples.back().size += frame.bytes;
            where.back().raw += frame.bytes;
            frameEnd = frameStart + frame.bytes;
            return;
        }
        Stamp stamp;
        int64_t pts;
        if (stampFor(frameStart, stamp)) {
            pts = stamp.pts;
            if (flavor == Flavor::DvdPcm) {
                const uint64_t rate = uint64_t(frame.rate);
                pts += int64_t((frameStart - stamp.at) * frame.samples / frame.bytes * 90000 / rate);
                const int64_t running = anchor + int64_t(sinceAnchor * 90000 / rate);
                if (anchored && std::abs(running - pts) < 4500) pts = running;
            }
            anchored = true;
            anchor = pts;
            sinceAnchor = 0;
        } else if (anchored) {
            pts = anchor + int64_t((sinceAnchor * 90000 + uint64_t(frame.rate) / 2) / uint64_t(frame.rate));
        } else {
            return;
        }
        sinceAnchor += frame.samples;
        unitsJoined = 1;
        Sample s;
        s.offset = framePlace.file;
        s.size = flavor == Flavor::DvdPcm ? frame.samples * uint32_t(frame.channels * track.bits / 8) : frame.bytes - frame.strip;
        s.pts = s.dts = pts;
        s.duration = uint32_t(uint64_t(frame.samples) * 90000 / uint64_t(frame.rate));
        s.sync = true;
        track.samples.push_back(s);
        where.push_back({frame.bytes, framePlace.skip});
        frameEnd = frameStart + frame.bytes;
    }

    void opus(const uint8_t* p, size_t n) {
        for (size_t i = 0; i < n;) {
            if (remaining) {
                const size_t take = size_t(std::min<uint64_t>(remaining, n - i));
                remaining -= take;
                i += take;
                if (!remaining) finishFrame();
                continue;
            }
            if (head.empty()) frameStart = position + i;
            head.push_back(p[i++]);
            AudioFrame parsed;
            const int known = opusHeader(head, parsed);
            if (!known) continue;
            const size_t taken = head.size();
            head.clear();
            if (known < 0) continue;
            frame = parsed;
            framePlace = locate(frameStart);
            remaining = framePlace.file == kNowhere ? 0 : frame.bytes - taken;
            if (!remaining && framePlace.file != kNowhere) finishFrame();
        }
    }

    void audio(const uint8_t* p, size_t n) {
        size_t need = flavor == Flavor::Adts ? 7 : flavor == Flavor::MpegAudio ? 4 : flavor == Flavor::Dts ? 12 : flavor == Flavor::TrueHd ? 10 : flavor == Flavor::DvdPcm ? 1 : 8;
        size_t i = 0;
        while (i < n) {
            if (remaining) {
                size_t take = size_t(std::min<uint64_t>(remaining, n - i));
                remaining -= take;
                i += take;
                if (!remaining) finishFrame();
                continue;
            }
            if (have == 0) frameStart = position + i;
            header[have++] = p[i++];
            if (have < need) continue;
            AudioFrame parsed;
            bool good = flavor == Flavor::Adts ? adtsHeader(header, parsed) : flavor == Flavor::MpegAudio ? mpegAudioHeader(header, parsed) : flavor == Flavor::Dts ? dtsHeader(header, parsed) :
                flavor == Flavor::TrueHd ? trueHdHeader(header, parsed) : flavor == Flavor::DvdPcm ? dvdPcm(parsed) : dolbyHeader(header, parsed);
            if (good && parsed.joins && (track.samples.empty() || frameEnd != frameStart)) good = false;
            if (good && parsed.joins && parsed.rate <= 0) parsed.rate = track.sampleRate;
            if (good && parsed.bytes >= need && parsed.rate > 0) {
                frame = parsed;
                framePlace = locate(frameStart);
                remaining = frame.bytes - need;
                have = 0;
                if (framePlace.file == kNowhere) remaining = 0;
                else if (!remaining) finishFrame();
            } else {
                memmove(header, header + 1, need - 1);
                have = need - 1;
                ++frameStart;
            }
        }
    }

    bool dvdPcm(AudioFrame& f) {
        static const int rates[4] = {48000, 96000, 44100, 32000};
        const int bits = 16 + (disc[5] >> 6) * 4;
        if (bits > 24) return false;
        f.channels = (disc[5] & 7) + 1;
        f.rate = rates[disc[5] >> 4 & 3];
        f.samples = 960;
        f.bytes = uint32_t(f.samples) * uint32_t(f.channels * bits) / 8;
        f.codec = fourcc("lpcm");
        if (track.samples.empty()) {
            track.bits = bits == 16 ? 16 : 24;
            track.bigEndian = true;
        } else if (f.channels != track.channels || f.rate != track.sampleRate || (bits == 16) != (track.bits == 16)) {
            return false;
        }
        return true;
    }

    static int bluChannels(const uint8_t* h) {
        static const uint8_t counts[16] = {0, 1, 0, 2, 3, 3, 4, 4, 5, 6, 7, 8, 0, 0, 0, 0};
        return counts[h[2] >> 4];
    }

    void finishPcm(uint64_t end) {
        const Place place = pcmPlace;
        pcmPlace = Place();
        if (place.file == kNowhere || end <= pcmFrom) return;
        static const uint64_t masks[16] = {0, 0x4, 0, 0x3, 0x7, 0x103, 0x107, 0x603, 0x607, 0x60F, 0x637, 0x63F, 0, 0, 0, 0};
        const int count = bluChannels(disc), bits = (disc[3] >> 6) == 1 ? 16 : (disc[3] >> 6) == 3 || (disc[3] >> 6) == 2 ? 24 : 0;
        const int code = disc[2] & 15, rate = code == 1 ? 48000 : code == 4 ? 96000 : code == 5 ? 192000 : 0;
        if (!count || !bits || !rate || end - pcmFrom > (1u << 20)) return;
        const uint32_t frames = uint32_t((end - pcmFrom) / uint64_t(((count + 1) & ~1) * bits / 8));
        if (!frames || (!track.samples.empty() && (track.channels != count || track.bits != bits || track.sampleRate != rate))) return;
        if (track.samples.empty()) {
            track.codec = fourcc("lpcm");
            track.bigEndian = true;
            track.bits = bits;
            track.channels = count;
            track.sampleRate = rate;
            track.channelMask = masks[disc[2] >> 4];
        }
        Stamp stamp;
        if (stampFor(pcmFrom, stamp)) {
            anchored = true;
            anchor = stamp.pts;
            sinceAnchor = 0;
        }
        if (!anchored) return;
        Sample s;
        s.offset = place.file;
        s.size = frames * uint32_t(count * bits / 8);
        s.pts = s.dts = anchor + int64_t(sinceAnchor * 90000 / uint64_t(rate));
        s.duration = uint32_t(uint64_t(frames) * 90000 / uint64_t(rate));
        s.sync = true;
        sinceAnchor += frames;
        track.samples.push_back(s);
        where.push_back({frames * uint32_t(((count + 1) & ~1) * bits / 8), place.skip});
    }

    void feed(const uint8_t* p, size_t n, uint64_t file, uint8_t skip, bool fresh) {
        if (flavor == Flavor::BluPcm) {
            if (fresh) {
                finishPcm(position);
                if (n > 4) {
                    memcpy(disc, p, 4);
                    pcmFrom = position + 4;
                    pcmPlace = {file, uint8_t(skip + 4)};
                }
            }
            position += n;
            return;
        }
        if (flavor == Flavor::Guess) {
            if (!fresh || n < 2) return;
            if (n >= 4 && be32(p) == 0x7FFE8001) flavor = Flavor::Dts;
            else if (p[0] == 0x0B && p[1] == 0x77) flavor = Flavor::Dolby;
            else if (p[0] == 0xFF && (p[1] & 0xF6) == 0xF0) flavor = Flavor::Adts;
            else if (p[0] == 0xFF && (p[1] & 0xE0) == 0xE0) flavor = Flavor::MpegAudio;
            else return;
        }
        recent[recentAt] = {position, uint32_t(n), file, skip};
        recentAt = (recentAt + 1) % recent.size();
        if (video()) video(p, n);
        else if (flavor == Flavor::Opus) opus(p, n);
        else audio(p, n);
        position += n;
    }

    void finish() {
        if (flavor == Flavor::BluPcm) finishPcm(position);
        if (flavor == Flavor::DvdPcm && remaining) {
            const uint32_t block = frame.bytes * 4 / frame.samples;
            const uint32_t blocks = uint32_t((frame.bytes - remaining) / block);
            frame.bytes = blocks * block;
            frame.samples = blocks * 4;
            if (blocks) finishFrame();
        }
        if (!video()) return;
        uint64_t end = position - uint64_t(zeros);
        if (inside) finishNal(end);
        emit(current, lead.open ? lead.start : end);
    }
};

struct Section {
    std::vector<uint8_t> data;

    bool feed(const Payload& part) {
        if (part.starts) {
            size_t pointer = part.p[0];
            if (1 + pointer >= part.n) return false;
            data.assign(part.p + 1 + pointer, part.p + part.n);
        } else {
            if (data.empty() || data.size() > 2048) return false;
            data.insert(data.end(), part.p, part.p + part.n);
        }
        if (data.size() < 3) return false;
        size_t need = 3 + (size_t(data[1] & 0x0F) << 8 | data[2]);
        if (need > 1024 || need < 12) {
            data.clear();
            return false;
        }
        if (data.size() < need) return false;
        data.resize(need);
        return sectionCrc(data.data(), need) == 0;
    }
};

struct Run {
    uint64_t at = 0;
    uint64_t file = 0;
    uint32_t size = 0;
};

struct TsIndex {
    Geometry shape;
    const char* label = "mpegts";
    std::map<uint32_t, std::vector<Run>> runs;
    std::vector<Track> list;
    std::vector<std::vector<Where>> places;
    std::vector<Flavor> flavors;
};

class TsReader : public Reader {
public:
    ~TsReader() override { if (file) fclose(file); }
    const char* format() const override { return shared->label; }
    const std::vector<Track>& tracks() const override { return shared->list; }

    bool read(const Track& track, uint32_t index, uint8_t* out) override {
        const auto& [shape, label, runs, list, places, flavors] = *shared;
        size_t slot = 0;
        while (slot < list.size() && list[slot].id != track.id) ++slot;
        if (slot == list.size() || index >= list[slot].samples.size() || index >= places[slot].size()) return false;
        const Sample& s = list[slot].samples[index];
        const Where& w = places[slot][index];
        scratch.resize(w.raw);
        only = track.id >> 16 ? int(track.id >> 16) : -1;
        if (!gather(track.id, s.offset, w)) return false;
        Flavor flavor = flavors[slot];
        if (flavor == Flavor::Mpeg) {
            if (w.raw != s.size) return false;
            memcpy(out, scratch.data(), s.size);
            return true;
        }
        if (flavor == Flavor::BluPcm || flavor == Flavor::DvdPcm) return unpack(list[slot], flavor == Flavor::BluPcm, s.size, out);
        if (flavor != Flavor::Avc && flavor != Flavor::Hevc) {
            size_t strip = 0;
            if (flavor == Flavor::Adts) strip = w.raw >= 2 && (scratch[1] & 1) ? 7 : 9;
            if (flavor == Flavor::Opus && w.raw > s.size) strip = w.raw - s.size;
            if (w.raw < strip || w.raw - strip != s.size) return false;
            memcpy(out, scratch.data() + strip, s.size);
            return true;
        }
        size_t total = 0;
        bool fits = true;
        annexNals(scratch.data(), scratch.size(), [&](const uint8_t* nal, size_t size) {
            int type = flavor == Flavor::Avc ? nal[0] & 31 : (nal[0] >> 1) & 63;
            bool dropped = flavor == Flavor::Avc ? type == 9 || type == 12 : type == 35 || type == 38;
            if (dropped || !fits || (flavor == Flavor::Hevc && size < 2)) return;
            if (size + 4 > s.size - total) {
                fits = false;
                return;
            }
            out[total] = uint8_t(size >> 24);
            out[total + 1] = uint8_t(size >> 16);
            out[total + 2] = uint8_t(size >> 8);
            out[total + 3] = uint8_t(size);
            memcpy(out + total + 4, nal, size);
            total += size + 4;
        });
        return fits && total == s.size;
    }

    bool open(const std::string& path, std::string* error) {
        auto fail = [&](const char* text) {
            if (error) *error = text;
            return false;
        };
        file = openRead(path);
        if (!file) return fail("cannot open file");
        uint8_t head[1024];
        size_t got = fread(head, 1, sizeof head, file);
        static const Geometry shapes[3] = {{188, 0}, {192, 4}, {204, 0}};
        bool known = false;
        Geometry shape;
        for (const Geometry& candidate : shapes) {
            size_t matches = 0;
            for (size_t at = candidate.lead; at < got && head[at] == 0x47; at += candidate.size) ++matches;
            if (matches >= 2 && (matches >= 5 || candidate.lead + matches * candidate.size >= got)) {
                shape = candidate;
                known = true;
                break;
            }
        }
        if (!known) return fail("not an MPEG transport stream");
        reading.file = file;
        reading.shape = shape;
        shared = std::static_pointer_cast<TsIndex>(sharedIndex(path, IndexKind::Streams, [&] {
            shared = std::make_shared<TsIndex>();
            shared->shape = shape;
            index();
            return shared;
        }));
        if (shared->list.empty()) return fail("no supported streams in the transport stream");
        reading.shape = shared->shape;
        return true;
    }

protected:
    FILE* file = nullptr;
    std::shared_ptr<TsIndex> shared = std::make_shared<TsIndex>();
    int only = -1;
    std::vector<uint8_t> scratch;
    Walker reading;

    static bool apart(int only, int extension) { return only >= 0 && (only == 0x76) != (extension == 0x76); }

    virtual bool gather(uint32_t id, uint64_t offset, const Where& where) { return collect(offset, where.skip, uint16_t(id), scratch.data(), where.raw); }

    bool unpack(const Track& track, bool blu, uint32_t size, uint8_t* out) const {
        const int count = track.channels, wide = track.bits / 8;
        const uint32_t frames = size / uint32_t(count * wide);
        const uint8_t* from = scratch.data();
        if (!blu) {
            if (track.bits == 16) {
                if (scratch.size() != size) return false;
                memcpy(out, from, size);
                return true;
            }
            const uint32_t group = count == 1 ? 2 : 4, total = frames * uint32_t(count);
            const bool full = scratch.size() == size_t(size);
            const uint32_t step = group * 2 + (full ? group : group / 2);
            if (total % group || scratch.size() != size_t(total / group) * step) return false;
            for (uint32_t i = 0; i < total; i += group, from += step) {
                for (uint32_t k = 0; k < group; ++k, out += 3) {
                    out[0] = from[2 * k];
                    out[1] = from[2 * k + 1];
                    out[2] = full ? from[2 * group + k] : uint8_t(k & 1 ? from[2 * group + k / 2] << 4 : from[2 * group + k / 2] & 0xF0);
                }
            }
            return true;
        }
        static const uint8_t six[8] = {0, 1, 2, 5, 3, 4}, seven[8] = {0, 1, 2, 4, 5, 3, 6}, eight[8] = {0, 1, 2, 7, 4, 5, 3, 6}, plain[8] = {0, 1, 2, 3, 4, 5, 6, 7};
        const uint8_t* order = count == 6 ? six : count == 7 ? seven : count == 8 ? eight : plain;
        const size_t stride = size_t((count + 1) & ~1) * size_t(wide);
        if (scratch.size() != stride * frames) return false;
        for (uint32_t i = 0; i < frames; ++i, from += stride)
            for (int c = 0; c < count; ++c, out += wide) memcpy(out, from + order[c] * wide, size_t(wide));
        return true;
    }

    bool collect(uint64_t offset, uint8_t skip, uint16_t pid, uint8_t* out, size_t raw) {
        reading.start(offset, reading.shape.size * std::clamp<size_t>(raw / 32, 8, 256));
        Pes pes;
        pes.state = Pes::State::Payload;
        int counter = -1;
        size_t got = 0;
        bool first = true, aside = false;
        const uint8_t* packet;
        uint64_t place;
        while (got < raw) {
            if (!reading.next(packet, place)) return false;
            Payload part;
            if (!payloadOf(packet, part)) {
                if (part.hollow && part.pid == pid) counter = part.counter;
                continue;
            }
            if (part.pid != pid) continue;
            if (part.scrambled) return false;
            if (counter >= 0 && part.counter == counter) continue;
            counter = part.counter;
            std::pair<const uint8_t*, size_t> data;
            if (first) {
                if (place != offset || skip >= part.n) return false;
                data = {part.p + skip, part.n - skip};
                first = false;
            } else {
                data = pes.feed(part.p, part.n, part.starts);
                if (pes.fresh) aside = apart(only, pes.extension);
                if (aside) continue;
            }
            size_t take = std::min(data.second, raw - got);
            memcpy(out + got, data.first, take);
            got += take;
        }
        return true;
    }

    struct ProgramClock {
        int64_t latest = 0;
        int64_t offset = 0;
    };

    struct Clocks {
        bool clocked = false;
        bool early = false;
        int64_t clock = 0;
        std::map<uint16_t, ProgramClock> programs;
    };

    void take(Stream& s, const Payload& part, uint64_t place, std::vector<std::unique_ptr<Stream>>& streams, Clocks& clocks) {
        if (part.scrambled) {
            s.lose();
            s.counter = part.counter;
            return;
        }
        if (s.counter >= 0) {
            if (part.counter == s.counter) return;
            if (part.counter != ((s.counter + 1) & 15) && !part.jump) s.lose();
        }
        s.counter = part.counter;
        auto data = s.pes.feed(part.p, part.n, part.starts);
        if (s.pes.fresh && apart(s.only, s.pes.extension)) {
            s.pes.state = Pes::State::Idle;
            return;
        }
        if (s.pes.fresh && s.pes.timed) stamp(s, s.pes.pts, s.pes.dts, streams, clocks);
        if (data.second) s.feed(data.first, data.second, place, uint8_t(data.first - part.p), s.pes.fresh);
    }

    void stamp(Stream& s, int64_t shown, int64_t decoded, std::vector<std::unique_ptr<Stream>>& streams, Clocks& clocks) {
        int64_t near = s.clocked ? s.clock : clocks.clocked ? clocks.clock : decoded;
        int64_t dts = unwrap(decoded, near);
        int64_t pts = unwrap(shown, dts);
        if (!clocks.clocked) clocks.early = dts > kClockMask - 60 * 90000;
        ProgramClock& program = clocks.programs[s.program];
        if (s.clocked) {
            const int64_t own = dts + program.offset - s.placed, all = dts + program.offset - program.latest;
            if ((own < -90000 && all < -90000) || (own > 900000 && all > 900000)) {
                int64_t reached = s.placed + 1;
                for (auto& other : streams)
                    if (other->clocked && other->program == s.program && !other->track.samples.empty())
                        reached = std::max(reached, other->placed + std::clamp<int64_t>(other->stride, 1, 90000));
                program.offset = reached - dts;
            } else if (own > 0) {
                s.stride = own;
            }
        }
        s.clocked = clocks.clocked = true;
        s.clock = clocks.clock = dts;
        s.placed = program.latest = dts + program.offset;
        if (s.stamps.size() >= 64) s.stamps.pop_front();
        s.stamps.push_back({s.position, pts + program.offset, dts + program.offset});
    }

    void index() {
        Walker walk;
        walk.file = file;
        walk.shape = shared->shape;
        walk.start(0, walk.shape.size * 4096);
        std::vector<uint16_t> tables;
        std::vector<Section> sections;
        Section programs;
        std::vector<std::unique_ptr<Stream>> streams;
        Clocks clocks;
        const uint8_t* packet;
        uint64_t place;
        while (walk.next(packet, place)) {
            Payload part;
            if (!payloadOf(packet, part)) {
                if (part.hollow) for (auto& s : streams) if (s->pid == part.pid && part.counter == ((s->counter + 1) & 15)) s->counter = part.counter;
                continue;
            }
            if (part.pid == 0x1FFF) continue;
            if (part.pid == 0) {
                if (!programs.feed(part) || programs.data[0] != 0) continue;
                const std::vector<uint8_t>& d = programs.data;
                for (size_t at = 8; at + 4 <= d.size() - 4; at += 4) {
                    uint16_t program = uint16_t(d[at] << 8 | d[at + 1]);
                    uint16_t pid = uint16_t((d[at + 2] & 0x1F) << 8 | d[at + 3]);
                    if (program && pid && tables.size() < 64 && std::find(tables.begin(), tables.end(), pid) == tables.end()) {
                        tables.push_back(pid);
                        sections.emplace_back();
                    }
                }
                continue;
            }
            auto table = std::find(tables.begin(), tables.end(), part.pid);
            if (table != tables.end()) {
                Section& section = sections[size_t(table - tables.begin())];
                if (section.feed(part) && section.data[0] == 2) describe(section.data, streams);
                continue;
            }
            for (auto& candidate : streams) if (candidate->pid == part.pid) take(*candidate, part, place, streams, clocks);
        }
        for (auto& stream : streams) {
            stream->finish();
            settle(*stream, clocks.early ? kClockMask + 1 : 0);
        }
    }

    void describe(const std::vector<uint8_t>& d, std::vector<std::unique_ptr<Stream>>& streams) {
        size_t end = d.size() - 4;
        if (end < 12) return;
        size_t at = 12 + (size_t(d[10] & 0x0F) << 8 | d[11]);
        bool disc = false;
        for (size_t k = 12; k + 6 <= std::min(at, end); k += 2 + size_t(d[k + 1])) disc = disc || (d[k] == 5 && memcmp(d.data() + k + 2, "HDMV", 4) == 0);
        while (at + 5 <= end) {
            uint8_t type = d[at];
            uint16_t pid = uint16_t((d[at + 1] & 0x1F) << 8 | d[at + 2]);
            size_t extra = size_t(d[at + 3] & 0x0F) << 8 | d[at + 4];
            at += 5;
            if (extra > end - at) return;
            std::string language;
            bool dolby = false, hevc = false, dts = false, opus = false;
            int speakers = 2;
            for (size_t k = at; k + 2 <= at + extra;) {
                uint8_t tag = d[k];
                size_t length = d[k + 1];
                k += 2;
                if (length > at + extra - k) break;
                if (tag == 0x0A && length >= 3) language.assign(d.begin() + long(k), d.begin() + long(k) + 3);
                if (tag == 0x6A || tag == 0x7A) dolby = true;
                if (tag == 0x7B) dts = true;
                if (tag == 0x7F && length >= 2 && d[k] == 0x80) speakers = d[k + 1];
                if (tag == 0x05 && length >= 4) {
                    std::string name(d.begin() + long(k), d.begin() + long(k) + 4);
                    if (name == "AC-3" || name == "EAC3") dolby = true;
                    if (name == "HEVC") hevc = true;
                    if (name == "Opus") opus = true;
                    if (name == "DTS1" || name == "DTS2" || name == "DTS3") dts = true;
                }
                k += length;
            }
            at += extra;
            bool known = true;
            Flavor flavor = Flavor::Avc;
            if (type == 0x1B) flavor = Flavor::Avc;
            else if (type == 0x24 || (type == 0x06 && hevc)) flavor = Flavor::Hevc;
            else if (type == 0x0F) flavor = Flavor::Adts;
            else if (type == 0x03 || type == 0x04) flavor = Flavor::MpegAudio;
            else if (type == 0x01 || type == 0x02) flavor = Flavor::Mpeg;
            else if (type == 0x80 && disc) flavor = Flavor::BluPcm;
            else if (type == 0x83 && disc) flavor = Flavor::TrueHd;
            else if (type == 0x82 || type == 0x85 || type == 0x86 || type == 0x8A || (type == 0x06 && dts)) flavor = Flavor::Dts;
            else if (type == 0x81 || type == 0x87 || type == 0x84 || (type == 0x06 && dolby)) flavor = Flavor::Dolby;
            else if (type == 0x06 && opus) flavor = Flavor::Opus;
            else if (type == 0x06) flavor = Flavor::Guess;
            else known = false;
            bool present = false;
            for (auto& s : streams) if (s->pid == pid) present = true;
            if (!known || present || streams.size() >= 64 || (flavor == Flavor::Opus && speakers > 8)) continue;
            for (char& c : language) c = c >= 'a' && c <= 'z' ? c : c >= 'A' && c <= 'Z' ? char(c + 32) : '?';
            if (language.find('?') != std::string::npos) language.clear();
            Stream& made = *add(streams, flavor, pid);
            made.program = uint16_t(d[3] << 8 | d[4]);
            made.track.language = language;
            if (flavor == Flavor::Opus) {
                made.track.channels = speakers ? speakers : 2;
                made.track.configType = fourcc("OpHd");
                made.track.config = opusConfig(speakers);
            }
            if (flavor == Flavor::TrueHd) {
                made.only = 0x72;
                made.track.id |= 0x720000;
                Stream& core = *add(streams, Flavor::Dolby, pid);
                core.program = made.program;
                core.track.language = language;
                core.only = 0x76;
                core.track.id |= 0x760000;
            }
        }
    }

    static Stream* add(std::vector<std::unique_ptr<Stream>>& streams, Flavor flavor, uint16_t pid) {
        auto stream = std::make_unique<Stream>();
        stream->pid = pid;
        stream->flavor = flavor;
        stream->track.id = pid;
        stream->track.kind = stream->video() ? Kind::Video : Kind::Audio;
        stream->track.timescale = 90000;
        streams.push_back(std::move(stream));
        return streams.back().get();
    }

    static std::vector<uint32_t> counted(const Stream& s) {
        std::vector<int64_t> counts;
        std::vector<bool> fresh;
        for (size_t i = 0; i < s.track.samples.size(); ++i) {
            counts.push_back(s.pictures[i].temporal);
            fresh.push_back(s.track.samples[i].sync);
        }
        return countedOrder(counts, fresh, s.info.orderBits);
    }

    void time(Stream& s, int64_t usual) {
        std::vector<Sample>& samples = s.track.samples;
        const std::vector<MpegPicture>& pictures = s.pictures;
        const size_t n = samples.size();
        std::vector<uint32_t> shown;
        shown.reserve(n);
        size_t held = n;
        if (s.flavor != Flavor::Mpeg) shown = counted(s);
        else for (size_t i = 0; i < n; ++i) {
            if (pictures[i].type == 3) {
                shown.push_back(uint32_t(i));
                continue;
            }
            if (held < n) shown.push_back(uint32_t(held));
            held = i;
        }
        if (held < n) shown.push_back(uint32_t(held));
        const int64_t field = s.flavor != Flavor::Mpeg ? usual * 6 : 90000 * 6 * s.shape.up / std::max<int64_t>(s.shape.down, 1);
        size_t first = 0;
        while (first < n && !pictures[shown[first]].stamped) ++first;
        int64_t fine = first < n ? samples[shown[first]].pts * 12 : 0;
        for (size_t i = std::min(first, n); i-- > 0;) {
            fine -= field * pictures[shown[i]].span;
            samples[shown[i]].pts = fine / 12;
        }
        fine = first < n ? samples[shown[first]].pts * 12 : 0;
        for (size_t i = first; i < n; ++i) {
            Sample& sample = samples[shown[i]];
            if (pictures[shown[i]].stamped) fine = sample.pts * 12;
            else sample.pts = (fine + 6) / 12;
            fine += field * pictures[shown[i]].span;
        }
        for (size_t i = 0; i < n; ++i) {
            Sample& sample = samples[shown[i]];
            const int64_t gap = i + 1 < n ? samples[shown[i + 1]].pts - sample.pts : 0;
            sample.duration = uint32_t(gap > 0 && gap < 900000 ? gap : field * pictures[shown[i]].span / 12);
        }
        for (size_t i = 0; i < n; ++i) {
            if (!pictures[i].stamped) samples[i].dts = i ? samples[i - 1].dts + field * pictures[i - 1].span / 12 : samples[i].pts;
        }
        int64_t ceiling = INT64_MAX;
        for (size_t i = n; i-- > 0;) {
            ceiling = std::min({ceiling, samples[i].dts, samples[i].pts});
            samples[i].dts = ceiling;
        }
    }

    void settle(Stream& s, int64_t turned) {
        Track& track = s.track;
        std::vector<Sample>& samples = track.samples;
        if (samples.empty() || samples.size() > 0xFFFFFFF0u) return;
        if (s.flavor == Flavor::Mpeg) {
            time(s, 0);
        } else if (s.video()) {
            int64_t usual = 3000;
            if (s.info.ticks && s.info.timeScale) {
                int64_t exact = int64_t(uint64_t(s.info.ticks) * 90000 * (s.flavor == Flavor::Avc ? 2 : 1) / s.info.timeScale);
                if (exact > 0 && exact < 900000) usual = exact;
            }
            const size_t bare = size_t(std::count_if(s.pictures.begin(), s.pictures.end(), [](const MpegPicture& p) { return !p.stamped; }));
            const bool ordered = std::none_of(s.pictures.begin(), s.pictures.end(), [](const MpegPicture& p) { return p.temporal < 0; });
            if (bare && ordered) time(s, usual);
            else
            for (size_t i = 0; i < samples.size(); ++i) {
                int64_t step = i + 1 < samples.size() ? samples[i + 1].dts - samples[i].dts : 0;
                if (step <= 0 || step > 900000) step = usual;
                else usual = step;
                samples[i].duration = uint32_t(step);
            }
        }
        int64_t base = samples[0].dts;
        for (Sample& sample : samples) {
            sample.dts -= base;
            sample.pts -= base;
        }
        track.mediaStart = samples[0].pts;
        track.delay = track.mediaStart + base - turned;
        for (uint32_t i = 0; i < samples.size(); ++i) {
            if (samples[i].pts >= track.mediaStart) track.order.push_back(i);
            if (samples[i].sync) track.syncs.push_back(i);
        }
        std::stable_sort(track.order.begin(), track.order.end(), [&](uint32_t a, uint32_t b) { return samples[a].pts < samples[b].pts; });
        shared->list.push_back(std::move(track));
        shared->places.push_back(std::move(s.where));
        shared->flavors.push_back(s.flavor);
        Track& kept = shared->list.back();
        if (s.flavor != Flavor::TrueHd) return;
        std::vector<uint8_t> unit(kept.samples[0].size);
        if (unit.size() >= 28 && read(kept, 0, unit.data())) kept.channels = std::clamp(mlpChannels(unit.data() + 4), 1, 8);
    }
};

class PsReader : public TsReader {
public:
    bool plain(const std::string& path) {
        if (!source.open(path)) return false;
        const uint64_t size = source.size();
        const uint8_t* h = source.view(0, size_t(std::min<uint64_t>(size, 400)));
        Flavor flavor = Flavor::Mpeg;
        if (!h || size < 16) return false;
        const bool started = !h[0] && !h[1] && (h[2] == 1 || (!h[2] && h[3] == 1));
        if (be32(h) == 0x7FFE8001u) flavor = Flavor::Dts;
        else if ((be32(h + 4) & 0xFFFFFFFEu) == 0xF8726FBAu) flavor = Flavor::TrueHd;
        else if (!started || !pictureFlavor(h, size_t(std::min<uint64_t>(size, 400)), flavor)) return false;
        const char* label = flavor == Flavor::Mpeg ? "mpegvideo" : flavor == Flavor::Avc ? "h264" : flavor == Flavor::Hevc ? "hevc" : flavor == Flavor::Dts ? "dts" : "truehd";
        shared = std::static_pointer_cast<TsIndex>(sharedIndex(path, IndexKind::Streams, [&]() -> std::shared_ptr<void> {
            shared = std::make_shared<TsIndex>();
            shared->label = label;
            return scan(flavor) ? shared : nullptr;
        }));
        if (shared) return true;
        shared = std::make_shared<TsIndex>();
        return false;
    }

    bool open(const std::string& path, std::string* error) {
        auto fail = [&](const char* text) {
            if (error) *error = text;
            return false;
        };
        if (!source.open(path)) return fail("cannot open file");
        shared = std::static_pointer_cast<TsIndex>(sharedIndex(path, IndexKind::Streams, [&] {
            shared = std::make_shared<TsIndex>();
            shared->label = "mpeg";
            walk();
            return shared;
        }));
        if (shared->list.empty()) return fail("no supported streams in the program stream");
        return true;
    }

private:
    Source source;
    std::map<uint32_t, uint8_t> kinds;

    bool scan(Flavor flavor) {
        const uint64_t size = source.size();
        std::vector<Track>& list = shared->list;
        std::vector<std::unique_ptr<Stream>> streams;
        Clocks clocks;
        Stream* stream = add(streams, flavor, 0xE0);
        stream->joined = true;
        stamp(*stream, 0, 0, streams, clocks);
        for (uint64_t at = 0; at < size;) {
            const size_t count = size_t(std::min<uint64_t>(size - at, 1 << 20));
            const uint8_t* data = source.view(at, count);
            if (!data) break;
            shared->runs[0xE0].push_back({at, at, uint32_t(count)});
            stream->feed(data, count, at, 0, true);
            at += count;
        }
        stream->finish();
        const VideoInfo info = stream->info;
        settle(*stream, 0);
        if (list.empty()) return false;
        if (flavor != Flavor::Avc && flavor != Flavor::Hevc) return true;
        Track& t = list[0];
        const uint64_t ticks = uint64_t(info.ticks) * (flavor == Flavor::Avc ? 2 : 1);
        const bool stated = ticks && ticks < 0x7FFFFFFF && info.timeScale / ticks < 1000 && info.timeScale >= ticks;
        t.timescale = stated ? info.timeScale : 25;
        const int64_t step = stated ? int64_t(ticks) : 1;
        int64_t late = 0;
        std::vector<int64_t> rank(t.samples.size(), 0);
        for (size_t i = 0; i < t.order.size(); ++i) rank[t.order[i]] = int64_t(i);
        for (size_t i = 0; i < rank.size(); ++i) late = std::max(late, int64_t(i) - rank[i]);
        for (size_t i = 0; i < rank.size(); ++i) {
            t.samples[i].pts = rank[i] * step;
            t.samples[i].dts = (int64_t(i) - late) * step;
            t.samples[i].duration = uint32_t(step);
        }
        t.mediaStart = t.delay = 0;
        return true;
    }

    bool gather(uint32_t id, uint64_t offset, const Where& where) override {
        const auto found = shared->runs.find(id);
        if (found == shared->runs.end()) return false;
        const std::vector<Run>& pieces = found->second;
        auto piece = std::upper_bound(pieces.begin(), pieces.end(), offset, [](uint64_t at, const Run& run) { return at < run.at; });
        if (piece == pieces.begin()) return false;
        --piece;
        size_t got = 0;
        for (; got < where.raw && piece != pieces.end(); ++piece) {
            const uint64_t inside = offset + got - piece->at;
            if (inside >= piece->size) return false;
            const size_t take = size_t(std::min<uint64_t>(piece->size - inside, where.raw - got));
            if (!source.read(piece->file + inside, scratch.data() + got, take)) return false;
            got += take;
        }
        return got == where.raw;
    }

    void walk() {
        static const uint8_t start[3] = {0, 0, 1};
        std::vector<std::unique_ptr<Stream>> streams;
        Clocks clocks;
        uint64_t at = 0;
        const uint64_t size = source.size();
        while (at + 6 <= size) {
            const uint8_t* p = source.view(at, 6);
            if (!p) break;
            if (p[0] || p[1] || p[2] != 1 || p[3] < 0xB9) {
                at = source.find(at + 1, size, start, 3);
                continue;
            }
            const int code = p[3];
            if (code == 0xB9) {
                at += 4;
                continue;
            }
            if (code == 0xBA) {
                if ((p[4] >> 6) == 1) {
                    p = source.view(at, 14);
                    if (!p) break;
                    at += 14 + (p[13] & 7);
                } else {
                    at += (p[4] >> 4) == 2 ? 12 : 4;
                }
                continue;
            }
            uint64_t length = be16(p + 4);
            uint64_t end = at + 6 + length;
            if (!length && code >= 0xE0 && code <= 0xEF) {
                end = at + 6;
                for (;;) {
                    end = source.find(end, size, start, 3);
                    p = source.view(end, 4);
                    if (!p || p[3] >= 0xB9) break;
                    end += 3;
                }
                if (!p) end = size;
            }
            end = std::min(end, size);
            if (code == 0xBC) map(at + 6, end);
            else if (code == 0xBD || code == 0xFD || (code >= 0xC0 && code <= 0xEF)) packet(code, at + 6, end, streams, clocks);
            at = end;
        }
        for (auto& stream : streams) {
            stream->finish();
            settle(*stream, clocks.early ? kClockMask + 1 : 0);
        }
    }

    void map(uint64_t at, uint64_t end) {
        const uint8_t* p = source.view(at, size_t(std::min<uint64_t>(end - at, 1024)));
        if (!p) return;
        View v{p, size_t(std::min<uint64_t>(end - at, 1024))};
        v.skip(2);
        v.skip(v.u16());
        View table = v.sub(v.u16());
        while (table.left() >= 4) {
            const uint8_t type = table.u8(), id = table.u8();
            table.skip(table.u16());
            if (table.ok) kinds[id] = type;
        }
    }

    static bool pictureFlavor(const uint8_t* p, size_t n, Flavor& flavor) {
        for (size_t i = 0; i + 4 <= n; ++i) {
            if (p[i] || p[i + 1] || p[i + 2] != 1) continue;
            const int code = p[i + 3];
            if (code == 0xB3) flavor = Flavor::Mpeg;
            else if (code == 0x67 || code == 0x27 || code == 0x47 || code == 0x09) flavor = Flavor::Avc;
            else if (code == 0x40 || code == 0x42 || code == 0x46) flavor = Flavor::Hevc;
            else continue;
            return true;
        }
        return false;
    }

    void packet(int code, uint64_t at, uint64_t end, std::vector<std::unique_ptr<Stream>>& streams, Clocks& clocks) {
        uint8_t h[280] = {};
        const size_t seen = size_t(std::min<uint64_t>(end - at, sizeof h));
        const uint8_t* bytes = source.view(at, seen);
        if (!bytes || seen < 4) return;
        memcpy(h, bytes, seen);
        size_t from = 0;
        bool timed = false;
        int64_t pts = 0, dts = 0;
        if ((h[0] & 0xC0) == 0x80) {
            if ((h[0] & 0x30) == 0x10 || (h[0] & 0x30) == 0x30) return;
            const int flags = h[1] >> 6;
            from = 3 + size_t(h[2]);
            if ((flags & 2) && h[2] >= 5) {
                timed = true;
                pts = stampAt(h + 3);
                dts = flags == 3 && h[2] >= 10 ? stampAt(h + 8) : pts;
            }
        } else {
            while (from < 16 && h[from] == 0xFF) ++from;
            if ((h[from] & 0xC0) == 0x40) from += 2;
            if ((h[from] & 0xE0) == 0x20) {
                timed = true;
                pts = dts = stampAt(h + from);
                from += 5;
                if ((h[from - 5] & 0x10)) {
                    dts = stampAt(h + from);
                    from += 5;
                }
            } else if (h[from] == 0x0F) {
                ++from;
            } else {
                return;
            }
        }
        if (from + 4 > seen) return;
        uint32_t id = uint32_t(code);
        Flavor flavor = Flavor::MpegAudio;
        const uint8_t* disc = nullptr;
        if (code == 0xBD) {
            const int sub = h[from];
            if (sub == 0x0B && h[from + 1] == 0x77) {
                id = 0xBD80;
                flavor = Flavor::Dolby;
            } else {
                id = 0xBD00 | uint32_t(sub);
                if ((sub >= 0x80 && sub <= 0x87) || (sub >= 0xC0 && sub <= 0xCF)) flavor = Flavor::Dolby;
                else if ((sub >= 0x88 && sub <= 0x8F) || (sub >= 0x98 && sub <= 0x9F)) flavor = Flavor::Dts;
                else if (sub >= 0xA0 && sub <= 0xAF) flavor = Flavor::DvdPcm;
                else if (sub >= 0xB0 && sub <= 0xBF) flavor = Flavor::TrueHd;
                else return;
                disc = h + from;
                from += flavor == Flavor::DvdPcm ? 7 : flavor == Flavor::TrueHd ? 5 : 4;
                if (from > seen || (flavor == Flavor::DvdPcm && disc[6] != 0x80)) return;
            }
        } else if (code == 0xFD) {
            return;
        }
        Stream* stream = nullptr;
        for (auto& each : streams) if (each->track.id == id) stream = each.get();
        if (!stream) {
            if (streams.size() >= 64) return;
            const auto kind = kinds.find(uint8_t(code));
            const int type = kind == kinds.end() ? 0 : kind->second;
            if (code >= 0xE0) {
                if (type == 0x1B) flavor = Flavor::Avc;
                else if (type == 0x24) flavor = Flavor::Hevc;
                else if (!pictureFlavor(h + from, seen - from, flavor)) return;
            } else if (code >= 0xC0 && type == 0x0F) {
                flavor = Flavor::Adts;
            }
            stream = add(streams, flavor, 0);
            stream->joined = true;
            stream->track.id = id;
        }
        if (stream->flavor == Flavor::DvdPcm && disc) memcpy(stream->disc, disc, 7);
        if (timed) stamp(*stream, pts, dts, streams, clocks);
        at += from;
        if (at >= end) return;
        shared->runs[id].push_back({stream->position, at, uint32_t(end - at)});
        while (at < end) {
            const size_t count = size_t(std::min<uint64_t>(end - at, 1 << 16));
            const uint8_t* data = source.view(at, count);
            if (!data) return;
            stream->feed(data, count, stream->position, 0, true);
            at += count;
        }
    }
};

}

std::unique_ptr<Reader> openProgramStream(const std::string& path, std::string* error) {
    auto reader = std::make_unique<PsReader>();
    if (!reader->open(path, error)) return nullptr;
    return reader;
}

std::unique_ptr<Reader> openPlainVideo(const std::string& path) {
    auto reader = std::make_unique<PsReader>();
    if (!reader->plain(path)) return nullptr;
    return reader;
}

std::unique_ptr<Reader> openTransportStream(const std::string& path, std::string* error) {
    auto reader = std::make_unique<TsReader>();
    if (!reader->open(path, error)) return nullptr;
    return reader;
}

}

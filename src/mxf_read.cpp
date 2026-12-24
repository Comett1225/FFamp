#include "nal.h"
#include "read_common.h"
#include "readers.h"
#include <algorithm>
#include <cstring>

namespace absent {

namespace {

const uint8_t kIntra100At1080p[] = {
    0x00, 0x00, 0x00, 0x01, 0x67, 0x7a, 0x10, 0x29, 0xb6, 0xd4, 0x20, 0x22, 0x33, 0x19, 0xc6, 0x63, 0x23, 0x21, 0x01, 0x11,
    0x98, 0xce, 0x33, 0x19, 0x18, 0x21, 0x02, 0x56, 0xb9, 0x3d, 0x7d, 0x7e, 0x4f, 0xe3, 0x3f, 0x11, 0xf1, 0x9e, 0x08, 0xb8,
    0x8c, 0x54, 0x43, 0xc0, 0x78, 0x02, 0x27, 0xe2, 0x70, 0x1e, 0x30, 0x10, 0x10, 0x14, 0x00, 0x00, 0x03, 0x00, 0x04, 0x00,
    0x00, 0x03, 0x00, 0xca, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x68, 0xce, 0x33, 0x48,
    0xd0,
};

const uint8_t kIntra100At1080i[] = {
    0x00, 0x00, 0x00, 0x01, 0x67, 0x7a, 0x10, 0x29, 0xb6, 0xd4, 0x20, 0x22, 0x33, 0x19, 0xc6, 0x63, 0x23, 0x21, 0x01, 0x11,
    0x98, 0xce, 0x33, 0x19, 0x18, 0x21, 0x03, 0x3a, 0x46, 0x65, 0x6a, 0x65, 0x24, 0xad, 0xe9, 0x12, 0x32, 0x14, 0x1a, 0x26,
    0x34, 0xad, 0xa4, 0x41, 0x82, 0x23, 0x01, 0x50, 0x2b, 0x1a, 0x24, 0x69, 0x48, 0x30, 0x40, 0x2e, 0x11, 0x12, 0x08, 0xc6,
    0x8c, 0x04, 0x41, 0x28, 0x4c, 0x34, 0xf0, 0x1e, 0x01, 0x13, 0xf2, 0xe0, 0x3c, 0x60, 0x20, 0x20, 0x28, 0x00, 0x00, 0x03,
    0x00, 0x08, 0x00, 0x00, 0x03, 0x01, 0x94, 0x20, 0x00, 0x00, 0x00, 0x01, 0x68, 0xce, 0x33, 0x48, 0xd0,
};

const uint8_t kIntra50At1080p[] = {
    0x00, 0x00, 0x00, 0x01, 0x67, 0x6e, 0x10, 0x28, 0xa6, 0xd4, 0x20, 0x32, 0x33, 0x0c, 0x71, 0x18, 0x88, 0x62, 0x10, 0x19,
    0x19, 0x86, 0x38, 0x8c, 0x44, 0x30, 0x21, 0x02, 0x56, 0x4e, 0x6f, 0x37, 0xcd, 0xf9, 0xbf, 0x81, 0x6b, 0xf3, 0x7c, 0xde,
    0x6e, 0x6c, 0xd3, 0x3c, 0x05, 0xa0, 0x22, 0x7e, 0x5f, 0xfc, 0x00, 0x0c, 0x00, 0x13, 0x8c, 0x04, 0x04, 0x05, 0x00, 0x00,
    0x03, 0x00, 0x01, 0x00, 0x00, 0x03, 0x00, 0x32, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x68, 0xee, 0x31, 0x12,
    0x11,
};

const uint8_t kIntra50At1080i[] = {
    0x00, 0x00, 0x00, 0x01, 0x67, 0x6e, 0x10, 0x28, 0xa6, 0xd4, 0x20, 0x32, 0x33, 0x0c, 0x71, 0x18, 0x88, 0x62, 0x10, 0x19,
    0x19, 0x86, 0x38, 0x8c, 0x44, 0x30, 0x21, 0x02, 0x56, 0x4e, 0x6e, 0x61, 0x87, 0x3e, 0x73, 0x4d, 0x98, 0x0c, 0x03, 0x06,
    0x9c, 0x0b, 0x73, 0xe6, 0xc0, 0xb5, 0x18, 0x63, 0x0d, 0x39, 0xe0, 0x5b, 0x02, 0xd4, 0xc6, 0x19, 0x1a, 0x79, 0x8c, 0x32,
    0x34, 0x24, 0xf0, 0x16, 0x81, 0x13, 0xf7, 0xff, 0x80, 0x02, 0x00, 0x01, 0xf1, 0x80, 0x80, 0x80, 0xa0, 0x00, 0x00, 0x03,
    0x00, 0x20, 0x00, 0x00, 0x06, 0x50, 0x80, 0x00, 0x00, 0x00, 0x00, 0x01, 0x68, 0xee, 0x31, 0x12, 0x11,
};

const uint8_t kIntra100At720p[] = {
    0x00, 0x00, 0x00, 0x01, 0x67, 0x7a, 0x10, 0x29, 0xb6, 0xd4, 0x20, 0x2a, 0x33, 0x1d, 0xc7, 0x62, 0xa1, 0x08, 0x40, 0x54,
    0x66, 0x3b, 0x8e, 0xc5, 0x42, 0x02, 0x10, 0x25, 0x64, 0x2c, 0x89, 0xe8, 0x85, 0xe4, 0x21, 0x4b, 0x90, 0x83, 0x06, 0x95,
    0xd1, 0x06, 0x46, 0x97, 0x20, 0xc8, 0xd7, 0x43, 0x08, 0x11, 0xc2, 0x1e, 0x4c, 0x91, 0x0f, 0x01, 0x40, 0x16, 0xec, 0x07,
    0x8c, 0x04, 0x04, 0x05, 0x00, 0x00, 0x03, 0x00, 0x01, 0x00, 0x00, 0x03, 0x00, 0x64, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x01, 0x68, 0xce, 0x31, 0x12, 0x11,
};

const uint8_t kIntra50At720p[] = {
    0x00, 0x00, 0x00, 0x01, 0x67, 0x6e, 0x10, 0x20, 0xa6, 0xd4, 0x20, 0x32, 0x33, 0x0c, 0x71, 0x18, 0x88, 0x62, 0x10, 0x19,
    0x19, 0x86, 0x38, 0x8c, 0x44, 0x30, 0x21, 0x02, 0x56, 0x4e, 0x6f, 0x37, 0xcd, 0xf9, 0xbf, 0x81, 0x6b, 0xf3, 0x7c, 0xde,
    0x6e, 0x6c, 0xd3, 0x3c, 0x0f, 0x01, 0x6e, 0xff, 0xc0, 0x00, 0xc0, 0x01, 0x38, 0xc0, 0x40, 0x40, 0x50, 0x00, 0x00, 0x03,
    0x00, 0x10, 0x00, 0x00, 0x06, 0x48, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x68, 0xee, 0x31, 0x12,
    0x11,
};

const uint8_t kLabel[4] = {0x06, 0x0E, 0x2B, 0x34};

struct Label {
    uint8_t b[16] = {};
    bool holds(int from, std::initializer_list<uint8_t> want) const {
        for (uint8_t v : want)
            if (b[from++] != v) return false;
        return true;
    }
};

struct Descriptor {
    uint32_t track = 0;
    int width = 0;
    int height = 0;
    int shownWidth = 0;
    int shownHeight = 0;
    int layout = 0;
    uint32_t rate = 0;
    uint32_t rateBase = 1;
    uint32_t editRate = 0;
    uint32_t editBase = 1;
    int channels = 0;
    int bits = 0;
    int block = 0;
    bool sound = false;
    Label coding;
    int primaries = 0;
    int transfer = 0;
    int matrix = 0;
};

struct Line {
    uint32_t id = 0;
    uint32_t number = 0;
    uint32_t rate = 0;
    uint32_t base = 1;
};

struct Entry {
    int temporal = 0;
    int flags = 0;
    uint64_t offset = 0;
};

struct Segment {
    uint32_t body = 0;
    uint32_t unit = 0;
    int64_t start = 0;
    int64_t count = 0;
    std::vector<Entry> entries;
};

struct Piece {
    uint64_t at = 0;
    uint64_t size = 0;
    int type = 0;
};

struct Essence {
    uint32_t number = 0;
    uint32_t body = 0;
    uint32_t codec = 0;
    bool picture = false;
    bool subframes = false;
    std::vector<uint8_t> head;
    std::vector<Piece> pieces;
};

uint32_t pictureCodec(const std::vector<uint8_t>& h) {
    if (h.size() < 32) return 0;
    const uint32_t first = be32(h.data());
    if ((first >> 8) == 1 || first == 1) {
        const size_t at = (first >> 8) == 1 ? 3 : 4;
        const int b = h[at];
        if (at == 3 && (b == 0xB3 || b == 0xB8 || b == 0)) return fourcc("mp2v");
        if (b == 0xB3) return fourcc("mp2v");
        return (b == 0x40 || b == 0x42 || b == 0x46) && h[at + 1] == 1 ? fourcc("hvc1") : fourcc("avc1");
    }
    if ((first & 0xFFFFFF00u) == 0x00000200u && h[4] <= 3) return fourcc("AVdn");
    if (be32(h.data() + 4) == fourcc("icpf")) return (h[20] >> 6) == 3 ? fourcc("ap4h") : fourcc("apcn");
    if (first == 0xFF4FFF51u || be32(h.data() + 4) == fourcc("jP  ")) return fourcc("mjp2");
    if (h[0] == 0x1F && h[1] == 7) return fourcc("dvc ");
    return 0;
}

uint32_t tapeCodec(uint64_t size, int height) {
    switch (size) {
    case 120000: return fourcc("dvc ");
    case 144000: return fourcc("dvcp");
    case 240000: return height == 720 ? fourcc("dvhp") : fourcc("dv5n");
    case 288000: return height == 720 ? fourcc("dvhq") : fourcc("dv5p");
    case 480000: return fourcc("dvh6");
    case 576000: return fourcc("dvh5");
    default: return 0;
    }
}

class MxfReader : public FileReader {
public:
    bool open(const std::string& path, std::string* error) {
        auto fail = [&](const char* text) {
            if (error) *error = text;
            return false;
        };
        name = "mxf";
        if (!source.open(path)) return fail("cannot open file");
        walk();
        std::stable_sort(segments.begin(), segments.end(), [](const Segment& a, const Segment& b) { return a.start < b.start; });
        for (Essence& e : essences) {
            Track track;
            Way way;
            if (e.picture ? picture(e, track, way) : sound(e, track, way)) {
                track.id = uint32_t(list.size() + 1);
                indexTrack(track);
                list.push_back(std::move(track));
                ways.push_back(way);
            }
        }
        if (list.empty()) return fail(essences.empty() ? "the MXF file holds no picture or sound" : "no picture or sound of this MXF file can be read");
        return true;
    }

    bool read(const Track& track, uint32_t index, uint8_t* out) override {
        if (!track.id || track.id > list.size() || index >= list[track.id - 1].samples.size()) return false;
        const Track& mine = list[track.id - 1];
        const Way& way = ways[track.id - 1];
        const Sample& s = mine.samples[index];
        if (way.subframes) {
            const uint32_t step = uint32_t(mine.channels * mine.bits / 8), frames = s.size / step;
            scratch.resize(size_t(frames) * 32);
            if (!source.read(s.offset, scratch.data(), scratch.size())) return false;
            for (uint32_t i = 0; i < frames; ++i) {
                for (int c = 0; c < mine.channels; ++c) {
                    const uint32_t word = le32(scratch.data() + size_t(i) * 32 + size_t(c) * 4) >> (mine.bits == 24 ? 4 : 12);
                    *out++ = uint8_t(word);
                    *out++ = uint8_t(word >> 8);
                    if (mine.bits == 24) *out++ = uint8_t(word >> 16);
                }
            }
            return true;
        }
        if (!way.slack) return source.read(s.offset, out, s.size);
        scratch.resize(s.size - way.slack);
        if (!source.read(s.offset, scratch.data(), scratch.size())) return false;
        const bool hevc = mine.codec == fourcc("hvc1");
        size_t total = 0;
        bool fits = true;
        annexNals(scratch.data(), scratch.size(), [&](const uint8_t* nal, size_t size) {
            const int type = hevc ? nal[0] >> 1 & 63 : nal[0] & 31;
            if (!fits || (hevc ? type == 35 || type == 38 : type == 9 || type == 12)) return;
            if (size + 10 > s.size - total) {
                fits = false;
                return;
            }
            put32(out + total, uint32_t(size));
            memcpy(out + total + 4, nal, size);
            total += size + 4;
        });
        if (!fits || !total) return false;
        const uint32_t rest = uint32_t(s.size - total - 4);
        put32(out + total, rest);
        memset(out + total + 4, 0xFF, rest);
        out[total + 4] = hevc ? 76 : 12;
        if (hevc) out[total + 5] = 1;
        out[s.size - 1] = 0x80;
        return true;
    }

private:
    struct Way {
        bool subframes = false;
        uint32_t slack = 0;
    };

    std::vector<Descriptor> descriptors;
    std::vector<Line> lines;
    std::vector<Segment> segments;
    std::vector<Essence> essences;
    std::vector<Way> ways;
    std::vector<uint8_t> scratch;

    static void put32(uint8_t* p, uint32_t v) {
        p[0] = uint8_t(v >> 24);
        p[1] = uint8_t(v >> 16);
        p[2] = uint8_t(v >> 8);
        p[3] = uint8_t(v);
    }

    void walk() {
        const uint64_t size = source.size();
        uint64_t at = 0;
        uint32_t body = 0;
        while (at + 17 <= size) {
            uint8_t h[32] = {};
            const size_t have = size_t(std::min<uint64_t>(sizeof h, size - at));
            if (!source.read(at, h, have)) return;
            if (memcmp(h, kLabel, 4) != 0) {
                at = source.find(at + 1, size, kLabel, 4);
                continue;
            }
            uint64_t length = h[16];
            size_t lead = 17;
            if (length & 0x80) {
                const size_t count = size_t(length & 0x7F);
                if (count > 8 || lead + count > have) {
                    at += 4;
                    continue;
                }
                length = 0;
                for (size_t i = 0; i < count; ++i) length = length << 8 | h[lead + i];
                lead += count;
            }
            const uint64_t value = at + lead;
            const bool whole = length <= size - value;
            Label key;
            memcpy(key.b, h, 16);
            if (key.holds(4, {0x01, 0x02}) && (key.holds(8, {0x0D, 0x01, 0x03, 0x01}) || key.holds(8, {0x0E, 0x04, 0x03, 0x01}) || key.holds(8, {0x0E, 0x0F, 0x03, 0x01}))) {
                element(key, value, whole ? length : size - value, whole, body);
            } else if (whole && key.holds(4, {0x02}) && key.holds(8, {0x0D, 0x01, 0x02, 0x01, 0x01}) && key.b[13] >= 2 && key.b[13] <= 4) {
                const uint8_t* p = length >= 88 ? source.view(value, 88) : nullptr;
                if (p) body = be32(p + 60);
            } else if (whole && key.holds(4, {0x02, 0x53}) && length <= (16u << 20)) {
                if (key.holds(8, {0x0D, 0x01, 0x01, 0x01, 0x01, 0x01})) metadata(key.b[14], value, length);
                else if (key.holds(8, {0x0D, 0x01, 0x02, 0x01, 0x01, 0x10})) segment(value, length);
            }
            if (!whole) return;
            at = value + length;
        }
    }

    void element(const Label& key, uint64_t at, uint64_t length, bool whole, uint32_t body) {
        const int item = key.b[12];
        const bool picture = item == 0x05 || item == 0x15 || item == 0x18, sound = item == 0x06 || item == 0x16;
        if ((!picture && !sound) || !length) return;
        const uint32_t number = be32(key.b + 12);
        Essence* e = nullptr;
        for (Essence& each : essences)
            if (each.number == number && each.body == body) e = &each;
        if (!e) {
            if (essences.size() >= 256) return;
            essences.push_back({});
            e = &essences.back();
            e->number = number;
            e->body = body;
            e->picture = picture;
            e->subframes = item == 0x06 && key.b[14] == 0x10;
        } else if (!whole) {
            return;
        }
        if (picture && e->head.empty()) {
            e->head.resize(size_t(std::min<uint64_t>(512, length)));
            if (!source.read(at, e->head.data(), e->head.size())) return;
            e->codec = pictureCodec(e->head);
        }
        e->pieces.push_back({at, length, pictureType(e->codec, at, length)});
    }

    int pictureType(uint32_t codec, uint64_t at, uint64_t length) {
        const bool mpeg = codec == fourcc("mp2v");
        if (!mpeg && codec != fourcc("avc1")) return 0;
        uint8_t head[512];
        const size_t have = size_t(std::min<uint64_t>(sizeof head, length));
        if (!source.read(at, head, have)) return 0;
        for (size_t i = 0; i + 6 <= have; ++i) {
            if (head[i] || head[i + 1] || head[i + 2] != 1) continue;
            if (mpeg && head[i + 3] == 0) return head[i + 5] >> 3 & 7;
            const int nal = head[i + 3] & 31;
            if (!mpeg && (nal == 5 || nal == 7)) return 1;
        }
        return 0;
    }

    void metadata(int kind, uint64_t at, uint64_t length) {
        std::vector<uint8_t> bytes;
        if (!source.load(at, length, bytes, 16u << 20)) return;
        const bool line = kind == 0x3B, described = (kind >= 0x25 && kind <= 0x2F && kind != 0x2D) || (kind >= 0x42 && kind <= 0x5F && kind != 0x44);
        if (!line && !described) return;
        Line l;
        Descriptor d;
        View v{bytes.data(), bytes.size()};
        while (v.left() >= 4) {
            const int tag = v.u16();
            View b = v.sub(v.u16());
            if (!v.ok) break;
            auto label = [&] {
                Label u;
                if (b.n >= 16) memcpy(u.b, b.p, 16);
                return u;
            };
            if (line) {
                if (tag == 0x4801) l.id = b.u32();
                else if (tag == 0x4804) l.number = b.u32();
                else if (tag == 0x4B01) {
                    l.rate = b.u32();
                    l.base = b.u32();
                }
                continue;
            }
            switch (tag) {
            case 0x3006: d.track = b.u32(); break;
            case 0x3001:
                d.editRate = b.u32();
                d.editBase = b.u32();
                break;
            case 0x3201: d.coding = label(); break;
            case 0x3203: d.width = int(b.u32() & 0xFFFF); break;
            case 0x3202: d.height = int(b.u32() & 0xFFFF); break;
            case 0x3209: d.shownWidth = int(b.u32() & 0xFFFF); break;
            case 0x3208: d.shownHeight = int(b.u32() & 0xFFFF); break;
            case 0x320C: d.layout = b.u8(); break;
            case 0x3210: d.transfer = label().b[13]; break;
            case 0x3219: d.primaries = label().b[13]; break;
            case 0x321A: d.matrix = label().b[13]; break;
            case 0x3D03:
                d.rate = b.u32();
                d.rateBase = b.u32();
                d.sound = true;
                break;
            case 0x3D06: d.coding = label(); break;
            case 0x3D07: d.channels = int(b.u32() & 0xFFFF); break;
            case 0x3D01: d.bits = int(b.u32() & 0xFFFF); break;
            case 0x3D0A: d.block = b.u16(); break;
            default: break;
            }
        }
        if (line && l.number) lines.push_back(l);
        else if (described && (d.sound || d.width)) descriptors.push_back(d);
    }

    void segment(uint64_t at, uint64_t length) {
        std::vector<uint8_t> bytes;
        if (!source.load(at, length, bytes, 16u << 20)) return;
        Segment s;
        View v{bytes.data(), bytes.size()};
        while (v.left() >= 4) {
            const int tag = v.u16();
            const size_t size = v.u16();
            View b = v.sub(tag == 0x3F0A && size > v.left() ? v.left() : size);
            if (!v.ok) break;
            if (tag == 0x3F05) s.unit = b.u32();
            else if (tag == 0x3F07) s.body = b.u32();
            else if (tag == 0x3F0C) s.start = int64_t(b.u64());
            else if (tag == 0x3F0D) s.count = int64_t(b.u64());
            else if (tag == 0x3F0A) {
                const uint32_t count = b.u32(), step = b.u32();
                if (step < 11) continue;
                for (uint32_t i = 0; i < count && b.left() >= step; ++i) {
                    View e = b.sub(step);
                    Entry entry;
                    entry.temporal = int8_t(e.u8());
                    e.u8();
                    entry.flags = e.u8();
                    entry.offset = e.u64();
                    s.entries.push_back(entry);
                }
            }
        }
        for (const Segment& old : segments)
            if (old.body == s.body && old.start == s.start && old.entries.size() >= s.entries.size() && old.count >= s.count) return;
        segments.erase(std::remove_if(segments.begin(), segments.end(), [&](const Segment& old) { return old.body == s.body && old.start == s.start; }), segments.end());
        segments.push_back(std::move(s));
    }

    const Descriptor* describe(const Essence& e, Line& line) const {
        for (const Line& l : lines)
            if (l.number == e.number) line = l;
        const Descriptor* only = nullptr;
        for (const Descriptor& d : descriptors) {
            if (d.sound == e.picture) continue;
            if (line.id && d.track == line.id) only = &d;
            else if (!only || only->track != line.id || !line.id) only = &d;
        }
        if ((!line.rate || !line.base) && only) {
            line.rate = only->editRate;
            line.base = only->editBase;
        }
        if (!line.rate || !line.base) {
            line.rate = 25;
            line.base = 1;
        }
        return only;
    }

    std::vector<Entry> entriesOf(uint32_t body) const {
        std::vector<Entry> all;
        for (const Segment& s : segments)
            if ((s.body == body || !s.body || !body) && s.start == int64_t(all.size())) all.insert(all.end(), s.entries.begin(), s.entries.end());
        return all;
    }

    void unwrapClip(Essence& e, const std::vector<Entry>& entries) {
        if (e.pieces.size() != 1) return;
        const Piece clip = e.pieces[0];
        uint64_t unit = 0;
        for (const Segment& s : segments)
            if (s.unit && (s.body == e.body || !s.body || !e.body)) unit = s.unit;
        if (unit >= 32 && clip.size / 2 >= unit && clip.size / unit < (1u << 22)) {
            e.pieces.clear();
            for (uint64_t at = 0; at + unit <= clip.size; at += unit) e.pieces.push_back({clip.at + at, unit, pictureType(e.codec, clip.at + at, unit)});
        } else if (entries.size() > 1) {
            e.pieces.clear();
            for (size_t i = 0; i < entries.size(); ++i) {
                const uint64_t from = entries[i].offset, to = i + 1 < entries.size() ? entries[i + 1].offset : clip.size;
                if (to <= from || to > clip.size) break;
                e.pieces.push_back({clip.at + from, to - from, pictureType(e.codec, clip.at + from, to - from)});
            }
        }
    }

    static void headerOf(const std::vector<uint8_t>& h, Track& t) {
        for (size_t i = 0; i + 12 <= h.size(); ++i) {
            if (h[i] || h[i + 1] || h[i + 2] != 1) continue;
            const uint8_t* p = h.data() + i + 4;
            if (h[i + 3] == 0xB3) {
                t.width = p[0] << 4 | p[1] >> 4;
                t.height = (p[1] & 15) << 8 | p[2];
                t.codec = fourcc("mp1v");
            } else if (h[i + 3] == 0xB5 && p[0] >> 4 == 1) {
                t.codec = fourcc("mp2v");
                t.interlaced = !(p[1] & 8);
                t.width |= ((p[1] & 1) << 1 | p[2] >> 7) << 12;
                t.height |= (p[2] >> 5 & 3) << 12;
            } else if (h[i + 3] == 0xB5 && p[0] >> 4 == 2 && (p[0] & 1)) {
                t.color.known = true;
                t.color.primaries = p[1];
                t.color.transfer = p[2];
                t.color.matrix = p[3];
            }
        }
    }

    static bool intraSets(const Track& t, NalList& sps, NalList& pps) {
        const uint8_t* p = nullptr;
        size_t n = 0;
        auto pick = [&](const uint8_t* table, size_t size) {
            p = table;
            n = size;
        };
        if (t.width == 1920) t.interlaced ? pick(kIntra100At1080i, sizeof kIntra100At1080i) : pick(kIntra100At1080p, sizeof kIntra100At1080p);
        else if (t.width == 1440) t.interlaced ? pick(kIntra50At1080i, sizeof kIntra50At1080i) : pick(kIntra50At1080p, sizeof kIntra50At1080p);
        else if (t.width == 1280) pick(kIntra100At720p, sizeof kIntra100At720p);
        else if (t.width == 960) pick(kIntra50At720p, sizeof kIntra50At720p);
        if (!p) return false;
        annexNals(p, n, [&](const uint8_t* nal, size_t size) { ((nal[0] & 31) == 7 ? sps : pps).emplace_back(nal, nal + size); });
        return true;
    }

    bool parameterSets(const Essence& e, Track& t, Way& way, VideoInfo& info) {
        std::vector<uint8_t> first;
        if (!source.load(e.pieces[0].at, e.pieces[0].size, first, 256u << 20)) return false;
        const bool hevc = t.codec == fourcc("hvc1");
        NalList vps, sps, pps;
        uint32_t count = 0;
        annexNals(first.data(), first.size(), [&](const uint8_t* nal, size_t size) {
            const int type = hevc ? nal[0] >> 1 & 63 : nal[0] & 31;
            ++count;
            NalList* to = hevc ? (type == 32 ? &vps : type == 33 ? &sps : type == 34 ? &pps : nullptr) : type == 7 ? &sps : type == 8 ? &pps : nullptr;
            if (to && size > 3) to->emplace_back(nal, nal + size);
        });
        if (!hevc && sps.empty() && !intraSets(t, sps, pps)) return false;
        if (sps.empty() || pps.empty() || (hevc && vps.empty())) return false;
        info = hevc ? parseHevcSps(sps[0].data(), sps[0].size()) : parseAvcSps(sps[0].data(), sps[0].size());
        t.configType = hevc ? fourcc("hvcC") : fourcc("avcC");
        t.config = hevc ? buildHevcConfig(vps, sps, pps) : buildAvcConfig(sps, pps);
        if (!info.valid || t.config.empty()) return false;
        t.width = info.width;
        t.height = info.height;
        t.interlaced = info.interlaced;
        if (info.colorKnown) {
            t.color.known = true;
            t.color.primaries = info.primaries;
            t.color.transfer = info.transfer;
            t.color.matrix = info.matrix;
        }
        t.color.full = info.full;
        way.slack = std::max(64u, count * 4 + 32);
        return true;
    }

    bool counted(const Essence& e, const VideoInfo& info, std::vector<int64_t>& counts, std::vector<bool>& fresh) {
        uint8_t head[4096];
        for (const Piece& piece : e.pieces) {
            const size_t have = size_t(std::min<uint64_t>(sizeof head, piece.size));
            if (!source.read(piece.at, head, have)) return false;
            int64_t count = -1;
            bool first = false;
            annexNals(head, have, [&](const uint8_t* nal, size_t size) {
                const int type = nal[0] & 31;
                if (count >= 0 || (type != 1 && type != 5)) return;
                first = type == 5;
                if (!sliceOrder(nal, size, info, count)) count = -1;
            });
            if (count < 0) return false;
            counts.push_back(count);
            fresh.push_back(first);
        }
        return true;
    }

    bool picture(Essence& e, Track& t, Way& way) {
        Line line;
        const Descriptor* d = describe(e, line);
        const std::vector<Entry> entries = entriesOf(e.body);
        unwrapClip(e, entries);
        t.kind = Kind::Video;
        t.timescale = line.rate;
        t.codec = e.codec;
        bool intra = true;
        VideoInfo info;
        if (d) {
            const int twice = d->layout == 1 || d->layout == 2 || d->layout == 4 ? 2 : 1;
            t.width = d->shownWidth && d->width ? std::min(d->shownWidth, d->width) : std::max(d->shownWidth, d->width);
            t.height = (d->shownHeight ? d->shownHeight : d->height) * twice;
            t.interlaced = d->layout == 1 || d->layout == 3;
            static const uint8_t primaries[12] = {0, 6, 5, 1, 9, 10, 12, 0, 10, 0, 11, 0}, transfers[12] = {0, 4, 1, 7, 1, 12, 8, 17, 11, 14, 16, 18}, matrices[12] = {0, 5, 1, 7, 8, 0, 9};
            const int p = primaries[d->primaries % 12], c = transfers[d->transfer % 12], m = matrices[d->matrix % 12];
            if (d->primaries < 12 && d->transfer < 12 && d->matrix < 12 && c && (p || m)) {
                t.color.known = true;
                t.color.transfer = c;
                t.color.primaries = p ? p : m == 1 ? 1 : 2;
                t.color.matrix = m ? m : p == 9 ? 9 : 1;
            }
            if (t.codec == fourcc("apcn") || t.codec == fourcc("ap4h")) {
                t.width = e.head[16] << 8 | e.head[17];
                t.height = e.head[18] << 8 | e.head[19];
                static const uint32_t kinds[7] = {0, fourcc("apco"), fourcc("apcs"), fourcc("apcn"), fourcc("apch"), fourcc("ap4h"), fourcc("ap4x")};
                if (d->coding.holds(8, {0x04, 0x01, 0x02, 0x02, 0x03, 0x06}) && d->coding.b[14] >= 1 && d->coding.b[14] <= 6) t.codec = kinds[d->coding.b[14]];
            }
        }
        if (t.codec == fourcc("dvc ")) {
            t.codec = tapeCodec(e.pieces.empty() ? 0 : e.pieces[0].size, t.height);
            t.width = t.codec == fourcc("dvh5") ? 1440 : t.codec == fourcc("dvh6") ? 1280 : t.codec == fourcc("dvhp") || t.codec == fourcc("dvhq") ? 960 : 720;
        }
        if (t.codec == fourcc("AVdn")) t.width = e.head[26] << 8 | e.head[27];
        if (!t.codec || e.pieces.empty()) return false;
        if (t.codec == fourcc("mp2v")) {
            headerOf(e.head, t);
            intra = std::all_of(e.pieces.begin(), e.pieces.end(), [](const Piece& p) { return p.type == 1 || p.type == 0; });
        } else if (t.codec == fourcc("avc1") || t.codec == fourcc("hvc1")) {
            if (!parameterSets(e, t, way, info)) return false;
            intra = d && d->coding.holds(8, {0x04, 0x01, 0x02, 0x02, 0x01, 0x32});
        }
        const bool mpeg = t.codec == fourcc("mp2v") || t.codec == fourcc("mp1v"), listed = entries.size() >= e.pieces.size();
        const size_t n = e.pieces.size();
        std::vector<int64_t> shown(n);
        for (size_t i = 0; i < n; ++i) shown[i] = int64_t(i);
        if (!intra && t.codec == fourcc("avc1")) {
            std::vector<int64_t> counts;
            std::vector<bool> fresh;
            if (info.orderType == 0 && info.orderBits <= 16 && counted(e, info, counts, fresh)) {
                const std::vector<uint32_t> order = countedOrder(counts, fresh, info.orderBits);
                for (size_t i = 0; i < n; ++i) shown[order[i]] = int64_t(i);
            }
        } else if (!intra && mpeg && e.pieces[0].type) {
            int64_t next = 0;
            size_t held = n;
            for (size_t i = 0; i < n; ++i) {
                if (e.pieces[i].type == 3) {
                    shown[i] = next++;
                    continue;
                }
                if (held < n) shown[held] = next++;
                held = i;
            }
            if (held < n) shown[held] = next++;
        } else if (!intra && listed) {
            std::vector<int64_t> placed(n, -1);
            for (size_t i = 0; i < n; ++i) {
                const int64_t to = int64_t(i) + entries[i].temporal;
                if (to >= 0 && to < int64_t(n)) placed[size_t(to)] = int64_t(i);
            }
            if (std::none_of(placed.begin(), placed.end(), [](int64_t v) { return v < 0; })) shown = placed;
        }
        int64_t late = 0;
        for (size_t i = 0; i < n; ++i) late = std::max(late, int64_t(i) - shown[i]);
        for (size_t i = 0; i < n; ++i) {
            const Piece& piece = e.pieces[i];
            if (piece.size + way.slack > 0x7FFFFFFF) return false;
            Sample s;
            s.offset = piece.at;
            s.size = uint32_t(piece.size) + way.slack;
            s.duration = line.base;
            s.pts = shown[i] * int64_t(line.base);
            s.dts = (int64_t(i) - late) * int64_t(line.base);
            s.sync = intra || (mpeg && piece.type ? piece.type == 1 : listed ? (entries[i].flags & 0x80) != 0 : piece.type == 1);
            t.samples.push_back(s);
        }
        if (!t.samples[0].sync) t.samples[0].sync = true;
        return true;
    }

    bool sound(Essence& e, Track& t, Way& way) const {
        Line line;
        const Descriptor* d = describe(e, line);
        if (!d || !d->rate || !d->rateBase || d->channels < 1 || d->channels > 32) return false;
        const Label none;
        if (memcmp(d->coding.b, none.b, 16) != 0 && !d->coding.holds(8, {0x04, 0x02, 0x02, 0x01})) return false;
        const int bytes = d->block && d->block % d->channels == 0 && !e.subframes ? d->block / d->channels : (d->bits + 7) / 8;
        if (bytes < 2 || bytes > 4 || (e.subframes && (bytes > 3 || d->channels > 8))) return false;
        t.kind = Kind::Audio;
        t.codec = fourcc("lpcm");
        t.sampleRate = int((d->rate + d->rateBase / 2) / d->rateBase);
        if (t.sampleRate < 1000 || t.sampleRate > 768000) return false;
        t.timescale = uint32_t(t.sampleRate);
        t.channels = d->channels;
        t.bits = bytes * 8;
        way.subframes = e.subframes;
        const uint32_t step = uint32_t(bytes * d->channels), stored = e.subframes ? 32 : step;
        int64_t clock = 0;
        for (const Piece& piece : e.pieces) {
            const uint64_t lead = e.subframes ? 4 : 0;
            if (piece.size <= lead) continue;
            uint64_t left = (piece.size - lead) / stored, at = piece.at + lead;
            while (left) {
                const uint32_t count = left > 8192 ? 4096 : uint32_t(left);
                Sample s;
                s.offset = at;
                s.size = count * step;
                s.duration = count;
                s.pts = s.dts = clock;
                s.sync = true;
                t.samples.push_back(s);
                clock += count;
                at += uint64_t(count) * stored;
                left -= count;
            }
        }
        return !t.samples.empty();
    }
};

}

std::unique_ptr<Reader> openMxf(const std::string& path, std::string* error) {
    auto reader = std::make_unique<MxfReader>();
    if (!reader->open(path, error)) return nullptr;
    return reader;
}

}

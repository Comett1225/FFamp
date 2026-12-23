#include "own_video.h"
#include "read_common.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>

namespace absent {

namespace {

const uint8_t kSignature[8] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
const size_t kControl = 26;

struct Control {
    int width = 0;
    int height = 0;
    int left = 0;
    int top = 0;
    int num = 0;
    int den = 0;
    int dispose = 0;
    int blend = 0;
};

bool readControl(const uint8_t* p, int width, int height, Control& c) {
    const uint32_t w = be32(p + 4), h = be32(p + 8), x = be32(p + 12), y = be32(p + 16);
    if (!w || !h || w > uint32_t(width) || h > uint32_t(height) || x > uint32_t(width) - w || y > uint32_t(height) - h || p[24] > 2 || p[25] > 1) return false;
    c.width = int(w);
    c.height = int(h);
    c.left = int(x);
    c.top = int(y);
    c.num = be16(p + 20);
    c.den = be16(p + 22);
    if (!c.den) c.den = 100;
    if (!c.num) {
        c.num = 1;
        c.den = 15;
    }
    c.dispose = p[24];
    c.blend = p[25];
    return true;
}

class ApngReader : public FileReader {
public:
    bool open(const std::string& path) {
        name = "apng";
        if (!source.open(path) || source.size() < 8) return false;
        const uint8_t* start = source.view(0, 8);
        if (!start || memcmp(start, kSignature, 8) != 0) return false;
        const uint64_t size = source.size();
        Track t;
        bool moving = false, drawn = false;
        for (uint64_t at = 8; at + 8 <= size;) {
            const uint8_t* p = source.view(at, size_t(std::min<uint64_t>(size - at, 8 + kControl)));
            if (!p) break;
            const uint32_t length = be32(p), kind = be32(p + 4);
            const uint64_t body = at + 8;
            const bool whole = size - body >= length;
            if (kind == fourcc("IHDR") && length >= 13 && whole && !t.width) {
                if (!source.load(at, 25, header, 25)) return false;
                const uint32_t w = be32(header.data() + 8), h = be32(header.data() + 12);
                if (!w || !h || w > 32768 || h > 32768) return false;
                t.width = int(w);
                t.height = int(h);
                t.alpha = header[17] == 4 || header[17] == 6;
            } else if (kind == fourcc("acTL")) {
                moving = true;
            } else if ((kind == fourcc("PLTE") || kind == fourcc("tRNS")) && whole && length <= 768) {
                std::vector<uint8_t> chunk;
                if (!source.load(at, uint64_t(length) + 8, chunk, 1024)) return false;
                shared.insert(shared.end(), chunk.begin(), chunk.end());
                shared.insert(shared.end(), 4, 0);
                if (kind == fourcc("tRNS")) t.alpha = true;
            } else if (kind == fourcc("fcTL") && length == kControl && whole && t.width) {
                Frame f;
                memcpy(f.control, p + 8, kControl);
                if (!readControl(f.control, t.width, t.height, f.c)) break;
                frames.push_back(f);
            } else if (kind == fourcc("IDAT")) {
                if (!moving) return false;
                drawn = true;
                if (!frames.empty()) frames.back().pieces.push_back({body, uint32_t(std::min<uint64_t>(length, size - body))});
            } else if (kind == fourcc("fdAT") && length > 4 && drawn && !frames.empty() && size - body > 4) {
                frames.back().pieces.push_back({body + 4, uint32_t(std::min<uint64_t>(length, size - body)) - 4});
            } else if (kind == fourcc("IEND")) {
                break;
            }
            if (!whole) break;
            at = body + length + 4;
        }
        frames.erase(std::remove_if(frames.begin(), frames.end(), [](const Frame& f) { return f.pieces.empty(); }), frames.end());
        if (!moving || frames.empty()) return false;
        t.id = 1;
        t.kind = Kind::Video;
        t.codec = fourcc("apng");
        t.bits = 8;
        uint64_t common = 1;
        for (const Frame& f : frames) common = std::min<uint64_t>(std::lcm(common, uint64_t(f.c.den)), uint64_t(1) << 40);
        t.timescale = common <= 1000000 ? uint32_t(common) : 1000000;
        double clock = 0;
        int64_t shown = 0;
        for (size_t i = 0; i < frames.size(); ++i) {
            const Frame& f = frames[i];
            uint64_t bytes = kControl + 8 + header.size() + shared.size() + 12;
            for (const auto& piece : f.pieces) bytes += piece.second + 12;
            if (bytes > 0x7FFFFFFF) return false;
            clock += double(f.c.num) / f.c.den;
            const int64_t next = std::max<int64_t>(shown + 1, std::llround(clock * t.timescale));
            Sample s;
            s.offset = i;
            s.size = uint32_t(bytes);
            s.pts = s.dts = shown;
            s.duration = uint32_t(next - shown);
            s.sync = !i || (f.c.width == t.width && f.c.height == t.height && !f.c.blend && f.c.dispose != 2);
            shown = next;
            t.samples.push_back(s);
        }
        indexTrack(t);
        list.push_back(std::move(t));
        return true;
    }

    bool read(const Track& track, uint32_t index, uint8_t* out) override {
        if (index >= frames.size() || track.id != 1) return false;
        const Frame& f = frames[index];
        auto put = [&](const void* from, size_t count) {
            memcpy(out, from, count);
            out += count;
        };
        auto number = [&](uint32_t v) {
            const uint8_t b[4] = {uint8_t(v >> 24), uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v)};
            put(b, 4);
        };
        put(f.control, kControl);
        put(kSignature, 8);
        put(header.data(), 8);
        number(uint32_t(f.c.width));
        number(uint32_t(f.c.height));
        put(header.data() + 16, header.size() - 16);
        put(shared.data(), shared.size());
        for (const auto& piece : f.pieces) {
            number(piece.second);
            put("IDAT", 4);
            if (!source.read(piece.first, out, piece.second)) return false;
            out += piece.second;
            number(0);
        }
        number(0);
        put("IEND", 4);
        number(0);
        return true;
    }

private:
    struct Frame {
        uint8_t control[kControl] = {};
        Control c;
        std::vector<std::pair<uint64_t, uint32_t>> pieces;
    };

    std::vector<uint8_t> header;
    std::vector<uint8_t> shared;
    std::vector<Frame> frames;
};

struct ApngDecoder : SoftDecoder {
    int width = 0;
    int height = 0;
    bool alpha = false;
    bool fresh = true;
    std::unique_ptr<SoftDecoder> still;
    Planes canvas;
    Planes saved;
    Control last;

    const char* name() const override { return "apng"; }
    void reset() override { fresh = true; }

    void wipe(const Control& c) {
        for (int plane = 0; plane < 3 + alpha; ++plane)
            for (int y = c.top; y < c.top + c.height; ++y) memset(canvas.row(plane, y) + c.left, 0, size_t(c.width));
    }

    static uint8_t over255(int v) { return uint8_t((v + 128) * 257 >> 16); }

    void draw(const Picture& p, const Control& c) {
        auto value = [&](const uint8_t* row, int x) { return p.bits > 8 ? int(reinterpret_cast<const uint16_t*>(row)[x] >> (p.bits - 8)) : int(row[x]); };
        for (int y = 0; y < c.height; ++y) {
            uint8_t* to[4] = {};
            const uint8_t* from[3];
            for (int plane = 0; plane < 3 + alpha; ++plane) to[plane] = canvas.row(plane, c.top + y) + c.left;
            for (int plane = 0; plane < 3; ++plane) from[plane] = p.plane[plane] + size_t(y) * p.stride[plane];
            const uint8_t* veil = p.alpha ? p.alpha + size_t(y) * p.alphaStride : nullptr;
            for (int x = 0; x < c.width; ++x) {
                const int a = veil ? veil[x] : 255, b = alpha ? to[3][x] : 255;
                if (!c.blend || a == 255) {
                    for (int plane = 0; plane < 3; ++plane) to[plane][x] = uint8_t(value(from[plane], x));
                    if (alpha) to[3][x] = uint8_t(a);
                    continue;
                }
                if (!a) continue;
                const int sum = a + over255((255 - a) * b);
                for (int plane = 0; plane < 3; ++plane) {
                    const int front = value(from[plane], x), back = to[plane][x];
                    to[plane][x] = b == 255 ? over255(a * front + (255 - a) * back) : uint8_t((255 * a * front + (255 - a) * b * back) / (255 * sum));
                }
                if (alpha) to[3][x] = uint8_t(sum);
            }
        }
    }

    bool decode(const uint8_t* data, size_t size, int64_t stamp, const PictureSink& sink) override {
        Control c;
        if (size <= kControl || !readControl(data, width, height, c)) return false;
        if (fresh) {
            canvas.rgb(width, height, 8, alpha);
            canvas.clear();
            fresh = false;
            last = Control();
        } else if (last.dispose == 1) {
            wipe(last);
        } else if (last.dispose == 2) {
            std::swap(canvas, saved);
        }
        if (c.dispose == 2) saved = canvas;
        last = c;
        bool drawn = false;
        const bool good = still->decode(data + kControl, size - kControl, stamp, [&](const Picture& p) {
            if (p.width != c.width || p.height != c.height) return;
            draw(p, c);
            drawn = true;
        });
        if (!good || !drawn) return false;
        sink(canvas.picture(stamp));
        return true;
    }
};

}

std::unique_ptr<Reader> openApng(const std::string& path) {
    auto reader = std::make_unique<ApngReader>();
    if (!reader->open(path)) return nullptr;
    return reader;
}

std::unique_ptr<SoftDecoder> openApngVideo(const Track& track) {
    auto d = std::make_unique<ApngDecoder>();
    d->width = track.width;
    d->height = track.height;
    d->alpha = track.alpha;
    d->still = openPng(nullptr);
    return d;
}

}

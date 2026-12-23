#include "own_video.h"
#include "parallel.h"
#include "read_common.h"
#include "vlc.h"
#include <atomic>

namespace absent {

namespace {

struct Layout {
    uint8_t code;
    uint8_t bits;
    uint8_t planes;
    uint8_t shiftX;
    uint8_t shiftY;
    bool rgb;
};

const Layout kLayouts[] = {
    {0x65, 8, 3, 0, 0, true}, {0x66, 8, 4, 0, 0, true}, {0x67, 8, 3, 0, 0, false}, {0x68, 8, 3, 1, 0, false}, {0x69, 8, 3, 1, 1, false},
    {0x6A, 8, 4, 0, 0, false}, {0x6B, 8, 1, 0, 0, false}, {0x6C, 10, 3, 1, 0, false}, {0x76, 10, 3, 0, 0, false}, {0x6D, 10, 3, 0, 0, true},
    {0x6E, 10, 4, 0, 0, true}, {0x6F, 12, 3, 0, 0, true}, {0x70, 12, 4, 0, 0, true}, {0x71, 14, 3, 0, 0, true}, {0x72, 14, 4, 0, 0, true},
    {0x73, 10, 1, 0, 0, false}, {0x7B, 10, 3, 1, 1, false},
};

int midPred(int a, int b, int c) { return std::max(std::min(a, b), std::min(std::max(a, b), c)); }

struct MagicDecoder : SoftDecoder {
    Planes out;
    Vlc tables[4];

    const char* name() const override { return "magicyuv"; }
    void reset() override {}

    bool readTables(const uint8_t* p, size_t n, int planes, int count) {
        std::vector<uint8_t> lengths(size_t(count), 0), sorted(size_t(count), 0);
        std::vector<uint16_t> symbols(size_t(count), 0);
        View v{p, n};
        for (int plane = 0; plane < planes; ++plane) {
            for (int i = 0; i < count;) {
                const int byte = v.u8(), length = byte & 127, run = byte & 128 ? v.u8() + 1 : 1;
                if (!v.ok || !length || length > 32 || i + run > count) return false;
                std::fill_n(lengths.begin() + i, run, uint8_t(length));
                i += run;
            }
            size_t at = 0;
            for (int length = 32; length > 0; --length)
                for (int i = 0; i < count; ++i)
                    if (lengths[size_t(i)] == length) {
                        sorted[at] = uint8_t(length);
                        symbols[at++] = uint16_t(i);
                    }
            if (!tables[plane].buildInOrder(12, size_t(count), sorted.data(), symbols.data(), 0)) return false;
        }
        return true;
    }

    template <typename T>
    static bool symbolsInto(const Vlc& table, BitReader& in, T* dst, int count) {
        int i = 0;
        while (i < count && in.left() > 0) {
            uint64_t window = in.cache();
            int used = 0;
            do {
                int length = 0;
                const int symbol = table.lookup(window, length);
                if (symbol < 0) return false;
                dst[i++] = T(symbol);
                window <<= length;
                used += length;
            } while (i < count && used <= 25);
            in.skip(used);
        }
        std::fill(dst + i, dst + count, T(0));
        return true;
    }

    template <typename T>
    bool slice(const uint8_t* p, size_t n, int table, int plane, int from, int width, int rows, int bits, int back) {
        const int mask = (1 << bits) - 1, flags = p[0], predictor = p[1];
        if (predictor < 1 || predictor > 3) return false;
        BitReader in(p + 2, n - 2);
        if ((flags & 1) && in.left() < int64_t(bits) * width * rows) return false;
        for (int y = 0; y < rows; ++y) {
            T* dst = reinterpret_cast<T*>(out.row(plane, from + y));
            if (flags & 1) {
                for (int x = 0; x < width; ++x) dst[x] = T(in.read(bits));
            } else if (!symbolsInto(tables[table], in, dst, width)) {
                return false;
            }
            const T* above = y >= back ? reinterpret_cast<const T*>(out.row(plane, from + y - back)) : nullptr;
            int left = above ? above[0] : 0, corner = left;
            if (!above || predictor == 1) {
                for (int x = 0; x < width; ++x) dst[x] = T(left = (left + dst[x]) & mask);
            } else if (predictor == 2) {
                for (int x = 0; x < width; ++x) {
                    left += above[x] - corner + dst[x];
                    corner = above[x];
                    dst[x] = T(left & mask);
                }
            } else {
                for (int x = 0; x < width; ++x) {
                    left = (midPred(left, above[x], bits > 8 ? left + above[x] - corner : (left + above[x] - corner) & 255) + dst[x]) & mask;
                    corner = above[x];
                    dst[x] = T(left);
                }
            }
        }
        return true;
    }

    template <typename T>
    void mix(int from, int rows, int mask) {
        for (int y = from; y < from + rows; ++y) {
            const T* green = reinterpret_cast<const T*>(out.row(0, y));
            for (int plane = 1; plane <= 2; ++plane) {
                T* dst = reinterpret_cast<T*>(out.row(plane, y));
                for (int x = 0; x < out.width; ++x) dst[x] = T((dst[x] + green[x]) & mask);
            }
        }
    }

    bool decode(const uint8_t* data, size_t size, int64_t stamp, const PictureSink& sink) override {
        if (size < 36 || memcmp(data, "MAGY", 4) != 0 || data[8] != 7) return false;
        const size_t header = le32(data + 4);
        const Layout* layout = nullptr;
        for (const Layout& each : kLayouts) if (each.code == data[9]) layout = &each;
        const uint32_t width = le32(data + 16), height = le32(data + 20), tall = le32(data + 28);
        if (!layout || header < 32 || header >= size || !width || !height || width > 32768 || height > 32768 || le32(data + 24) != width || !tall || (tall & ((1u << layout->shiftY) - 1))) return false;
        const int planes = layout->planes, bits = layout->bits, back = data[12] & 2 ? 2 : 1;
        const uint32_t rows = std::min(tall, height);
        const size_t count = (height + tall - 1) / tall, lists = count * size_t(planes);
        if (size - 36 <= lists * 5 || (rows >> layout->shiftY) < uint32_t(back)) return false;
        const int w = int(width), h = int(height), cw = planes == 1 ? (w + 1) / 2 : (w + (1 << layout->shiftX) - 1) >> layout->shiftX, ch = planes == 1 ? (h + 1) / 2 : (h + (1 << layout->shiftY) - 1) >> layout->shiftY;
        std::vector<size_t> starts(lists);
        for (size_t i = 0; i < lists; ++i) starts[i] = header + le32(data + 36 + i * 4);
        const size_t extras = 36 + lists * 5 + 1;
        if (data[36 + lists * 4] != planes || starts[0] < extras || starts[0] > size) return false;
        if (!readTables(data + extras, starts[0] - extras, planes, 1 << bits)) return false;
        if (layout->rgb) {
            out.rgb(w, h, bits, planes == 4);
        } else {
            out.shape(w, h, cw, ch, bits, planes == 4);
            out.color = Color();
            out.color.known = true;
            out.color.full = data[12] & 4;
            out.color.matrix = data[11] == 2 ? 1 : 5;
            out.color.primaries = data[11] == 2 ? 1 : 5;
            out.color.transfer = data[11] == 2 ? 1 : 6;
            for (int plane = 1; planes == 1 && plane <= 2; ++plane) {
                if (bits == 8) std::fill(out.data[plane].begin(), out.data[plane].end(), uint8_t(128));
                else std::fill(out.wide(plane, 0), out.wide(plane, 0) + out.data[plane].size() / 2, uint16_t(1 << (bits - 1)));
            }
        }
        std::atomic<bool> good{true};
        parallelFor(count, [&](size_t i) {
            for (int plane = 0; plane < planes; ++plane) {
                const size_t slot = size_t(plane) * count + i, from = starts[slot], to = i + 1 < count ? starts[slot + 1] : size;
                const bool small = (plane == 1 || plane == 2) && !layout->rgb;
                const int shift = small ? layout->shiftY : 0;
                const int top = int(i * tall) >> shift, tail = small ? ch : h, high = std::min(int(rows) >> shift, tail - top);
                const int target = layout->rgb ? plane == 0 ? 1 : plane == 1 ? 0 : plane : plane;
                if (from < header || to > size || from + 2 > to || high < 1) {
                    good = false;
                    return;
                }
                const bool fine = bits > 8 ? slice<uint16_t>(data + from, to - from, plane, target, top, small ? cw : w, high, bits, back) :
                    slice<uint8_t>(data + from, to - from, plane, target, top, small ? cw : w, high, bits, back);
                if (!fine) {
                    good = false;
                    return;
                }
            }
            const int top = int(i * tall), high = std::min(int(rows), h - top);
            if (layout->rgb) bits > 8 ? mix<uint16_t>(top, high, (1 << bits) - 1) : mix<uint8_t>(top, high, 255);
        });
        if (!good) return false;
        sink(out.picture(stamp));
        return true;
    }
};

}

std::unique_ptr<SoftDecoder> openMagicYuv() { return std::make_unique<MagicDecoder>(); }

}

#include "own_video.h"
#include "parallel.h"
#include "read_common.h"
#include "vlc.h"

namespace absent {

namespace {

const uint8_t kShiftLuma[] = {
    34, 36, 35, 69, 135, 232, 9, 16, 10, 24, 11, 23, 12, 16, 13, 10, 14, 8, 15, 8,
    16, 8, 17, 20, 16, 10, 207, 206, 205, 236, 11, 8, 10, 21, 9, 23, 8, 8, 199, 70,
    69, 68,
};

const uint8_t kShiftChroma[] = {
    66, 36, 37, 38, 39, 40, 41, 75, 76, 77, 110, 239, 144, 81, 82, 83, 84, 85, 118, 183,
    56, 57, 88, 89, 56, 89, 154, 57, 58, 57, 26, 141, 57, 56, 58, 57, 58, 57, 184, 119,
    214, 245, 116, 83, 82, 49, 80, 79, 78, 77, 44, 75, 41, 40, 39, 38, 37, 36, 34,
};

const uint8_t kAddLuma[256] = {
    3, 9, 5, 12, 10, 35, 32, 29, 27, 50, 48, 45, 44, 41, 39, 37, 73, 70, 68, 65,
    64, 61, 58, 56, 53, 50, 49, 46, 44, 41, 38, 36, 68, 65, 63, 61, 58, 55, 53, 51,
    48, 46, 45, 43, 41, 39, 38, 36, 35, 33, 32, 30, 29, 27, 26, 25, 48, 47, 46, 44,
    43, 41, 40, 39, 37, 36, 35, 34, 32, 31, 30, 28, 27, 26, 24, 23, 22, 20, 19, 37,
    35, 34, 33, 31, 30, 29, 27, 26, 24, 23, 21, 20, 18, 17, 15, 29, 27, 26, 24, 22,
    21, 19, 17, 16, 14, 26, 25, 23, 21, 19, 18, 16, 15, 27, 25, 23, 21, 19, 17, 16,
    14, 26, 25, 23, 21, 18, 17, 14, 12, 17, 19, 13, 4, 9, 2, 11, 1, 7, 8, 0,
    16, 3, 14, 6, 12, 10, 5, 15, 18, 11, 10, 13, 15, 16, 19, 20, 22, 24, 27, 15,
    18, 20, 22, 24, 26, 14, 17, 20, 22, 24, 27, 15, 18, 20, 23, 25, 28, 16, 19, 22,
    25, 28, 32, 36, 21, 25, 29, 33, 38, 42, 45, 49, 28, 31, 34, 37, 40, 42, 44, 47,
    49, 50, 52, 54, 56, 57, 59, 60, 62, 64, 66, 67, 69, 35, 37, 39, 40, 42, 43, 45,
    47, 48, 51, 52, 54, 55, 57, 59, 60, 62, 63, 66, 67, 69, 71, 72, 38, 40, 42, 43,
    46, 47, 49, 51, 26, 28, 30, 31, 33, 34, 18, 19, 11, 13, 7, 8,
};

const uint8_t kAddChroma[256] = {
    3, 1, 2, 2, 2, 2, 3, 3, 7, 5, 7, 5, 8, 6, 11, 9, 7, 13, 11, 10,
    9, 8, 7, 5, 9, 7, 6, 4, 7, 5, 8, 7, 11, 8, 13, 11, 19, 15, 22, 23,
    20, 33, 32, 28, 27, 29, 51, 77, 43, 45, 76, 81, 46, 82, 75, 55, 56, 144, 58, 80,
    60, 74, 147, 63, 143, 65, 66, 67, 68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79,
    80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 91, 27, 30, 21, 22, 17, 14, 5, 6,
    100, 54, 47, 50, 51, 53, 106, 107, 108, 109, 110, 111, 112, 113, 114, 115, 4, 117, 118, 92,
    94, 121, 122, 3, 124, 103, 2, 1, 0, 129, 130, 131, 120, 119, 126, 125, 136, 137, 138, 139,
    140, 141, 142, 134, 135, 132, 133, 104, 64, 101, 62, 57, 102, 95, 93, 59, 61, 28, 97, 96,
    52, 49, 48, 29, 32, 25, 24, 46, 23, 98, 45, 44, 43, 20, 42, 41, 19, 18, 99, 40,
    15, 39, 38, 16, 13, 12, 11, 37, 10, 9, 8, 36, 7, 128, 127, 105, 123, 116, 35, 34,
    33, 145, 31, 79, 42, 146, 78, 26, 83, 48, 49, 50, 44, 47, 26, 31, 30, 18, 17, 19,
    21, 24, 25, 13, 14, 16, 17, 18, 20, 21, 12, 14, 15, 9, 10, 6, 9, 6, 5, 8,
    6, 12, 8, 10, 7, 9, 6, 4, 6, 2, 2, 3, 3, 3, 3, 2,
};

constexpr int kRootBits = 12;
constexpr int kMostSymbols = 16384;

enum Predictor { Left, Plane, Median };

int midPred(int a, int b, int c) { return std::max(std::min(a, b), std::min(std::max(a, b), c)); }

bool readLengths(View& v, uint8_t* lengths, int count) {
    for (int i = 0; i < count;) {
        const uint8_t byte = v.u8();
        int repeat = byte >> 5;
        if (!repeat) repeat = v.u8();
        if (!v.ok || i + repeat > count) return false;
        while (repeat--) lengths[i++] = byte & 31;
    }
    return true;
}

bool makeCodes(const uint8_t* lengths, int count, uint32_t* codes) {
    uint32_t lens[33] = {}, next[33] = {};
    for (int i = 0; i < count; ++i) ++lens[lengths[i]];
    for (int i = 32; i > 0; --i) {
        if ((lens[i] + next[i]) & 1) return false;
        next[i - 1] = (lens[i] + next[i]) >> 1;
    }
    for (int i = 0; i < count; ++i)
        if (lengths[i]) codes[i] = next[lengths[i]]++;
    return true;
}

template <typename T>
void addLeft(T* dst, const T* src, int step, int count, int& left, int mask) {
    int run = left;
    for (int i = 0; i < count; ++i) dst[i] = T(run = (run + src[i * step]) & mask);
    left = run;
}

template <typename T>
void addAbove(T* dst, const T* above, int count, int mask) {
    for (int i = 0; i < count; ++i) dst[i] = T((dst[i] + above[i]) & mask);
}

template <typename T>
void addMedian(T* dst, const T* above, const T* src, int step, int count, int& left, int& corner, int mask) {
    int l = left, c = corner;
    for (int i = 0; i < count; ++i) {
        const int up = above[i];
        l = (midPred(l, up, (l + up - c) & mask) + src[i * step]) & mask;
        c = up;
        dst[i] = T(l);
    }
    left = l;
    corner = c;
}

struct HuffyuvDecoder : SoftDecoder {
    int width = 0;
    int height = 0;
    int version = 0;
    int bpp = 0;
    int bits = 8;
    int symbols = 256;
    int shiftX = 0;
    int shiftY = 0;
    Predictor predictor = Left;
    bool decorrelate = false;
    bool interlaced = false;
    bool context = false;
    bool yuv = true;
    bool chroma = true;
    bool transparency = false;
    bool sliced = false;
    Color color;
    Planes out;
    Vlc tables[4];
    std::vector<uint8_t> words;

    const char* name() const override { return "huffyuv"; }
    void reset() override {}

    bool readTables(View& v) {
        const int count = version > 2 ? 1 + transparency + 2 * chroma : 3;
        std::vector<uint8_t> lengths(size_t(symbols), 0);
        std::vector<uint32_t> codes(size_t(symbols), 0);
        for (int i = 0; i < count; ++i)
            if (!readLengths(v, lengths.data(), symbols) || !makeCodes(lengths.data(), symbols, codes.data()) || !tables[i].build(kRootBits, size_t(symbols), lengths.data(), codes.data())) return false;
        return true;
    }

    bool classicTables() {
        uint8_t luma[256], colour[256];
        uint32_t lumaCodes[256], colourCodes[256];
        View a{kShiftLuma, sizeof kShiftLuma}, b{kShiftChroma, sizeof kShiftChroma};
        if (!readLengths(a, luma, 256) || !readLengths(b, colour, 256)) return false;
        for (int i = 0; i < 256; ++i) {
            lumaCodes[i] = kAddLuma[i];
            colourCodes[i] = kAddChroma[i];
        }
        const bool same = bpp >= 24;
        return tables[0].build(kRootBits, 256, luma, lumaCodes) && tables[1].build(kRootBits, 256, same ? luma : colour, same ? lumaCodes : colourCodes) &&
            tables[2].build(kRootBits, 256, same ? luma : colour, same ? lumaCodes : colourCodes);
    }

    bool setup(const std::vector<uint8_t>& extra, int coded) {
        interlaced = height > 288;
        version = extra.empty() ? 0 : (coded & 7) && coded != 12 ? 1 : extra.size() > 3 && extra[3] == 0 ? 2 : 3;
        if (version >= 2) {
            if (extra.size() < 4) return false;
            decorrelate = extra[0] & 64;
            if ((extra[0] & 63) > 2) return false;
            predictor = Predictor(extra[0] & 63);
            if (version == 2) {
                bpp = extra[1] ? extra[1] : coded & ~7;
            } else {
                bits = (extra[1] >> 4) + 1;
                symbols = std::min(1 << bits, kMostSymbols);
                shiftX = extra[1] & 3;
                shiftY = extra[1] >> 2 & 3;
                yuv = extra[2] & 1;
                chroma = extra[2] & 3;
                transparency = extra[2] & 4;
                if (bits < 8 || (!yuv && chroma && (shiftX || shiftY)) || (!chroma && transparency) || shiftX > 2 || shiftY > 2) return false;
            }
            const int fields = extra[2] >> 4 & 3;
            if (fields == 1 || fields == 2) interlaced = fields == 1;
            context = extra[2] & 0x40;
        } else {
            const int kind = coded & 7;
            predictor = kind == 3 ? Plane : kind == 4 ? Median : Left;
            decorrelate = kind == 2 || (kind == 3 && coded >= 24);
            bpp = coded & ~7;
        }
        if (version <= 2) {
            if (bpp != 12 && bpp != 16 && bpp != 24 && bpp != 32) return false;
            yuv = bpp < 24;
            shiftX = yuv ? 1 : 0;
            shiftY = bpp == 12 ? 1 : 0;
            transparency = bpp == 32;
            if (!yuv && predictor == Median) return false;
            if (width < 4) return false;
        }
        if (width > 32768 || height > 32768 || (version <= 2 && shiftY && predictor == Median && height < (interlaced ? 6 : 4))) return false;
        if (chroma && ((width & ((1 << shiftX) - 1)) || (height & ((1 << shiftY) - 1)))) return false;
        if (version < 2) return classicTables();
        View v{extra.data() + 4, extra.size() - 4};
        return readTables(v);
    }

    template <typename T>
    bool read(BitReader& in, T* dst, int count, const int* cycle, int period) {
        int i = 0, turn = 0;
        while (i < count && in.left() > 0) {
            uint64_t window = in.cache();
            int used = 0;
            do {
                int length = 0;
                const int symbol = tables[cycle[turn]].lookup(window, length);
                if (symbol < 0) return false;
                if (++turn == period) turn = 0;
                dst[i++] = T(symbol);
                window <<= length;
                used += length;
            } while (i < count && used <= 25);
            in.skip(used);
        }
        std::fill(dst + i, dst + std::max(i, count), T(0));
        return true;
    }

    template <typename T>
    bool planes(BitReader& in, int from, int rows) {
        const int mask = (1 << bits) - 1;
        std::vector<T> line(size_t(width), T(0));
        for (int plane = 0; plane < 1 + 2 * chroma + transparency; ++plane) {
            const int slot = plane == 1 && !chroma ? 3 : plane;
            const bool small = chroma && (plane == 1 || plane == 2);
            const int w = small ? width >> shiftX : width, h = small ? rows >> shiftY : rows, top = small ? from >> shiftY : from;
            const int back = interlaced ? 2 : 1;
            int left = 0, corner = 0;
            for (int y = 0; y < h; ++y) {
                if (bits > 14) {
                    for (int x = 0; x < w; ++x) {
                        const int symbol = in.left() > 0 ? tables[plane].read(in) : 0;
                        if (symbol < 0) return false;
                        line[size_t(x)] = T(symbol << 2 | int(in.read(2)));
                    }
                } else if (!read(in, line.data(), w, &plane, 1)) {
                    return false;
                }
                T* dst = reinterpret_cast<T*>(out.row(slot, top + y));
                const T* above = y >= back ? reinterpret_cast<const T*>(out.row(slot, top + y - back)) : nullptr;
                if (predictor == Median && above) {
                    if (y == back) corner = above[0] & 255;
                    addMedian(dst, above, line.data(), 1, w, left, corner, mask);
                } else {
                    addLeft(dst, line.data(), 1, w, left, mask);
                    if (predictor == Plane && above) addAbove(dst, above, w, mask);
                }
            }
        }
        return true;
    }

    bool packed(BitReader& in, int from, int rows) {
        static const int both[4] = {0, 1, 0, 2}, plain[1] = {0};
        const int half = width / 2, back = interlaced ? 2 : 1;
        std::vector<uint8_t> line(size_t(width) * 2);
        int left[3], corner[3] = {};
        uint8_t* luma = out.row(0, from);
        left[2] = out.row(2, from >> shiftY)[0] = uint8_t(in.read(8));
        left[0] = luma[1] = uint8_t(in.read(8));
        left[1] = out.row(1, from >> shiftY)[0] = uint8_t(in.read(8));
        luma[0] = uint8_t(in.read(8));
        int small = 0;
        for (int y = 0; y < rows; ++y) {
            const bool gray = shiftY && y > (predictor == Median ? back : 0) && 2 * small > y;
            const int at = y ? 0 : 1;
            if (!read(in, line.data(), gray ? width : (half - at) * 4, gray ? plain : both, gray ? 1 : 4)) return false;
            for (int plane = 0; plane < (gray ? 1 : 3); ++plane) {
                const int row = plane ? small : y, w = plane ? half : width, skip = plane ? at : at * 2, step = gray ? 1 : plane ? 4 : 2, base = plane ? plane * 2 - 1 : 0;
                uint8_t* dst = out.row(plane, (plane ? from >> shiftY : from) + row);
                const uint8_t* src = line.data() + base;
                const int stride = int(out.stride(plane));
                const bool deep = row >= back;
                if (predictor == Median && deep) {
                    const uint8_t* above = dst - stride * back;
                    int start = 0;
                    if (row == back && (plane || y == back)) {
                        start = plane ? 2 : 4;
                        addLeft(dst, src, step, start, left[plane], 255);
                        corner[plane] = above[start - 1];
                    }
                    addMedian(dst + start, above + start, src + start * step, step, w - start, left[plane], corner[plane], 255);
                } else {
                    addLeft(dst + skip, src, step, w - skip, left[plane], 255);
                    if (predictor == Plane && (plane || gray ? row : small) >= back) addAbove(dst, dst - stride * back, w, 255);
                }
            }
            if (!gray) ++small;
        }
        return true;
    }

    bool colours(BitReader& in, int from, int rows) {
        const int cycle[4] = {decorrelate ? 1 : 0, decorrelate ? 0 : 1, 2, 2}, period = transparency ? 4 : 3, back = interlaced ? 2 : 1;
        const int order[4] = {decorrelate ? 0 : 1, decorrelate ? 1 : 0, 2, 3};
        std::vector<uint8_t> line(size_t(width) * 4);
        int left[4] = {};
        if (transparency) left[3] = int(in.read(8));
        left[2] = int(in.read(8));
        left[0] = int(in.read(8));
        left[1] = int(in.read(8));
        if (!transparency) in.skip(8);
        for (int plane = 0; plane < 3 + transparency; ++plane) out.row(plane, from + rows - 1)[0] = uint8_t(left[plane]);
        for (int y = rows - 1; y >= 0; --y) {
            const int skip = y == rows - 1 ? 1 : 0, count = width - skip;
            if (!read(in, line.data(), count * period, cycle, period)) return false;
            if (decorrelate) {
                for (int i = 0; i < count; ++i) {
                    uint8_t* p = line.data() + i * period;
                    p[1] = uint8_t(p[1] + p[0]);
                    p[2] = uint8_t(p[2] + p[0]);
                }
            }
            for (int k = 0; k < period; ++k) {
                const int plane = order[k];
                uint8_t* dst = out.row(plane, from + y);
                addLeft(dst + skip, line.data() + k, period, count, left[plane], 255);
                if (predictor == Plane && y < rows - back) addAbove(dst, dst + out.stride(plane) * size_t(back), width, 255);
            }
        }
        return true;
    }

    bool part(const uint8_t* data, size_t size, size_t skip, int from, int rows) {
        if (skip > size) return false;
        BitReader in(data + skip, size - skip);
        if (version <= 2) return yuv ? packed(in, from, rows) : colours(in, from, rows);
        return bits > 8 ? planes<uint16_t>(in, from, rows) : planes<uint8_t>(in, from, rows);
    }

    bool decode(const uint8_t* data, size_t size, int64_t stamp, const PictureSink& sink) override {
        if (size < (size_t(width) * size_t(height) + 7) / 8) return false;
        if (!yuv && chroma) {
            out.rgb(width, height, bits, transparency);
        } else {
            out.shape(width, height, chroma ? width >> shiftX : (width + 1) / 2, chroma ? height >> shiftY : (height + 1) / 2, bits, transparency);
            out.color = color;
            if (!chroma) {
                out.color.full = true;
                for (int plane = 1; plane <= 2; ++plane) {
                    if (bits == 8) std::fill(out.data[plane].begin(), out.data[plane].end(), uint8_t(128));
                    else std::fill(out.wide(plane, 0), out.wide(plane, 0) + out.data[plane].size() / 2, uint16_t(1 << (bits - 1)));
                }
            }
        }
        words.resize(size & ~size_t(3));
        for (size_t i = 0; i < words.size(); i += 4) {
            words[i] = data[i + 3];
            words[i + 1] = data[i + 2];
            words[i + 2] = data[i + 1];
            words[i + 3] = data[i];
        }
        size_t skip = 0;
        if (context) {
            View v{words.data(), words.size()};
            if (!readTables(v)) return false;
            skip = words.size() - v.left();
        }
        bool good = true;
        if (sliced && size > 32 && le32(data + size - 16) == 0) {
            const size_t list = le32(data + size - 4), rows = le32(data + size - 8), count = le32(data + size - 12);
            if (shiftY || !rows || !count || count > size_t(height) || rows > size_t(height) || count * rows > size_t(height) || list > size - 16 || count * 8 > size - 16 - list) return false;
            std::vector<char> ok(count, 0);
            parallelFor(count, [&](size_t i) {
                const size_t at = le32(data + list + i * 8), length = le32(data + list + i * 8 + 4);
                if ((at & 3) || at > size || length > size - at) return;
                const size_t end = std::min((at + length) & ~size_t(3), words.size());
                ok[i] = at <= end && part(words.data() + at, end - at, skip, height - int((i + 1) * rows), int(rows));
            });
            for (char each : ok) good = good && each;
        } else {
            good = part(words.data(), words.size(), skip, 0, height);
        }
        if (good) sink(out.picture(stamp));
        return good;
    }
};

}

std::unique_ptr<SoftDecoder> openHuffyuv(const Track& track, std::string* error) {
    auto d = std::make_unique<HuffyuvDecoder>();
    d->width = track.width;
    d->height = track.height;
    d->sliced = track.codec == fourcc("HYMT");
    d->color = track.color;
    if (!d->color.matrix) d->color.matrix = 1;
    std::vector<uint8_t> extra = track.config;
    int coded = 0;
    if (track.configType == fourcc("bmih") && extra.size() >= 40) {
        coded = extra[14] | extra[15] << 8;
        extra.erase(extra.begin(), extra.begin() + 40);
    }
    if (!d->setup(extra, coded)) {
        if (error) *error = "this HuffYUV configuration is not decoded";
        return nullptr;
    }
    return d;
}

}

#include "own_video.h"
#include "parallel.h"
#include "read_common.h"
#include "vlc.h"
#include <array>
#include <cmath>
#include <cstdlib>

namespace absent {

namespace {

struct RunLevel {
    uint16_t run;
    uint8_t level;
    uint8_t length;
};

const RunLevel kTable9[] = {
    {1, 0, 1}, {1, 1, 2}, {1, 2, 4}, {1, 3, 5}, {1, 6, 7}, {1, 15, 11}, {1, 26, 14}, {1, 27, 14}, {1, 23, 13}, {1, 36, 16},
    {1, 40, 17}, {1, 41, 17}, {1, 32, 15}, {1, 48, 19}, {1, 49, 19}, {1, 51, 20}, {1, 52, 20}, {1, 50, 19}, {1, 42, 17}, {1, 37, 16},
    {1, 33, 15}, {1, 24, 13}, {1, 13, 10}, {1, 10, 9}, {1, 8, 8}, {1, 5, 6}, {80, 0, 8}, {1, 16, 11}, {1, 19, 12}, {1, 20, 12},
    {1, 14, 10}, {120, 0, 9}, {320, 0, 8}, {1, 11, 9}, {1, 28, 14}, {1, 29, 14}, {1, 25, 13}, {1, 21, 12}, {1, 17, 11}, {1, 34, 15},
    {1, 45, 18}, {1, 46, 18}, {1, 47, 18}, {1, 57, 23}, {1, 58, 23}, {1, 59, 23}, {1, 62, 24}, {1, 63, 24}, {1, 56, 22}, {1, 60, 23},
    {1, 61, 24}, {1, 64, 25}, {0, 64, 26}, {1, 64, 26}, {1, 53, 20}, {1, 54, 20}, {1, 55, 20}, {1, 38, 16}, {1, 30, 14}, {1, 31, 14},
    {1, 43, 17}, {1, 44, 17}, {1, 39, 16}, {1, 35, 15}, {1, 22, 12}, {1, 18, 11}, {32, 0, 6}, {12, 0, 5}, {1, 4, 5}, {160, 0, 6},
    {1, 7, 7}, {1, 9, 8}, {100, 0, 9}, {1, 12, 9},
};

const RunLevel kTable18[] = {
    {1, 0, 1}, {1, 1, 2}, {1, 4, 6}, {1, 14, 10}, {1, 23, 12}, {1, 41, 15}, {1, 54, 17}, {1, 69, 19}, {1, 77, 20}, {1, 85, 21},
    {1, 108, 24}, {1, 237, 25}, {1, 238, 25}, {1, 101, 23}, {1, 172, 25}, {1, 173, 25}, {1, 170, 25}, {1, 171, 25}, {1, 227, 25}, {1, 162, 25},
    {1, 156, 25}, {1, 157, 25}, {1, 243, 25}, {1, 134, 25}, {1, 135, 25}, {1, 136, 25}, {1, 128, 25}, {1, 129, 25}, {1, 247, 25}, {1, 127, 25},
    {1, 178, 25}, {1, 179, 25}, {1, 214, 25}, {1, 118, 25}, {1, 204, 25}, {1, 205, 25}, {1, 198, 25}, {1, 199, 25}, {1, 245, 25}, {1, 246, 25},
    {1, 242, 25}, {1, 244, 25}, {1, 230, 25}, {1, 119, 25}, {1, 193, 25}, {1, 194, 25}, {1, 186, 25}, {1, 187, 25}, {1, 211, 25}, {1, 190, 25},
    {1, 163, 25}, {1, 164, 25}, {1, 220, 25}, {1, 221, 25}, {1, 216, 25}, {1, 217, 25}, {1, 212, 25}, {1, 213, 25}, {1, 206, 25}, {1, 208, 25},
    {1, 209, 25}, {1, 210, 25}, {1, 122, 25}, {1, 248, 25}, {1, 235, 25}, {1, 148, 25}, {1, 253, 25}, {1, 254, 25}, {1, 123, 25}, {1, 124, 25},
    {1, 215, 25}, {1, 117, 25}, {1, 234, 25}, {1, 236, 25}, {1, 142, 25}, {1, 143, 25}, {1, 153, 25}, {1, 154, 25}, {1, 176, 25}, {1, 177, 25},
    {1, 174, 25}, {1, 175, 25}, {1, 184, 25}, {1, 185, 25}, {1, 240, 25}, {1, 241, 25}, {1, 239, 25}, {1, 141, 25}, {1, 139, 25}, {1, 140, 25},
    {1, 125, 25}, {1, 126, 25}, {1, 130, 25}, {1, 131, 25}, {1, 228, 25}, {1, 229, 25}, {1, 232, 25}, {1, 233, 25}, {1, 132, 25}, {1, 133, 25},
    {1, 137, 25}, {1, 138, 25}, {1, 255, 25}, {1, 116, 26}, {0, 255, 26}, {1, 249, 25}, {1, 250, 25}, {1, 251, 25}, {1, 252, 25}, {1, 120, 25},
    {1, 121, 25}, {1, 222, 25}, {1, 224, 25}, {1, 218, 25}, {1, 219, 25}, {1, 200, 25}, {1, 201, 25}, {1, 191, 25}, {1, 192, 25}, {1, 149, 25},
    {1, 150, 25}, {1, 151, 25}, {1, 152, 25}, {1, 146, 25}, {1, 147, 25}, {1, 144, 25}, {1, 145, 25}, {1, 165, 25}, {1, 166, 25}, {1, 167, 25},
    {1, 168, 25}, {1, 158, 25}, {1, 159, 25}, {1, 223, 25}, {1, 169, 25}, {1, 207, 25}, {1, 197, 25}, {1, 202, 25}, {1, 203, 25}, {1, 188, 25},
    {1, 189, 25}, {1, 225, 25}, {1, 226, 25}, {1, 195, 25}, {1, 196, 25}, {1, 182, 25}, {1, 183, 25}, {1, 231, 25}, {1, 155, 25}, {1, 160, 25},
    {1, 161, 25}, {1, 48, 16}, {1, 36, 14}, {1, 30, 13}, {1, 19, 11}, {1, 11, 9}, {32, 0, 9}, {1, 15, 10}, {1, 24, 12}, {1, 42, 15},
    {1, 62, 18}, {1, 70, 19}, {1, 94, 22}, {1, 180, 25}, {1, 181, 25}, {1, 109, 24}, {1, 102, 23}, {1, 86, 21}, {1, 78, 20}, {1, 55, 17},
    {1, 49, 16}, {1, 37, 14}, {1, 31, 13}, {1, 25, 12}, {1, 43, 15}, {1, 63, 18}, {1, 71, 19}, {1, 79, 20}, {1, 87, 21}, {1, 88, 21},
    {1, 56, 17}, {1, 50, 16}, {1, 38, 14}, {180, 0, 13}, {1, 6, 7}, {1, 3, 5}, {1, 12, 9}, {1, 20, 11}, {100, 0, 11}, {60, 0, 10},
    {20, 0, 8}, {12, 0, 7}, {1, 9, 8}, {1, 16, 10}, {1, 32, 13}, {1, 44, 15}, {1, 64, 18}, {1, 72, 19}, {1, 80, 20}, {1, 95, 22},
    {1, 96, 22}, {1, 110, 24}, {1, 111, 24}, {1, 103, 23}, {1, 104, 23}, {1, 105, 23}, {1, 57, 17}, {1, 65, 18}, {1, 73, 19}, {1, 81, 20},
    {1, 89, 21}, {1, 97, 22}, {1, 98, 22}, {1, 58, 17}, {1, 39, 14}, {1, 26, 12}, {1, 21, 11}, {1, 13, 9}, {1, 7, 7}, {1, 5, 6},
    {1, 10, 8}, {1, 33, 13}, {1, 51, 16}, {1, 66, 18}, {1, 74, 19}, {1, 82, 20}, {1, 90, 21}, {1, 91, 21}, {1, 59, 17}, {1, 45, 15},
    {1, 52, 16}, {1, 67, 18}, {1, 75, 19}, {1, 83, 20}, {1, 112, 24}, {1, 113, 24}, {1, 106, 23}, {1, 99, 22}, {1, 92, 21}, {1, 68, 18},
    {1, 76, 19}, {1, 84, 20}, {1, 107, 23}, {1, 114, 24}, {1, 115, 24}, {1, 100, 22}, {1, 93, 21}, {1, 46, 15}, {1, 27, 12}, {1, 34, 13},
    {320, 0, 13}, {1, 28, 12}, {1, 17, 10}, {1, 22, 11}, {1, 40, 14}, {1, 53, 16}, {1, 60, 17}, {1, 61, 17}, {1, 47, 15}, {1, 35, 13},
    {1, 29, 12}, {1, 18, 10}, {1, 8, 7}, {1, 2, 3},
};

struct Codes {
    Vlc vlc;
    std::vector<int16_t> run;
    std::vector<int16_t> level;

    Codes(const RunLevel* table, size_t count) {
        std::vector<uint8_t> lengths;
        std::vector<uint16_t> symbols;
        for (size_t i = 0; i < count; ++i) {
            const bool sign = table[i].level && table[i].run;
            for (int k = 0; k < 1 + sign; ++k) {
                symbols.push_back(uint16_t(lengths.size()));
                lengths.push_back(uint8_t(table[i].length + sign));
                run.push_back(int16_t(table[i].run));
                level.push_back(int16_t(k ? -table[i].level : table[i].level));
            }
        }
        vlc.buildInOrder(12, lengths.size(), lengths.data(), symbols.data(), 0);
    }
};

const Codes& codesOf(bool second) {
    static const Codes nine(kTable9, std::size(kTable9)), eighteen(kTable18, std::size(kTable18));
    return second ? eighteen : nine;
}

std::array<std::array<int, 256>, 2> companding() {
    std::array<std::array<int, 256>, 2> lut{};
    for (int i = 0; i < 64; ++i) {
        int v = i;
        if (v >= 54) v = (v - 54) * 4 + 54;
        if (v >= 40) v = (v - 40) * 4 + 40;
        lut[0][size_t(i)] = v;
    }
    for (int i = 0; i < 256; ++i) lut[1][size_t(i)] = i + int((768LL * i * i * i) / (256 * 256 * 256));
    return lut;
}

struct Band {
    int width = 0;
    int height = 0;
    int stride = 0;
    bool ready = false;
    std::vector<int16_t> data;
    const int16_t* row(int y) const { return data.data() + size_t(y) * size_t(stride); }
};

int16_t halved(int tmp, int v) { return int16_t((int16_t(tmp) + v) >> 1); }

void vertical(int16_t* even, int16_t* odd, const int16_t* low, ptrdiff_t lowStride, const int16_t* high, int row, int rows, int width) {
    if (row == 0) {
        const int16_t *a = low, *b = low + lowStride, *c = low + 2 * lowStride;
        for (int x = 0; x < width; ++x) {
            even[x] = halved((11 * a[x] - 4 * b[x] + c[x] + 4) >> 3, high[x]);
            odd[x] = halved((5 * a[x] + 4 * b[x] - c[x] + 4) >> 3, -high[x]);
        }
    } else if (row == rows - 1) {
        const int16_t *a = low + ptrdiff_t(row) * lowStride, *b = a - lowStride, *c = b - lowStride;
        for (int x = 0; x < width; ++x) {
            even[x] = halved((5 * a[x] + 4 * b[x] - c[x] + 4) >> 3, high[x]);
            odd[x] = halved((11 * a[x] - 4 * b[x] + c[x] + 4) >> 3, -high[x]);
        }
    } else {
        const int16_t *b = low + ptrdiff_t(row) * lowStride, *a = b - lowStride, *c = b + lowStride;
        for (int x = 0; x < width; ++x) {
            even[x] = halved((a[x] - c[x] + 4) >> 3, b[x] + high[x]);
            odd[x] = halved((c[x] - a[x] + 4) >> 3, b[x] - high[x]);
        }
    }
}

void horizontal(int16_t* out, const int16_t* low, const int16_t* high, int width) {
    out[0] = halved((11 * low[0] - 4 * low[1] + low[2] + 4) >> 3, high[0]);
    out[1] = halved((5 * low[0] + 4 * low[1] - low[2] + 4) >> 3, -high[0]);
    int i = 1;
    for (; i < width - 1; ++i) {
        out[2 * i] = halved((low[i - 1] - low[i + 1] + 4) >> 3, low[i] + high[i]);
        out[2 * i + 1] = halved((low[i + 1] - low[i - 1] + 4) >> 3, low[i] - high[i]);
    }
    out[2 * i] = halved((5 * low[i] + 4 * low[i - 1] - low[i - 2] + 4) >> 3, high[i]);
    out[2 * i + 1] = halved((11 * low[i] - 4 * low[i - 1] + low[i - 2] + 4) >> 3, -high[i]);
}

struct CineformDecoder : SoftDecoder {
    struct Channel {
        int widths[3][4] = {};
        int heights[3][4] = {};
        Band bands[10];
        Band next;
    };

    struct Job {
        Band* band;
        size_t at;
        size_t used;
        int codebook;
        int quant;
        int peak;
        size_t peakBase;
        bool lossless;
        bool difference;
        bool second;
    };

    std::vector<Job> jobs;
    int width = 0;
    int height = 0;
    int shown = 0;
    int format = 0;
    int bits = 10;
    bool progressive = true;
    Color color;
    Planes out;
    Channel channels[4];
    std::array<std::array<int, 256>, 2> lut = companding();

    const char* name() const override { return "cineform"; }
    void reset() override {}

    bool coefficients(BitReader& in, Band& band, int codebook, bool lossless, int quant, bool second) const {
        const Codes& codes = codesOf(codebook != 0);
        int16_t* data = band.data.data();
        const int64_t expected = int64_t(band.stride) * band.height;
        int64_t at = 0;
        while (in.left() > 0) {
            const int symbol = codes.vlc.read(in);
            if (symbol < 0) return false;
            const int run = codes.run[size_t(symbol)], level = codes.level[size_t(symbol)];
            if (!run) return true;
            if (at + run > expected) return false;
            int value = level;
            if (!lossless) value = codebook < 2 ? (level < 0 ? -lut[size_t(codebook)][size_t(-level)] : lut[size_t(codebook)][size_t(level)]) * quant : level * quant;
            if (second) {
                for (int i = 0; i < run; ++i) data[at + i] = int16_t(uint32_t(data[at + i] | value * 256) * uint32_t(quant));
            } else if (value) {
                for (int i = 0; i < run; ++i) data[at + i] = int16_t(value);
            }
            at += run;
        }
        return false;
    }

    bool fill(const uint8_t* data, size_t size, Job& job, size_t& used) const {
        Band& band = *job.band;
        BitReader in(data + job.at, size - job.at);
        if (!coefficients(in, band, job.codebook, job.lossless, job.quant, job.second)) return false;
        if (job.peak) {
            size_t& from = job.peakBase;
            for (int16_t& v : band.data) {
                if (std::abs(int(v)) <= job.peak) continue;
                v = from + 2 <= size ? int16_t(le16(data + from)) : int16_t(0);
                from += 2;
            }
        }
        if (job.difference) {
            for (int y = 0; y < band.height; ++y) {
                int16_t* row = band.data.data() + size_t(y) * size_t(band.stride);
                for (int x = 1; x < band.width; ++x) row[x] = int16_t(row[x] + row[x - 1]);
            }
        }
        used = size_t((in.position() + 31) / 32 * 4);
        return used <= size - job.at;
    }

    static size_t trailer(const uint8_t* data, size_t size, size_t at) {
        for (; at + 4 <= size; at += 4)
            if (be32(data + at) == 0x00380000) return at;
        return 0;
    }

    bool parse(const uint8_t* data, size_t size, bool ahead) {
        jobs.clear();
        int channel = 0, level = 0, number = 0, actual = 0, quant = 1, codebook = 0, encoding = 0, planes = 3, transform = 0, peak = 0;
        int frameWidth = 0, frameHeight = 0, cropped = 0, layout = 1;
        uint32_t peakOffset = 0;
        size_t peakBase = 0, at = 0;
        bool difference = false, begun = false, peakUsed = false;
        bits = 10;
        for (auto& c : channels)
            for (Band& band : c.bands) band.ready = false;
        while (size - at >= 4) {
            const int tag = int16_t(be16(data + at)), value = be16(data + at + 2), plain = tag < 0 ? -tag : tag;
            at += 4;
            Channel& c = channels[channel];
            const bool marker = tag == 4 && value == 0x0F0F;
            if (plain >= 0x4000 && plain <= 0x40FF) {
                if (plain == 0x4001) peak = 0;
                at = std::min(size, at + size_t(value) * 4);
                continue;
            }
            switch (tag) {
            case 2:
                if (size_t(value) * 4 > size - at) return false;
                at += size_t(value) * 4;
                break;
            case 10: transform = value; break;
            case 12:
                if (value > 4) return false;
                break;
            case 20: frameWidth = value; break;
            case 21: frameHeight = value; break;
            case 27: c.widths[0][0] = value; break;
            case 28: c.heights[0][0] = value; break;
            case 41:
            case 49: c.widths[level][number] = value; break;
            case 42:
            case 50: c.heights[level][number] = value; break;
            case 48:
                if (number != 0 && value == 1) ++level;
                number = value;
                if (level > 2 || number > 3) return false;
                break;
            case 51:
                if (value > 9) return false;
                actual = value;
                break;
            case 52: encoding = value; break;
            case 53: quant = value; break;
            case 62:
                channel = value;
                level = number = actual = 0;
                if (channel >= planes) return false;
                break;
            case 68: progressive = value & 1; break;
            case 70:
                if (value != 10 && value != 12) return false;
                bits = value;
                break;
            case 71:
                if (!begun && layout == 1) layout = value >= 100 && value <= 105 ? 2 : value >= 122 && value <= 128 ? 3 : value == 30 ? 4 : 1;
                planes = layout == 1 || layout == 3 ? 3 : 4;
                break;
            case 72:
                codebook = value & 15;
                difference = value & 16;
                break;
            case 84:
                if (value < 1 || value > 4) return false;
                if (!begun) layout = value;
                planes = layout == 1 || layout == 3 ? 3 : 4;
                break;
            case -85: cropped = value; break;
            case -75:
                peakOffset = (peakOffset & 0xFFFF0000u) | uint32_t(value);
                peakBase = at;
                peak = 0;
                break;
            case -76:
                peakOffset = (peakOffset & 0xFFFFu) | uint32_t(value) << 16;
                peakBase = at;
                peak = 0;
                break;
            case -74:
                if (peakOffset) {
                    peak = value;
                    peakUsed = false;
                    if (peakOffset < 4 || peakOffset - 4 > size - peakBase) return false;
                    peakBase += peakOffset - 4;
                }
                break;
            default: break;
            }
            if (transform != 0 || layout == 2) return false;
            if (marker) {
                const int w = c.widths[0][0], h = c.heights[0][0];
                if (w < 3 || h < 3 || uint64_t(w) * uint64_t(h) * 2 > size - at) return false;
                if (!begun) {
                    begun = true;
                    width = frameWidth ? frameWidth : width ? width : w * 8;
                    height = frameHeight ? frameHeight : height ? height : h * 8;
                    if (width > w * 8 || height > h * 8 || (layout == 1 && (width & 1)) || cropped > height) return false;
                    shown = cropped ? cropped : height;
                    format = layout;
                }
                Band& band = c.bands[0];
                band.width = band.stride = w;
                band.height = h;
                band.data.resize(size_t(w) * size_t(h));
                for (int16_t& v : band.data) {
                    v = int16_t(be16(data + at));
                    at += 2;
                }
                at = std::min(size, at + (at & 3));
                band.ready = true;
            } else if (tag == 55 || tag == 82) {
                const int w = c.widths[level][number], h = c.heights[level][number], stride = (w + 7) & ~7;
                if (!begun || !actual || w < 3 || h < 3 || w > (width >> (2 - level)) + 64 || h > (height >> (2 - level)) + 64) return false;
                Band& band = c.bands[actual];
                if (tag == 55 || band.width != w || band.height != h) {
                    band.width = w;
                    band.height = h;
                    band.stride = stride;
                    band.data.assign(size_t(stride) * size_t(h), 0);
                }
                Job job{&band, at, 0, codebook, quant, peak, peakBase, encoding == 5, difference, tag == 82};
                size_t used = 0;
                if (ahead) {
                    const size_t end = trailer(data, size, at);
                    if (!end || job.second || band.ready || (peak && peakUsed)) return false;
                    used = job.used = end - at;
                    jobs.push_back(job);
                } else if (!fill(data, size, job, used)) {
                    return false;
                }
                peakBase = job.peakBase;
                peakUsed = true;
                at += used;
                band.ready = true;
                codebook = 0;
            }
        }
        std::vector<char> good(jobs.size(), 0);
        parallelFor(jobs.size(), [&](size_t i) {
            size_t used = 0;
            good[i] = fill(data, size, jobs[i], used) && used == jobs[i].used;
        });
        return begun && std::all_of(good.begin(), good.end(), [](char each) { return each != 0; });
    }

    bool rebuild(int index) {
        Channel& c = channels[index];
        for (const Band& band : c.bands)
            if (!band.ready) return false;
        for (int level = 0; level < 3; ++level) {
            const Band &side = c.bands[level * 3 + 1], &down = c.bands[level * 3 + 2], &both = c.bands[level * 3 + 3];
            if (down.width != side.width || both.width != side.width || down.height != side.height || both.height != side.height) return false;
        }
        const Band* low = &c.bands[0];
        for (int level = 0; level < 3; ++level) {
            const Band &side = c.bands[level * 3 + 1], &down = c.bands[level * 3 + 2], &both = c.bands[level * 3 + 3];
            const int w = level ? side.width : low->width, h = level ? side.height : low->height;
            if (low->width < w || low->height < h || side.width < w || side.height < h) return false;
            if (level == 2) return progressive ? last(index, *low, side, down, both, w, h) : woven(index, *low, side, down, both, w, h);
            const Band& after = c.bands[level * 3 + 4];
            Band made;
            std::swap(made.data, c.next.data);
            made.width = made.stride = std::max(2 * w, after.width);
            made.height = std::max(2 * h, after.height);
            made.data.assign(size_t(made.stride) * size_t(made.height), 0);
            const bool scale = level == 1 || bits == 12;
            rows(h, [&](int y, std::vector<int16_t>& line) {
                vertical(line.data(), line.data() + w, low->data.data(), low->stride, down.row(y), y, h, w);
                vertical(line.data() + 2 * w, line.data() + 3 * w, side.data.data(), side.stride, both.row(y), y, h, w);
                for (int k = 0; k < 2; ++k) {
                    int16_t* to = made.data.data() + size_t(2 * y + k) * size_t(made.stride);
                    horizontal(to, line.data() + k * w, line.data() + (2 + k) * w, w);
                    if (scale)
                        for (int x = 0; x < 2 * w; ++x) to[x] = int16_t(to[x] * 4);
                }
            }, w);
            std::swap(c.next, c.bands[0]);
            c.bands[0] = std::move(made);
            low = &c.bands[0];
        }
        return false;
    }

    template <typename F>
    static void rows(int count, const F& job, int width) {
        const size_t parts = std::clamp<size_t>(size_t(count) / 16, 1, 16);
        parallelFor(parts, [&](size_t part) {
            std::vector<int16_t> line(size_t(width) * 4);
            for (int y = int(size_t(count) * part / parts); y < int(size_t(count) * (part + 1) / parts); ++y) job(y, line);
        });
    }

    int slot(int index) const { return index == 1 ? 2 : index == 2 ? 1 : index; }

    bool last(int index, const Band& low, const Band& side, const Band& down, const Band& both, int w, int h) {
        const int plane = slot(index), across = std::min(int(out.stride(plane) / 2), 2 * w), high = shown, top = (1 << bits) - 1;
        rows(h, [&](int y, std::vector<int16_t>& line) {
            if (2 * y >= high) return;
            vertical(line.data(), line.data() + w, low.data.data(), low.stride, down.row(y), y, h, w);
            vertical(line.data() + 2 * w, line.data() + 3 * w, side.data.data(), side.stride, both.row(y), y, h, w);
            std::vector<int16_t> whole(size_t(w) * 2);
            for (int k = 0; k < 2 && 2 * y + k < high; ++k) {
                horizontal(whole.data(), line.data() + k * w, line.data() + (2 + k) * w, w);
                uint16_t* to = out.wide(plane, 2 * y + k);
                for (int x = 0; x < across; ++x) to[x] = uint16_t(std::clamp<int>(whole[size_t(x)], 0, top));
                if (plane == 3)
                    for (int x = 0; x < across; ++x) to[x] = uint16_t(std::clamp((((int(to[x]) - 256) * 8) * 9400) >> 16, 0, 4095));
            }
        }, w);
        return true;
    }

    bool woven(int index, const Band& low, const Band& side, const Band& down, const Band& both, int w, int h) {
        const int plane = slot(index), across = std::min(int(out.stride(plane) / 2), 2 * w), high = shown, top = (1 << bits) - 1;
        rows(h, [&](int y, std::vector<int16_t>& line) {
            if (2 * y >= high) return;
            int16_t *a = line.data(), *b = a + 2 * w;
            horizontal(a, low.row(y), side.row(y), w);
            horizontal(b, down.row(y), both.row(y), w);
            uint16_t* even = out.wide(plane, 2 * y);
            uint16_t* odd = 2 * y + 1 < high ? out.wide(plane, 2 * y + 1) : nullptr;
            for (int x = 0; x < across; ++x) {
                even[x] = uint16_t(std::clamp<int>(int16_t((a[x] - b[x]) / 2), 0, top));
                if (odd) odd[x] = uint16_t(std::clamp<int>(int16_t((a[x] + b[x]) / 2), 0, top));
            }
        }, w);
        return true;
    }

    bool decode(const uint8_t* data, size_t size, int64_t stamp, const PictureSink& sink) override {
        if (!parse(data, size, true) && !parse(data, size, false)) return false;
        if (format == 1) {
            out.shape(width, shown, width / 2, shown, bits, false);
            out.color = color;
        } else {
            out.rgb(width, shown, bits, format == 4);
        }
        const int planes = format == 4 ? 4 : 3;
        for (int i = 0; i < planes; ++i)
            if (!rebuild(i)) return false;
        sink(out.picture(stamp));
        return true;
    }
};

}

std::unique_ptr<SoftDecoder> openCineform(const Track& track) {
    auto d = std::make_unique<CineformDecoder>();
    d->color = track.color;
    if (!d->color.matrix) d->color.matrix = 1;
    return d;
}

}

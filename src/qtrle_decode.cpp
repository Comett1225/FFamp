#include "own_video.h"
#include "read_common.h"
#include <cstdlib>
#include <cstring>

namespace absent {

namespace {

struct QtrleDecoder : SoftDecoder {
    int width = 0;
    int height = 0;
    int depth = 0;
    int unit = 0;
    int64_t stride = 0;
    std::vector<uint8_t> colors;
    std::vector<uint8_t> canvas;
    bool started = false;
    Planes out;

    const char* name() const override { return "qtrle"; }
    void reset() override {}

    void lines(const uint8_t* data, size_t size, size_t at, int64_t rowAt, int count) {
        const int64_t limit = stride * height;
        auto byte = [&]() -> int { return at < size ? data[at++] : 0; };
        auto pixels = [&](int64_t from, int n, const uint8_t* source) {
            for (int k = 0; k < n; ++k) memcpy(&canvas[size_t(from + int64_t(k) * unit)], source, size_t(unit));
        };
        while (count-- > 0) {
            int64_t pixel = rowAt + int64_t(byte() - 1) * unit;
            if (pixel < 0 || pixel > limit) return;
            for (;;) {
                if (at >= size) return;
                const int code = int8_t(byte());
                if (code == -1) break;
                if (at >= size) return;
                if (code == 0) {
                    pixel += int64_t(byte() - 1) * unit;
                    if (pixel < 0 || pixel > limit) return;
                } else if (code < 0) {
                    if (pixel - code * unit > limit || at + size_t(unit) > size) return;
                    pixels(pixel, -code, data + at);
                    at += size_t(unit);
                    pixel -= int64_t(code) * unit;
                } else {
                    const size_t bytes = size_t(code) * size_t(unit);
                    if (pixel + int64_t(bytes) > limit || at + bytes > size) return;
                    memcpy(&canvas[size_t(pixel)], data + at, bytes);
                    at += bytes;
                    pixel += int64_t(bytes);
                }
            }
            rowAt += stride;
        }
    }

    void bitLines(const uint8_t* data, size_t size, size_t at, int64_t rowAt, int count) {
        const int64_t limit = stride * height;
        int64_t pixel = rowAt -= stride;
        ++count;
        while (count && size - at >= 2) {
            const int skip = data[at], code = int8_t(data[at + 1]);
            at += 2;
            if (code == 0) return;
            if (skip & 0x80) {
                --count;
                rowAt += stride;
                pixel = rowAt + 2 * (skip & 0x7F);
            } else {
                pixel += 2 * skip;
            }
            if (pixel < 0 || pixel > limit) return;
            if (code == -1) continue;
            const int64_t bytes = 2 * std::abs(code);
            const size_t taken = code < 0 ? 2 : size_t(bytes);
            if (pixel + bytes > limit || taken > size - at) return;
            for (int64_t k = 0; k < bytes; ++k) canvas[size_t(pixel + k)] = data[at + size_t(code < 0 ? k & 1 : k)];
            at += taken;
            pixel += bytes;
        }
    }

    void emit(int64_t stamp, const PictureSink& sink) {
        out.rgb(width, height, 8, depth == 32);
        for (int y = 0; y < height; ++y) {
            const uint8_t* line = canvas.data() + size_t(y) * size_t(stride);
            uint8_t* g = out.row(0, y);
            uint8_t* b = out.row(1, y);
            uint8_t* r = out.row(2, y);
            uint8_t* a = depth == 32 ? out.row(3, y) : nullptr;
            const int bits = depth & 31;
            for (int x = 0; !colors.empty() && x < width; ++x) {
                const int place = x * bits;
                const uint8_t* color = &colors[size_t(line[place >> 3] >> (8 - bits - (place & 7)) & ((1 << bits) - 1)) * 3];
                r[x] = color[0];
                g[x] = color[1];
                b[x] = color[2];
            }
            for (int x = 0; colors.empty() && x < width; ++x) {
                const uint8_t* px = line + size_t(x) * size_t(unit);
                if (depth == 32) {
                    a[x] = px[0];
                    r[x] = px[1];
                    g[x] = px[2];
                    b[x] = px[3];
                } else if (depth == 24) {
                    r[x] = px[0];
                    g[x] = px[1];
                    b[x] = px[2];
                } else {
                    const unsigned value = be16(px), red = (value >> 10) & 31, green = (value >> 5) & 31, blue = value & 31;
                    r[x] = uint8_t(red << 3 | red >> 2);
                    g[x] = uint8_t(green << 3 | green >> 2);
                    b[x] = uint8_t(blue << 3 | blue >> 2);
                }
            }
        }
        sink(out.picture(stamp));
    }

    bool decode(const uint8_t* data, size_t size, int64_t stamp, const PictureSink& sink) override {
        if (size >= 8) {
            int start = 0, count = height;
            size_t at = 6;
            if (be16(data + 4) & 0x0008) {
                if (size < 14) {
                    count = -1;
                } else {
                    start = int(be16(data + 6));
                    count = int(be16(data + 10));
                    at = 14;
                    if (count > height - start) count = -1;
                }
            }
            if (count >= 0) {
                started = true;
                if ((depth & 31) == 1) bitLines(data, size, at, start * stride, count);
                else lines(data, size, at, start * stride, count);
            }
        }
        if (!started) return false;
        emit(stamp, sink);
        return true;
    }
};

}

std::unique_ptr<SoftDecoder> openQtrle(const Track& track, std::string* error) {
    const bool colors = track.configType == fourcc("ctab") && track.config.size() == 768;
    if (track.bits != 16 && track.bits != 24 && track.bits != 32 && !colors) {
        if (error) *error = "QuickTime Animation with " + std::to_string(track.bits) + " bits per pixel is not decoded";
        return nullptr;
    }
    auto decoder = std::make_unique<QtrleDecoder>();
    decoder->width = track.width;
    decoder->height = track.height;
    decoder->depth = track.bits;
    decoder->unit = colors ? 4 : track.bits / 8;
    decoder->stride = colors ? (int64_t(track.width) * (track.bits & 31) + 31) / 32 * 4 : int64_t(track.width) * decoder->unit;
    if (colors) decoder->colors = track.config;
    decoder->canvas.assign(size_t(decoder->stride) * size_t(track.height), 0);
    return decoder;
}

}

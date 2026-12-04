#pragma once
#include "bits.h"
#include <cstddef>
#include <cstdint>
#include <vector>

namespace absent::mpv {

constexpr int kBad = -32768;

class Vlc {
public:
    void build(const char* const* codes, const int* values, int count);
    int read(BitReader& r) const {
        const uint32_t entry = table[r.peek(bits)];
        r.skip(entry & 0xFF);
        return (entry & 0xFF) ? int(int32_t(entry) >> 8) : kBad;
    }

private:
    std::vector<uint32_t> table;
    int bits = 0;
};

void idct(const int16_t* block, int32_t* out);
void idctPut(int16_t* block, uint8_t* dst, ptrdiff_t stride);
void idctAdd(int16_t* block, uint8_t* dst, ptrdiff_t stride);
void idctDcPut(int16_t* block, uint8_t* dst, ptrdiff_t stride);
void idctDcAdd(int16_t* block, uint8_t* dst, ptrdiff_t stride);

void copyBlock(uint8_t* dst, ptrdiff_t ds, const uint8_t* src, ptrdiff_t ss, int w, int h);
void halfPel(uint8_t* dst, ptrdiff_t ds, const uint8_t* src, ptrdiff_t ss, int w, int h, int fx, int fy, int rounding);
void quarterPel(uint8_t* dst, ptrdiff_t ds, const uint8_t* src, ptrdiff_t ss, int w, int h, int fx, int fy, int rounding);
void average(uint8_t* dst, ptrdiff_t ds, const uint8_t* src, ptrdiff_t ss, int w, int h);

struct Frame {
    static constexpr int kPad = 48;
    std::vector<uint8_t> memory;
    uint8_t* plane[3] = {nullptr, nullptr, nullptr};
    ptrdiff_t stride[3] = {0, 0, 0};
    int width = 0;
    int height = 0;
    int chromaWidth = 0;
    int chromaHeight = 0;

    void shape(int lumaWidth, int lumaHeight, int cw, int ch);
    void extend(int lumaWidth, int lumaHeight, int cw, int ch);
};

}

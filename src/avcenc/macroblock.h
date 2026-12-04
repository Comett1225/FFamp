#pragma once
#include "avcenc.h"

namespace absent::avc {

struct Neighbour {
    bool available = false;
    int ref = -1;
    int mvx = 0;
    int mvy = 0;
};

struct MbCoeffs {
    int16_t luma[16][16];
    int16_t luma8[4][64];
    int16_t lumaDc[16];
    int16_t chromaDc[2][4];
    int16_t chromaAc[2][4][16];
    int16_t mvd[4][2];
};


struct MbContext {
    const MbState* left = nullptr;
    const MbState* top = nullptr;
    const MbState* topRight = nullptr;
    const MbState* topLeft = nullptr;
    int mbx = 0;
    int mby = 0;
};

struct SliceState {
    int lastQp = 26;
    int lastDelta = 0;
    bool lastCoded = false;
    bool first = true;
};

Neighbour neighbourBlock(const MbContext& ctx, const MbState& cur, int bx, int by, bool decodedInside);
void predictMv(const MbContext& ctx, const MbState& cur, int bx, int by, int bw, int bh, int ref, int& px, int& py);
void skipMv(const MbContext& ctx, const MbState& cur, int& px, int& py);

template <class C>
void writeMacroblock(C& c, const MbContext& ctx, const MbState& m, const MbCoeffs& k, bool pSlice, SliceState& slice, bool transform8Allowed);

extern template void writeMacroblock<Cabac>(Cabac&, const MbContext&, const MbState&, const MbCoeffs&, bool, SliceState&, bool);
extern template void writeMacroblock<CabacCost>(CabacCost&, const MbContext&, const MbState&, const MbCoeffs&, bool, SliceState&, bool);

int quantize4x4(int16_t* levels, const int16_t* coef, int qp, bool intra, int deadzoneShift);
int quantize8x8(int16_t* levels, const int16_t* coef, int qp, bool intra);
void dequant4x4(int32_t* d, const int16_t* rasterLevels, int qp);
void dequant8x8(int32_t* d, const int16_t* rasterLevels, int qp);

}

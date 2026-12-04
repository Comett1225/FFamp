#include "macroblock.h"
#include "nal.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iterator>

namespace absent::avc {

void Frame::make(int mbWidth, int mbHeight) {
    luma.make(mbWidth * 16, mbHeight * 16, 32);
    cb.make(mbWidth * 8, mbHeight * 8, 16);
    cr.make(mbWidth * 8, mbHeight * 8, 16);
    for (Plane& h : half) h.make(mbWidth * 16, mbHeight * 16, 32);
    mbs.assign(size_t(mbWidth) * size_t(mbHeight), MbState{});
}

void Frame::publish(int rows) {
    {
        std::lock_guard<std::mutex> hold(lock);
        readyRows.store(rows);
    }
    moved.notify_all();
}

void Frame::waitRows(int rows) {
    if (readyRows.load() >= rows) return;
    std::unique_lock<std::mutex> hold(lock);
    moved.wait(hold, [&] { return readyRows.load() >= rows; });
}

void Source::make(int mbWidth, int mbHeight) {
    luma.make(mbWidth * 16, mbHeight * 16, 0);
    cb.make(mbWidth * 8, mbHeight * 8, 0);
    cr.make(mbWidth * 8, mbHeight * 8, 0);
}

struct FrameJob {
    Source* src = nullptr;
    Frame* recon = nullptr;
    Frame* ref = nullptr;
    bool idr = false;
    bool pSlice = false;
    int qp = 26;
    int frameNum = 0;
    int poc = 0;
    int idrId = 0;
    std::vector<uint8_t> nal;
};

namespace {

int bitsSe(int v) {
    const unsigned u = v > 0 ? unsigned(2 * v - 1) : unsigned(-2 * v);
    int n = 0;
    while ((u + 1) >> (n + 1)) ++n;
    return 2 * n + 1;
}


struct Lambda {
    int sad[52];
    double ssd[52];
    Lambda() {
        for (int q = 0; q < 52; ++q) {
            const double l = 0.85 * std::pow(2.0, (q - 12) / 3.0);
            ssd[q] = l;
            sad[q] = std::max(1, int(std::lround(std::sqrt(l) * 256.0)));
        }
    }
} lambdas;

struct Candidate {
    int cost = 0x7FFFFFFF;
    int mvx = 0;
    int mvy = 0;
};

}

struct Encoder::Impl {
    Config config;
    Params params;
    int mbWidth = 0;
    int mbHeight = 0;
    std::vector<uint8_t> sps, pps;
    std::unique_ptr<Frame> frames[2];
    int current = 0;
    bool haveRef = false;
    int64_t frameCount = 0;
    int framesSinceIdr = 0;
    int frameNum = 0;
    int idrId = 0;
    Source source;
    std::vector<MbCoeffs> coeffScratch;

    void writeHeaders();
    void loadSource(const uint8_t* const planes[3], const size_t strides[3]);
    void encodeFrame(FrameJob& job);
    void encodeMb(FrameJob& job, int mbx, int mby, MbCoeffs& k, SliceState& slice);
    void finishFrame(Frame& frame);
};

namespace {

struct Level {
    int idc;
    int mbps;
    int fs;
    int dpb;
    int br;
    int cpb;
    int vmv;
};

constexpr Level levels[] = {
    {10, 1485, 99, 396, 64, 175, 64},          {11, 3000, 396, 900, 192, 500, 128},
    {12, 6000, 396, 2376, 384, 1000, 128},     {13, 11880, 396, 2376, 768, 2000, 128},
    {20, 11880, 396, 2376, 2000, 2000, 128},   {21, 19800, 792, 4752, 4000, 4000, 256},
    {22, 20250, 1620, 8100, 4000, 4000, 256},  {30, 40500, 1620, 8100, 10000, 10000, 256},
    {31, 108000, 3600, 18000, 14000, 14000, 512}, {32, 216000, 5120, 20480, 20000, 20000, 512},
    {40, 245760, 8192, 32768, 20000, 25000, 512}, {41, 245760, 8192, 32768, 50000, 62500, 512},
    {42, 522240, 8704, 34816, 50000, 62500, 512}, {50, 589824, 22080, 110400, 135000, 135000, 512},
    {51, 983040, 36864, 184320, 240000, 240000, 512}, {52, 2073600, 36864, 184320, 240000, 240000, 512},
    {60, 4177920, 139264, 696320, 240000, 240000, 8192}, {61, 8355840, 139264, 696320, 480000, 480000, 8192},
    {62, 16711680, 139264, 696320, 800000, 800000, 8192},
};

const Level& pickLevel(int mbWidth, int mbHeight, double fps, int bitrate, int refs) {
    const int64_t fs = int64_t(mbWidth) * mbHeight;
    for (const Level& l : levels) {
        const double side = std::sqrt(8.0 * l.fs);
        if (fs > l.fs || mbWidth > side || mbHeight > side) continue;
        if (double(fs) * fps > double(l.mbps) * 1.0001) continue;
        if (fs * refs > l.dpb) continue;
        if (bitrate > 0 && int64_t(bitrate) > int64_t(l.br) * 1250) continue;
        if (bitrate > 0 && int64_t(bitrate) * 2 > int64_t(l.cpb) * 1250) continue;
        return l;
    }
    return levels[std::size(levels) - 1];
}

}

void Encoder::Impl::writeHeaders() {
    const int refs = 1;
    const Level& level = pickLevel(mbWidth, mbHeight, config.fps > 0 ? config.fps : 30, config.bitrate, refs);
    params.level = level.idc;
    params.maxVmv = level.vmv;
    BitWriter s;
    s.put(100, 8);
    s.put(0, 8);
    s.put(uint32_t(level.idc), 8);
    s.ue(0);
    s.ue(1);
    s.ue(0);
    s.ue(0);
    s.put(0, 1);
    s.put(0, 1);
    s.ue(uint32_t(params.frameNumBits - 4));
    s.ue(2);
    s.ue(uint32_t(refs));
    s.put(0, 1);
    s.ue(uint32_t(mbWidth - 1));
    s.ue(uint32_t(mbHeight - 1));
    s.put(1, 1);
    s.put(1, 1);
    const int cropRight = (mbWidth * 16 - config.width) / 2;
    const int cropBottom = (mbHeight * 16 - config.height) / 2;
    if (cropRight || cropBottom) {
        s.put(1, 1);
        s.ue(0);
        s.ue(uint32_t(cropRight));
        s.ue(0);
        s.ue(uint32_t(cropBottom));
    } else {
        s.put(0, 1);
    }
    s.put(1, 1);
    s.put(0, 1);
    s.put(0, 1);
    s.put(1, 1);
    s.put(5, 3);
    s.put(config.color.full ? 1 : 0, 1);
    s.put(1, 1);
    s.put(uint32_t(config.color.known ? config.color.primaries : 1), 8);
    s.put(uint32_t(config.color.known ? config.color.transfer : 1), 8);
    s.put(uint32_t(config.color.known ? config.color.matrix : 1), 8);
    s.put(0, 1);
    const double fps = config.fps > 0 ? config.fps : 30;
    uint32_t units = 1000;
    uint32_t scale = uint32_t(std::lround(fps * 2000));
    if (std::fabs(fps - std::round(fps)) < 1e-6) {
        units = 1;
        scale = uint32_t(std::lround(fps * 2));
    }
    s.put(1, 1);
    s.put(units, 32);
    s.put(scale, 32);
    s.put(0, 1);
    s.put(0, 1);
    s.put(0, 1);
    s.put(0, 1);
    s.put(1, 1);
    s.put(1, 1);
    s.ue(0);
    s.ue(0);
    s.ue(15);
    s.ue(15);
    s.ue(0);
    s.ue(uint32_t(refs));
    s.trailing();
    sps = nalUnit(3, 7, s.bytes);

    BitWriter p;
    p.ue(0);
    p.ue(0);
    p.put(1, 1);
    p.put(0, 1);
    p.ue(0);
    p.ue(0);
    p.ue(0);
    p.put(0, 1);
    p.put(0, 2);
    p.se(0);
    p.se(0);
    p.se(0);
    p.put(1, 1);
    p.put(0, 1);
    p.put(0, 1);
    p.put(params.transform8 ? 1 : 0, 1);
    p.put(0, 1);
    p.se(0);
    p.trailing();
    pps = nalUnit(3, 8, p.bytes);
}

void Encoder::Impl::loadSource(const uint8_t* const planes[3], const size_t strides[3]) {
    const int w[3] = {config.width, config.width / 2, config.width / 2};
    const int h[3] = {config.height, config.height / 2, config.height / 2};
    Plane* dst[3] = {&source.luma, &source.cb, &source.cr};
    for (int c = 0; c < 3; ++c) {
        Plane& d = *dst[c];
        for (int y = 0; y < d.height; ++y) {
            const uint8_t* s = planes[c] + size_t(std::min(y, h[c] - 1)) * strides[c];
            uint8_t* o = d.at(0, y);
            std::memcpy(o, s, size_t(w[c]));
            if (d.width > w[c]) std::memset(o + w[c], s[w[c] - 1], size_t(d.width - w[c]));
        }
    }
}

namespace {

struct IntraEdges {
    uint8_t top[24];
    uint8_t left[16];
    int topLeft = 0;
    int available = 0;
};

void gatherEdges(const Plane& p, int x, int y, int w, int h, int available, IntraEdges& e) {
    e.available = available;
    if (available & HasTop) {
        std::memcpy(e.top, p.at(x, y - 1), size_t(w));
        if (available & HasTopRight) std::memcpy(e.top + w, p.at(x + w, y - 1), size_t(w));
    }
    if (available & HasLeft)
        for (int i = 0; i < h; ++i) e.left[i] = p.at(x - 1, y + i)[0];
    if (available & HasTopLeft) e.topLeft = p.at(x - 1, y - 1)[0];
}

int blockAvailability4(int b, int mbAvail) {
    const int x = blockX[b], y = blockY[b];
    int a = 0;
    if (x > 0 || (mbAvail & HasLeft)) a |= HasLeft;
    if (y > 0 || (mbAvail & HasTop)) a |= HasTop;
    if ((x > 0 && y > 0) || (x == 0 && y > 0 && (mbAvail & HasLeft)) || (y == 0 && x > 0 && (mbAvail & HasTop)) || (x == 0 && y == 0 && (mbAvail & HasTopLeft)))
        a |= HasTopLeft;
    if (b == 3 || b == 7 || b == 11 || b == 13 || b == 15) {
    } else if (b == 5) {
        if (mbAvail & HasTopRight) a |= HasTopRight;
    } else if (y == 0) {
        if (mbAvail & HasTop) a |= HasTopRight;
    } else {
        a |= HasTopRight;
    }
    return a;
}

int blockAvailability8(int b8, int mbAvail) {
    const int x = (b8 & 1) * 8, y = (b8 >> 1) * 8;
    int a = 0;
    if (x > 0 || (mbAvail & HasLeft)) a |= HasLeft;
    if (y > 0 || (mbAvail & HasTop)) a |= HasTop;
    if ((x > 0 && y > 0) || (x == 0 && y > 0 && (mbAvail & HasLeft)) || (y == 0 && x > 0 && (mbAvail & HasTop)) || (x == 0 && y == 0 && (mbAvail & HasTopLeft)))
        a |= HasTopLeft;
    if (b8 == 0 && (mbAvail & HasTop)) a |= HasTopRight;
    if (b8 == 1 && (mbAvail & HasTopRight)) a |= HasTopRight;
    if (b8 == 2) a |= HasTopRight;
    return a;
}

bool modeAllowed4(int mode, int a) {
    switch (mode) {
    case 0: case 3: case 7: return a & HasTop;
    case 1: case 8: return a & HasLeft;
    case 2: return true;
    default: return (a & HasTop) && (a & HasLeft) && (a & HasTopLeft);
    }
}

struct MbWork {
    uint8_t pred[256];
    uint8_t predC[2][64];
};

void zigzag4(int16_t* out, const int16_t* raster) {
    for (int i = 0; i < 16; ++i) out[i] = raster[zigzag4x4[i]];
}

void unzigzag4(int16_t* raster, const int16_t* scan) {
    for (int i = 0; i < 16; ++i) raster[zigzag4x4[i]] = scan[i];
}

int decimateScore(const int16_t* scan, int count) {
    static constexpr int runScore[16] = {3, 2, 2, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    int score = 0;
    int run = 0;
    for (int i = 0; i < count; ++i) {
        if (!scan[i]) {
            ++run;
            continue;
        }
        if (std::abs(scan[i]) > 1) return 99;
        score += runScore[std::min(run, 15)];
        run = 0;
    }
    return score;
}

}

void Encoder::Impl::encodeMb(FrameJob& job, int mbx, int mby, MbCoeffs& k, SliceState& slice) {
    Frame& f = *job.recon;
    MbState& m = f.mbs[size_t(mby) * size_t(mbWidth) + size_t(mbx)];
    m = MbState{};
    MbContext ctx;
    ctx.mbx = mbx;
    ctx.mby = mby;
    if (mbx > 0) ctx.left = &m - 1;
    if (mby > 0) {
        ctx.top = &m - mbWidth;
        if (mbx > 0) ctx.topLeft = &m - mbWidth - 1;
        if (mbx < mbWidth - 1) ctx.topRight = &m - mbWidth + 1;
    }
    const int mbAvail = (ctx.left ? HasLeft : 0) | (ctx.top ? HasTop : 0) | (ctx.topRight ? HasTopRight : 0) | (ctx.topLeft ? HasTopLeft : 0);
    const int qp = job.qp;
    const int qpc = chromaQp[qp];
    const int lambda = lambdas.sad[qp];
    const uint8_t* src = job.src->luma.at(mbx * 16, mby * 16);
    const int ss = job.src->luma.stride;
    const uint8_t* srcU = job.src->cb.at(mbx * 8, mby * 8);
    const uint8_t* srcV = job.src->cr.at(mbx * 8, mby * 8);
    const int cs = job.src->cb.stride;
    uint8_t* dst = f.luma.at(mbx * 16, mby * 16);
    uint8_t* dstU = f.cb.at(mbx * 8, mby * 8);
    uint8_t* dstV = f.cr.at(mbx * 8, mby * 8);
    const int ds = f.luma.stride, dcs = f.cb.stride;
    std::memset(&k, 0, sizeof(k));
    MbWork w;

    for (int i = 0; i < 16; ++i) m.intraModes[i] = 2;
    m.qp = int8_t(qp);

    auto codeChroma = [&](bool intra) {
        int cbp = 0;
        int16_t dcLevels[2][4];
        int16_t acRaster[2][4][16];
        for (int p = 0; p < 2; ++p) {
            const uint8_t* s = p ? srcV : srcU;
            uint8_t* d = p ? dstV : dstU;
            int16_t coef[4][16];
            for (int b = 0; b < 4; ++b) forward4x4(coef[b], s + (b >> 1) * 4 * cs + (b & 1) * 4, cs, d + (b >> 1) * 4 * dcs + (b & 1) * 4, dcs);
            const int dc0 = coef[0][0], dc1 = coef[1][0], dc2 = coef[2][0], dc3 = coef[3][0];
            const int t[4] = {dc0 + dc1 + dc2 + dc3, dc0 - dc1 + dc2 - dc3, dc0 + dc1 - dc2 - dc3, dc0 - dc1 - dc2 + dc3};
            const int m6 = qpc % 6, shift = 16 + qpc / 6;
            const int mf = quantTables.mf4[m6][0];
            const int bias = (intra ? 11 : 5) << (shift - 5);
            for (int i = 0; i < 4; ++i) {
                const int a = (std::abs(t[i]) * mf + bias) >> shift;
                dcLevels[p][i] = int16_t(t[i] < 0 ? -a : a);
                if (a) cbp = std::max(cbp, 1);
            }
            for (int b = 0; b < 4; ++b) {
                coef[b][0] = 0;
                quantize4x4(acRaster[p][b], coef[b], qpc, intra, 0);
                acRaster[p][b][0] = 0;
            }
        }
        int acScore = 0;
        for (int p = 0; p < 2; ++p)
            for (int b = 0; b < 4; ++b) {
                int16_t scan[16];
                zigzag4(scan, acRaster[p][b]);
                acScore += decimateScore(scan + 1, 15);
            }
        if (!intra && acScore < 7) std::memset(acRaster, 0, sizeof(acRaster));
        for (int p = 0; p < 2; ++p)
            for (int b = 0; b < 4; ++b)
                for (int i = 1; i < 16; ++i)
                    if (acRaster[p][b][i]) cbp = 2;
        for (int p = 0; p < 2; ++p) {
            uint8_t* d = p ? dstV : dstU;
            const int c0 = dcLevels[p][0], c1 = dcLevels[p][1], c2 = dcLevels[p][2], c3 = dcLevels[p][3];
            const int f4[4] = {c0 + c1 + c2 + c3, c0 - c1 + c2 - c3, c0 + c1 - c2 - c3, c0 - c1 - c2 + c3};
            const int scale = 16 * quantTables.v4[qpc % 6][0];
            for (int i = 0; i < 4; ++i) k.chromaDc[p][i] = dcLevels[p][i];
            m.dcFlags |= uint8_t(((dcLevels[p][0] | dcLevels[p][1] | dcLevels[p][2] | dcLevels[p][3]) ? 1 : 0) << (1 + p));
            for (int b = 0; b < 4; ++b) {
                int32_t dq[16];
                dequant4x4(dq, acRaster[p][b], qpc);
                dq[0] = ((f4[b] * scale) << (qpc / 6)) >> 5;
                int16_t scan[16];
                zigzag4(scan, acRaster[p][b]);
                bool any = false;
                for (int i = 1; i < 16; ++i) {
                    k.chromaAc[p][b][i - 1] = scan[i];
                    any |= scan[i] != 0;
                }
                m.nzChroma[p][b] = cbp == 2 && any ? 1 : 0;
                bool all = dq[0] != 0 || any;
                if (all) inverse4x4(d + (b >> 1) * 4 * dcs + (b & 1) * 4, dcs, dq);
            }
        }
        if (cbp == 0) m.dcFlags &= 1;
        if (cbp < 2) std::memset(m.nzChroma, 0, sizeof(m.nzChroma));
        return cbp;
    };

    auto chooseChromaMode = [&]() {
        IntraEdges eu, ev;
        gatherEdges(f.cb, mbx * 8, mby * 8, 8, 8, mbAvail & ~HasTopRight, eu);
        gatherEdges(f.cr, mbx * 8, mby * 8, 8, 8, mbAvail & ~HasTopRight, ev);
        int best = 0, bestCost = 0x7FFFFFFF;
        for (int mode = 0; mode < 4; ++mode) {
            if (mode == 1 && !(mbAvail & HasLeft)) continue;
            if (mode == 2 && !(mbAvail & HasTop)) continue;
            if (mode == 3 && (mbAvail & (HasLeft | HasTop | HasTopLeft)) != (HasLeft | HasTop | HasTopLeft)) continue;
            uint8_t pu[64], pv[64];
            chromaPredict(pu, 8, eu.top, eu.left, eu.topLeft, mode, eu.available);
            chromaPredict(pv, 8, ev.top, ev.left, ev.topLeft, mode, ev.available);
            const int cost = satd(srcU, cs, pu, 8, 8, 8) + satd(srcV, cs, pv, 8, 8, 8) + ((lambda * (mode == 0 ? 1 : 3)) >> 8);
            if (cost < bestCost) {
                bestCost = cost;
                best = mode;
            }
        }
        chromaPredict(w.predC[0], 8, eu.top, eu.left, eu.topLeft, best, eu.available);
        chromaPredict(w.predC[1], 8, ev.top, ev.left, ev.topLeft, best, ev.available);
        return best;
    };

    IntraEdges e16;
    gatherEdges(f.luma, mbx * 16, mby * 16, 16, 16, mbAvail & ~HasTopRight, e16);
    int best16 = 2, cost16 = 0x7FFFFFFF;
    for (int mode = 0; mode < 4; ++mode) {
        if (mode == 0 && !(mbAvail & HasTop)) continue;
        if (mode == 1 && !(mbAvail & HasLeft)) continue;
        if (mode == 3 && (mbAvail & (HasLeft | HasTop | HasTopLeft)) != (HasLeft | HasTop | HasTopLeft)) continue;
        uint8_t pred[256];
        intra16Predict(pred, 16, (mbAvail & HasTop) ? e16.top : nullptr, (mbAvail & HasLeft) ? e16.left : nullptr, e16.topLeft, mode, mbAvail);
        const int cost = satd(src, ss, pred, 16, 16, 16) + ((lambda * 4) >> 8);
        if (cost < cost16) {
            cost16 = cost;
            best16 = mode;
        }
    }

    int interCost = 0x7FFFFFFF;
    Candidate inter;
    int skipX = 0, skipY = 0;
    const Frame* ref = job.ref;
    if (job.pSlice) {
        for (int i = 0; i < 4; ++i) m.ref[i] = 0;
        skipMv(ctx, m, skipX, skipY);
        int px = 0, py = 0;
        predictMv(ctx, m, 0, 0, 4, 4, 0, px, py);
        const int x0 = mbx * 16, y0 = mby * 16;
        const int minX = std::max(-24 - x0, -2048) * 4, maxX = std::min(mbWidth * 16 + 8 - x0, 2047) * 4;
        const int minY = std::max(-24 - y0, -params.maxVmv) * 4, maxY = std::min(mbHeight * 16 + 8 - y0, params.maxVmv - 1) * 4;
        auto mvCost = [&](int mx, int my) { return (lambda * (bitsSe(mx - px) + bitsSe(my - py))) >> 8; };
        auto inRange = [&](int mx, int my) { return mx >= minX && mx <= maxX && my >= minY && my <= maxY; };
        const uint8_t* refBase = ref->luma.at(x0, y0);
        const int rs = ref->luma.stride;
        Candidate fullBest;
        auto tryFull = [&](int ix, int iy) {
            if (!inRange(ix * 4, iy * 4)) return;
            const int c = sad(src, ss, refBase + iy * rs + ix, rs, 16, 16) + mvCost(ix * 4, iy * 4);
            if (c < fullBest.cost) {
                fullBest.cost = c;
                fullBest.mvx = ix;
                fullBest.mvy = iy;
            }
        };
        tryFull(0, 0);
        tryFull((px + 2) >> 2, (py + 2) >> 2);
        tryFull((skipX + 2) >> 2, (skipY + 2) >> 2);
        if (ctx.left) tryFull((ctx.left->mv[0][0] + 2) >> 2, (ctx.left->mv[0][1] + 2) >> 2);
        if (ctx.top) tryFull((ctx.top->mv[0][0] + 2) >> 2, (ctx.top->mv[0][1] + 2) >> 2);
        if (ctx.topRight) tryFull((ctx.topRight->mv[0][0] + 2) >> 2, (ctx.topRight->mv[0][1] + 2) >> 2);
        for (int iter = 0; iter < 16; ++iter) {
            const int cx = fullBest.mvx, cy = fullBest.mvy;
            static constexpr int dx[4] = {-1, 1, 0, 0}, dy[4] = {0, 0, -1, 1};
            for (int d = 0; d < 4; ++d) tryFull(cx + dx[d], cy + dy[d]);
            if (fullBest.mvx == cx && fullBest.mvy == cy) break;
        }
        Candidate sub;
        sub.mvx = fullBest.mvx * 4;
        sub.mvy = fullBest.mvy * 4;
        uint8_t pred[256];
        lumaMc(pred, 16, ref->luma, ref->half, x0, y0, sub.mvx, sub.mvy, 16, 16);
        sub.cost = satd(src, ss, pred, 16, 16, 16) + mvCost(sub.mvx, sub.mvy);
        for (int step = 2; step >= 1; step >>= 1) {
            const int cx = sub.mvx, cy = sub.mvy;
            for (int d = 0; d < 8; ++d) {
                static constexpr int dx[8] = {-1, 0, 1, -1, 1, -1, 0, 1}, dy[8] = {-1, -1, -1, 0, 0, 1, 1, 1};
                const int mx = cx + dx[d] * step, my = cy + dy[d] * step;
                if (!inRange(mx, my)) continue;
                lumaMc(pred, 16, ref->luma, ref->half, x0, y0, mx, my, 16, 16);
                const int c = satd(src, ss, pred, 16, 16, 16) + mvCost(mx, my);
                if (c < sub.cost) {
                    sub.cost = c;
                    sub.mvx = mx;
                    sub.mvy = my;
                }
            }
        }
        inter = sub;
        interCost = sub.cost + ((lambda * 2) >> 8);
    }

    int cost4 = 0x7FFFFFFF;
    int8_t modes4[16];
    if (!job.pSlice || cost16 < interCost * 2) {
        cost4 = (lambda * 8) >> 8;
        for (int b = 0; b < 16; ++b) {
            const int a = blockAvailability4(b, mbAvail);
            IntraEdges e;
            gatherEdges(f.luma, mbx * 16 + blockX[b], mby * 16 + blockY[b], 4, 4, a, e);
            const int x4 = blockX[b] >> 2, y4 = blockY[b] >> 2;
            const int raster = y4 * 4 + x4;
            int modeA = -1, modeB = -1;
            if (x4 > 0) modeA = modes4[raster - 1];
            else if (ctx.left) modeA = ctx.left->intraModes[raster + 3];
            if (y4 > 0) modeB = modes4[raster - 4];
            else if (ctx.top) modeB = ctx.top->intraModes[raster + 12];
            const int predicted = (modeA < 0 || modeB < 0) ? 2 : std::min(modeA, modeB);
            int bestMode = 2, bestCost = 0x7FFFFFFF;
            uint8_t* d = dst + blockY[b] * ds + blockX[b];
            const uint8_t* s = src + blockY[b] * ss + blockX[b];
            for (int mode = 0; mode < 9; ++mode) {
                if (!modeAllowed4(mode, a)) continue;
                uint8_t pred[16];
                intra4x4Predict(pred, 4, e.top, e.left, e.topLeft, mode, a);
                const int c = satd(s, ss, pred, 4, 4, 4) + ((lambda * (mode == predicted ? 1 : 4)) >> 8);
                if (c < bestCost) {
                    bestCost = c;
                    bestMode = mode;
                }
            }
            modes4[raster] = int8_t(bestMode);
            cost4 += bestCost;
            intra4x4Predict(d, ds, e.top, e.left, e.topLeft, bestMode, a);
            int16_t coef[16], lev[16];
            forward4x4(coef, s, ss, d, ds);
            if (quantize4x4(lev, coef, qp, true, 0)) {
                int32_t dq[16];
                dequant4x4(dq, lev, qp);
                inverse4x4(d, ds, dq);
            }
            if (job.pSlice && cost4 > std::min(cost16, interCost)) break;
        }
    }

    const bool useIntra4 = cost4 < cost16 && cost4 < interCost;
    const bool useIntra16 = !useIntra4 && cost16 < interCost;
    int cbpLuma = 0;

    if (useIntra4 || useIntra16) {
        m.intra = true;
        for (int i = 0; i < 4; ++i) m.ref[i] = -1;
        m.chromaMode = uint8_t(chooseChromaMode());
        for (int r = 0; r < 8; ++r) {
            std::memcpy(dstU + r * dcs, w.predC[0] + r * 8, 8);
            std::memcpy(dstV + r * dcs, w.predC[1] + r * 8, 8);
        }
    }

    if (useIntra4) {
        m.kind = MbI4x4;
        for (int b = 0; b < 16; ++b) {
            const int x4 = blockX[b] >> 2, y4 = blockY[b] >> 2;
            const int raster = y4 * 4 + x4;
            m.intraModes[raster] = modes4[raster];
            const int a = blockAvailability4(b, mbAvail);
            IntraEdges e;
            gatherEdges(f.luma, mbx * 16 + blockX[b], mby * 16 + blockY[b], 4, 4, a, e);
            uint8_t* d = dst + blockY[b] * ds + blockX[b];
            const uint8_t* s = src + blockY[b] * ss + blockX[b];
            intra4x4Predict(d, ds, e.top, e.left, e.topLeft, modes4[raster], a);
            int16_t coef[16], lev[16];
            forward4x4(coef, s, ss, d, ds);
            if (quantize4x4(lev, coef, qp, true, 0)) {
                zigzag4(k.luma[b], lev);
                m.nz[raster] = 1;
                cbpLuma |= 1 << (b >> 2);
                int32_t dq[16];
                dequant4x4(dq, lev, qp);
                inverse4x4(d, ds, dq);
            }
        }
    } else if (useIntra16) {
        m.kind = MbI16x16;
        m.intra16Mode = uint8_t(best16);
        intra16Predict(dst, ds, (mbAvail & HasTop) ? e16.top : nullptr, (mbAvail & HasLeft) ? e16.left : nullptr, e16.topLeft, best16, mbAvail);
        int16_t coef[16][16];
        for (int b = 0; b < 16; ++b) forward4x4(coef[b], src + blockY[b] * ss + blockX[b], ss, dst + blockY[b] * ds + blockX[b], ds);
        int dc[16];
        for (int b = 0; b < 16; ++b) dc[(blockY[b] >> 2) * 4 + (blockX[b] >> 2)] = coef[b][0];
        int t[16];
        for (int i = 0; i < 4; ++i) {
            const int* r = dc + i * 4;
            const int s01 = r[0] + r[1], d01 = r[0] - r[1], s23 = r[2] + r[3], d23 = r[2] - r[3];
            t[i * 4 + 0] = s01 + s23;
            t[i * 4 + 1] = s01 - s23;
            t[i * 4 + 2] = d01 - d23;
            t[i * 4 + 3] = d01 + d23;
        }
        int16_t dcRaster[16];
        const int m6 = qp % 6, shift = 16 + qp / 6;
        const int mf = quantTables.mf4[m6][0];
        const int bias = 11 << (shift - 5);
        for (int j = 0; j < 4; ++j) {
            const int s01 = t[j] + t[4 + j], d01 = t[j] - t[4 + j], s23 = t[8 + j] + t[12 + j], d23 = t[8 + j] - t[12 + j];
            const int y[4] = {s01 + s23, s01 - s23, d01 - d23, d01 + d23};
            for (int i = 0; i < 4; ++i) {
                const int v = y[i] / 2;
                const int a = (std::abs(v) * mf + bias) >> shift;
                dcRaster[i * 4 + j] = int16_t(v < 0 ? -a : a);
            }
        }
        zigzag4(k.lumaDc, dcRaster);
        bool anyDc = false;
        for (int i = 0; i < 16; ++i) anyDc |= dcRaster[i] != 0;
        m.dcFlags = anyDc ? 1 : 0;
        int16_t acRaster[16][16];
        bool anyAc = false;
        for (int b = 0; b < 16; ++b) {
            coef[b][0] = 0;
            quantize4x4(acRaster[b], coef[b], qp, true, 0);
            acRaster[b][0] = 0;
            for (int i = 1; i < 16; ++i) anyAc |= acRaster[b][i] != 0;
        }
        int f4[16];
        {
            int g[16];
            for (int i = 0; i < 4; ++i) {
                const int* c = nullptr;
                int row[4];
                for (int j = 0; j < 4; ++j) row[j] = dcRaster[i * 4 + j];
                c = row;
                g[i * 4 + 0] = c[0] + c[1] + c[2] + c[3];
                g[i * 4 + 1] = c[0] + c[1] - c[2] - c[3];
                g[i * 4 + 2] = c[0] - c[1] - c[2] + c[3];
                g[i * 4 + 3] = c[0] - c[1] + c[2] - c[3];
            }
            for (int j = 0; j < 4; ++j) {
                const int c0 = g[j], c1 = g[4 + j], c2 = g[8 + j], c3 = g[12 + j];
                f4[0 * 4 + j] = c0 + c1 + c2 + c3;
                f4[1 * 4 + j] = c0 + c1 - c2 - c3;
                f4[2 * 4 + j] = c0 - c1 - c2 + c3;
                f4[3 * 4 + j] = c0 - c1 + c2 - c3;
            }
        }
        const int scale = 16 * quantTables.v4[qp % 6][0];
        for (int b = 0; b < 16; ++b) {
            const int raster = (blockY[b] >> 2) * 4 + (blockX[b] >> 2);
            int32_t dq[16];
            dequant4x4(dq, acRaster[b], qp);
            const int fv = f4[raster];
            dq[0] = qp >= 36 ? (fv * scale) << (qp / 6 - 6) : (fv * scale + (1 << (5 - qp / 6))) >> (6 - qp / 6);
            if (anyAc) {
                zigzag4(k.luma[b], acRaster[b]);
                bool any = false;
                for (int i = 1; i < 16; ++i) any |= k.luma[b][i] != 0;
                m.nz[raster] = any ? 1 : 0;
            }
            inverse4x4(dst + blockY[b] * ds + blockX[b], ds, dq);
        }
        cbpLuma = anyAc ? 15 : 0;
    } else {
        m.kind = MbPL016x16;
        const int x0 = mbx * 16, y0 = mby * 16;
        for (int i = 0; i < 16; ++i) {
            m.mv[i][0] = int16_t(inter.mvx);
            m.mv[i][1] = int16_t(inter.mvy);
        }
        lumaMc(dst, ds, ref->luma, ref->half, x0, y0, inter.mvx, inter.mvy, 16, 16);
        chromaMc(dstU, dcs, ref->cb, mbx * 8, mby * 8, inter.mvx, inter.mvy, 8, 8);
        chromaMc(dstV, dcs, ref->cr, mbx * 8, mby * 8, inter.mvx, inter.mvy, 8, 8);
        const bool t8 = params.transform8 && ((mbx + mby) & 1);
        m.transform8 = t8;
        int16_t rasterLev[16][16];
        int16_t raster8[4][64];
        int score8[4] = {0, 0, 0, 0};
        if (t8) {
            for (int b8 = 0; b8 < 4; ++b8) {
                int16_t coef[64];
                const int ox = (b8 & 1) * 8, oy = (b8 >> 1) * 8;
                forward8x8(coef, src + oy * ss + ox, ss, dst + oy * ds + ox, ds);
                quantize8x8(raster8[b8], coef, qp, false);
                int16_t scan[64];
                for (int i = 0; i < 64; ++i) scan[i] = raster8[b8][zigzag8x8[i]];
                score8[b8] = decimateScore(scan, 64);
            }
        } else {
            for (int b = 0; b < 16; ++b) {
                int16_t coef[16];
                forward4x4(coef, src + blockY[b] * ss + blockX[b], ss, dst + blockY[b] * ds + blockX[b], ds);
                quantize4x4(rasterLev[b], coef, qp, false, 0);
                int16_t scan[16];
                zigzag4(scan, rasterLev[b]);
                score8[b >> 2] += decimateScore(scan, 16);
            }
        }
        int total = 0;
        for (int b8 = 0; b8 < 4; ++b8) {
            if (score8[b8] < 4) {
                score8[b8] = 0;
                if (t8) std::memset(raster8[b8], 0, sizeof(raster8[b8]));
                else std::memset(rasterLev[b8 * 4], 0, sizeof(rasterLev[0]) * 4);
            }
            total += score8[b8];
        }
        if (total < 6) {
            std::memset(raster8, 0, sizeof(raster8));
            std::memset(rasterLev, 0, sizeof(rasterLev));
        }
        for (int b8 = 0; b8 < 4; ++b8) {
            const int ox = (b8 & 1) * 8, oy = (b8 >> 1) * 8;
            if (t8) {
                bool any = false;
                for (int i = 0; i < 64; ++i) any |= raster8[b8][i] != 0;
                if (!any) continue;
                cbpLuma |= 1 << b8;
                for (int i = 0; i < 64; ++i) k.luma8[b8][i] = raster8[b8][zigzag8x8[i]];
                for (int s = 0; s < 4; ++s) m.nz[(oy / 4 + (s >> 1)) * 4 + ox / 4 + (s & 1)] = 1;
                int32_t dq[64];
                dequant8x8(dq, raster8[b8], qp);
                inverse8x8(dst + oy * ds + ox, ds, dq);
            } else {
                for (int s = 0; s < 4; ++s) {
                    const int b = b8 * 4 + s;
                    bool any = false;
                    for (int i = 0; i < 16; ++i) any |= rasterLev[b][i] != 0;
                    if (!any) continue;
                    cbpLuma |= 1 << b8;
                    zigzag4(k.luma[b], rasterLev[b]);
                    m.nz[(blockY[b] >> 2) * 4 + (blockX[b] >> 2)] = 1;
                    int32_t dq[16];
                    dequant4x4(dq, rasterLev[b], qp);
                    inverse4x4(dst + blockY[b] * ds + blockX[b], ds, dq);
                }
            }
        }
        if (!cbpLuma) m.transform8 = false;
    }

    const int cbpChroma = codeChroma(m.intra);
    m.cbp = uint8_t(cbpLuma | (cbpChroma << 4));
    if (!m.intra) {
        int px = 0, py = 0;
        predictMv(ctx, m, 0, 0, 4, 4, 0, px, py);
        k.mvd[0][0] = int16_t(inter.mvx - px);
        k.mvd[0][1] = int16_t(inter.mvy - py);
        const uint8_t ax = uint8_t(std::min(std::abs(inter.mvx - px), 64)), ay = uint8_t(std::min(std::abs(inter.mvy - py), 64));
        for (int i = 0; i < 16; ++i) {
            m.mvd[i][0] = ax;
            m.mvd[i][1] = ay;
        }
        if (m.cbp == 0 && inter.mvx == skipX && inter.mvy == skipY) {
            m.kind = MbPSkip;
            m.skip = true;
            std::memset(m.mvd, 0, sizeof(m.mvd));
        }
    }
    if (m.cbp == 0 && m.kind != MbI16x16) m.qp = int8_t(slice.lastQp);
    m.qpDelta = int8_t(m.qp - slice.lastQp);
    slice.lastQp = m.qp;
    if (m.kind == MbI4x4)
        for (int i = 0; i < 16; ++i) m.intraModes[i] = modes4[i];
}

void Encoder::Impl::encodeFrame(FrameJob& job) {
    Frame& f = *job.recon;
    f.readyRows.store(0);
    BitWriter h;
    h.ue(0);
    h.ue(job.pSlice ? 5 : 7);
    h.ue(0);
    h.put(uint32_t(job.frameNum), params.frameNumBits);
    if (job.idr) h.ue(uint32_t(job.idrId));
    if (job.pSlice) {
        h.put(0, 1);
        h.put(0, 1);
    }
    if (job.idr) {
        h.put(0, 1);
        h.put(0, 1);
    } else {
        h.put(0, 1);
    }
    if (job.pSlice) h.ue(0);
    h.se(job.qp - 26);
    h.ue(0);
    h.se(0);
    h.se(0);
    h.alignOnes();
    std::vector<uint8_t> rbsp = std::move(h.bytes);
    Cabac cabac;
    cabac.start(job.pSlice ? 1 : 0, job.qp, &rbsp);
    SliceState slice;
    slice.lastQp = job.qp;
    MbCoeffs k;
    const int total = mbWidth * mbHeight;
    for (int mby = 0; mby < mbHeight; ++mby) {
        for (int mbx = 0; mbx < mbWidth; ++mbx) {
            encodeMb(job, mbx, mby, k, slice);
            MbContext ctx;
            const MbState& m = f.mbs[size_t(mby) * size_t(mbWidth) + size_t(mbx)];
            if (mbx > 0) ctx.left = &m - 1;
            if (mby > 0) ctx.top = &m - mbWidth;
            SliceState writeState = slice;
            writeMacroblock(cabac, ctx, m, k, job.pSlice, slice, params.transform8);
            (void)writeState;
            const int index = mby * mbWidth + mbx;
            cabac.terminate(index == total - 1 ? 1 : 0);
        }
        if (mby > 0) deblockRow(f, mby - 1, mbWidth, 0, 0);
    }
    deblockRow(f, mbHeight - 1, mbWidth, 0, 0);
    cabac.finish();
    job.nal = nalUnit(job.pSlice ? 2 : 3, job.idr ? 5 : 1, rbsp);
    finishFrame(f);
}

void Encoder::Impl::finishFrame(Frame& f) {
    f.luma.extendRows(0, f.luma.height);
    f.cb.extendRows(0, f.cb.height);
    f.cr.extendRows(0, f.cr.height);
    halfPlanes(f.luma, f.half, -(f.luma.pad - 4), f.luma.height + f.luma.pad - 4);
    f.publish(mbHeight);
}

Encoder::Encoder() : impl(new Impl) {}
Encoder::~Encoder() = default;

bool Encoder::open(const Config& config, std::string* error) {
    auto fail = [&](const char* text) {
        if (error) *error = text;
        return false;
    };
    if (config.width < 16 || config.height < 16 || config.width % 2 || config.height % 2 || config.width > 8192 || config.height > 8192)
        return fail("the H.264 encoder needs an even size from 16x16 to 8192x8192");
    static std::once_flag tables;
    std::call_once(tables, buildQuantTables);
    Impl& e = *impl;
    e.config = config;
    e.mbWidth = (config.width + 15) / 16;
    e.mbHeight = (config.height + 15) / 16;
    e.params.mbWidth = e.mbWidth;
    e.params.mbHeight = e.mbHeight;
    e.writeHeaders();
    for (auto& f : e.frames) {
        f = std::make_unique<Frame>();
        f->make(e.mbWidth, e.mbHeight);
    }
    e.source.make(e.mbWidth, e.mbHeight);
    return true;
}

bool Encoder::encode(const uint8_t* const planes[3], const size_t strides[3], int64_t pts, const std::function<void(Packet&&)>& sink) {
    Impl& e = *impl;
    e.loadSource(planes, strides);
    FrameJob job;
    job.src = &e.source;
    const bool idr = !e.haveRef || e.framesSinceIdr >= std::max(1, e.config.keyInterval);
    if (idr) {
        e.framesSinceIdr = 0;
        e.frameNum = 0;
    }
    job.idr = idr;
    job.pSlice = !idr;
    job.recon = e.frames[e.current].get();
    job.ref = idr ? nullptr : e.frames[1 - e.current].get();
    job.qp = e.config.qp;
    job.frameNum = e.frameNum;
    job.idrId = e.idrId;
    e.encodeFrame(job);
    if (idr) e.idrId = (e.idrId + 1) & 1;
    e.frameNum = (e.frameNum + 1) % (1 << e.params.frameNumBits);
    ++e.framesSinceIdr;
    ++e.frameCount;
    if (e.config.recon) e.config.recon(job.recon->luma, job.recon->cb, job.recon->cr);
    Packet p;
    p.data.resize(4);
    const uint32_t size = uint32_t(job.nal.size());
    p.data[0] = uint8_t(size >> 24);
    p.data[1] = uint8_t(size >> 16);
    p.data[2] = uint8_t(size >> 8);
    p.data[3] = uint8_t(size);
    p.data.insert(p.data.end(), job.nal.begin(), job.nal.end());
    p.pts = pts;
    p.dts = pts;
    p.sync = idr;
    sink(std::move(p));
    e.current = 1 - e.current;
    e.haveRef = true;
    return true;
}

bool Encoder::finish(const std::function<void(Packet&&)>&) { return true; }

std::vector<uint8_t> Encoder::avcConfig() const { return buildAvcConfig({impl->sps}, {impl->pps}); }

}

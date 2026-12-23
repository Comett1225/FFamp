#include "audio_codec.h"
#include "bits.h"
#include "readers.h"
#include <algorithm>
#include <memory>

namespace absent {

namespace {

const int16_t kStep[89] = {7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130,
    143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066,
    2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350,
    22385, 24623, 27086, 29794, 32767};
const int8_t kMove[4][16] = {{-1, 2}, {-1, -1, 2, 4}, {-1, -1, -1, -1, 2, 4, 6, 8}, {-1, -1, -1, -1, -1, -1, -1, -1, 1, 2, 4, 6, 8, 10, 13, 16}};
const int64_t kBlock = 4096;
const int kHead = 22;

struct FlashDecoder : PacketDecoder {
    void reset() override {}

    void feed(const std::vector<uint8_t>& packet, std::vector<float>& out) override {
        if (packet.empty()) return;
        BitReader in(packet.data(), packet.size());
        const int bits = int(in.read(2)) + 2;
        const int sign = 1 << (bits - 1);
        int64_t frames = flashAdpcmFrames(channels, bits - 2, packet.size());
        while (frames > 0) {
            int value[2] = {0, 0}, index[2] = {0, 0};
            for (int c = 0; c < channels; ++c) {
                value[c] = int16_t(in.read(16));
                index[c] = std::min<int>(int(in.read(6)), 88);
                out.push_back(float(value[c]) / 32768.0f);
            }
            const int64_t run = std::min(frames, kBlock);
            for (int64_t i = 1; i < run; ++i) {
                for (int c = 0; c < channels; ++c) {
                    const int delta = int(in.read(bits));
                    int step = kStep[index[c]], change = 0;
                    for (int k = sign >> 1; k; k >>= 1) {
                        if (delta & k) change += step;
                        step >>= 1;
                    }
                    change += step;
                    value[c] = std::clamp(delta & sign ? value[c] - change : value[c] + change, -32768, 32767);
                    index[c] = std::clamp(index[c] + kMove[bits - 2][delta & (sign - 1)], 0, 88);
                    out.push_back(float(value[c]) / 32768.0f);
                }
            }
            frames -= run;
        }
    }

    bool counts(Reader&, const Track& track, std::vector<int64_t>& out) override {
        for (const Sample& s : track.samples) out.push_back(s.duration);
        return true;
    }
};

}

int64_t flashAdpcmFrames(int channels, int code, uint64_t bytes) {
    if (channels < 1 || !bytes || bytes > (uint64_t(1) << 24)) return 0;
    const int64_t bits = int64_t(bytes) * 8 - 2, each = (code + 2) * channels, head = kHead * channels;
    const int64_t block = head + each * (kBlock - 1), whole = bits / block, rest = bits % block;
    return whole * kBlock + (rest >= head ? 1 + (rest - head) / each : 0);
}

std::unique_ptr<PacketDecoder> openFlashAudio(const Track& track, std::string* error) {
    if (track.codec != fourcc("swfa") || track.channels < 1 || track.channels > 2 || track.sampleRate < 1) {
        if (error) *error = "this Flash sound codec is not decoded";
        return nullptr;
    }
    auto decoder = std::make_unique<FlashDecoder>();
    decoder->rate = track.sampleRate;
    decoder->channels = track.channels;
    decoder->stateless = true;
    return decoder;
}

}

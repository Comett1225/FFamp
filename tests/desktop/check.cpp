#include "absent/encoders.h"
#include "absent/media.h"
#include "own_video.h"
#include "../../tools/cli.h"
#include "soft_video.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>

namespace {

using namespace absent;
using cli::specOf;

std::atomic<int> packetsDecoded{0};
std::atomic<int> deadAfter{-1};
std::atomic<int> pause{0};

struct PretendGpu : SoftDecoder {
    std::unique_ptr<SoftDecoder> inner;
    int calls = 0;

    const char* name() const override { return "pretend-gpu"; }
    bool drainKeepsState() const override { return false; }
    bool weavesFields() const override { return inner->weavesFields(); }
    bool decode(const uint8_t* data, size_t size, int64_t stamp, const PictureSink& sink) override {
        ++packetsDecoded;
        if (pause) std::this_thread::sleep_for(std::chrono::milliseconds(pause));
        if (deadAfter >= 0 && ++calls > deadAfter) return true;
        inner->decode(data, size, stamp, sink);
        return true;
    }
    bool drain(const PictureSink& sink) override { return inner->drain(sink); }
    void reset() override { inner->reset(); }
};

struct HurtReader : Reader {
    std::unique_ptr<Reader> inner;
    std::vector<Track> list;
    int hurt = -1;
    int most = 0;
    const VideoDecoder* decoder = nullptr;

    const char* format() const override { return "hurt"; }
    const std::vector<Track>& tracks() const override { return list; }
    bool read(const Track& track, uint32_t index, uint8_t* out) override {
        if (decoder) most = std::max(most, int(decoder->fed()) - packetsDecoded);
        if (!inner->read(track, index, out)) return false;
        if (int(index) == hurt) memset(out, 0, track.samples[index].size);
        return true;
    }
};

bool say(const char* name, bool ok) {
    printf("%s  desktop layer: %s\n", ok ? "PASS" : "FAIL", name);
    return ok;
}

std::unique_ptr<HurtReader> open(const std::string& path, int hurt) {
    auto reader = std::make_unique<HurtReader>();
    reader->inner = Reader::open(path);
    const Track* video = reader->inner ? reader->inner->first(Kind::Video) : nullptr;
    if (!video) return nullptr;
    reader->list = {*video};
    reader->hurt = hurt;
    packetsDecoded = 0;
    return reader;
}

bool leading(const std::string& fixture, const std::string& path) {
    auto source = Reader::open(fixture);
    const Track* from = source ? source->first(Kind::Video) : nullptr;
    auto writer = from ? Writer::open(path) : nullptr;
    const int track = writer ? writer->add(specOf(*from)) : -1;
    if (track < 0) return false;
    const uint8_t broken[8] = {0, 0, 0, 4, 0x41, 0x9A, 0x55, 0xAA};
    std::vector<uint8_t> packet;
    for (uint32_t i = 0; i < from->samples.size(); ++i) {
        const Sample& s = from->samples[i];
        packet.resize(s.size);
        const int64_t late = 3 * int64_t(s.duration);
        if (!source->read(*from, i, packet.data()) || !writer->write(track, packet.data(), packet.size(), s.pts + late, s.dts + (i ? late : 0), s.duration, s.sync)) return false;
        for (int k = 2; !i && k; --k) if (!writer->write(track, broken, sizeof broken, s.pts + late - k * int64_t(s.duration), s.dts + 3 - k, s.duration, false)) return false;
    }
    if (!writer->finish()) return false;
    auto reader = open(path, -1);
    auto decoder = reader ? VideoDecoder::open(*reader, reader->list[0]) : nullptr;
    if (!decoder) return false;
    for (uint32_t i : {0u, 1u, 2u, 3u, decoder->frames() - 1}) if (!decoder->frame(i)) return false;
    return strcmp(decoder->backend(), "pretend-gpu") == 0;
}

bool dead(const std::string& fixture) {
    auto reader = open(fixture, -1);
    auto decoder = reader ? VideoDecoder::open(*reader, reader->list[0]) : nullptr;
    if (!decoder) return false;
    deadAfter = 20;
    bool ok = true;
    for (uint32_t i = 0; ok && i < decoder->frames(); ++i) ok = bool(decoder->frame(i));
    deadAfter = -1;
    return ok && strcmp(decoder->backend(), "pretend-gpu") != 0;
}

bool damaged(const std::string& fixture) {
    auto reader = open(fixture, -1);
    if (!reader || reader->list[0].syncs.size() < 2) return false;
    const Track& track = reader->list[0];
    reader->hurt = int(track.syncs.back()) + 5;
    auto decoder = VideoDecoder::open(*reader, track, nullptr, true);
    if (!decoder) return false;
    bool ok = true;
    for (uint32_t i = track.syncs.back() - 3; ok && i < decoder->frames(); ++i) ok = bool(decoder->frame(i));
    printf("%llu packets decoded, %zu in the file\n", static_cast<unsigned long long>(decoder->fed()), track.samples.size());
    return ok && decoder->fed() <= 2 * track.samples.size() + 20;
}

bool bounded(const std::string& fixture) {
    auto reader = open(fixture, -1);
    if (!reader) return false;
    Track& track = reader->list[0];
    track.syncs = {0};
    for (Sample& s : track.samples) s.sync = &s == &track.samples[0];
    auto decoder = VideoDecoder::open(*reader, track);
    if (!decoder || decoder->frames() < 60) return false;
    packetsDecoded = int(decoder->fed());
    reader->decoder = decoder.get();
    pause = 1;
    const bool ok = bool(decoder->frame(decoder->frames() - 1));
    pause = 0;
    printf("%d packets waiting at most\n", reader->most);
    return ok && reader->most <= 40;
}

bool interrupted(const std::string& fixture) {
    auto reader = open(fixture, -1);
    if (!reader) return false;
    Track& track = reader->list[0];
    track.syncs = {0};
    for (Sample& s : track.samples) s.sync = &s == &track.samples[0];
    auto decoder = VideoDecoder::open(*reader, track);
    if (!decoder) return false;
    pause = 20;
    Frame jumped;
    std::thread jump([&] { jumped = decoder->frame(decoder->frames() - 1); });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    decoder->interrupt(true);
    const auto asked = std::chrono::steady_clock::now();
    jump.join();
    const double waited = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - asked).count();
    pause = 0;
    const bool refused = !jumped && !decoder->frame(0);
    decoder->interrupt(false);
    printf("the jump ended %.0f ms after the interruption\n", waited);
    return refused && waited < 200 && decoder->frame(7) && decoder->frame(decoder->frames() - 1);
}

}

namespace absent {

std::unique_ptr<SoftDecoder> openStillDecoder(std::string*) { return nullptr; }

std::unique_ptr<SoftDecoder> openPlatformVideo(const Track&, const std::vector<uint8_t>& config, const StreamShape&, std::string* error) {
    auto gpu = std::make_unique<PretendGpu>();
    gpu->inner = openH264(config, error);
    return gpu;
}

}

int main(int count, char** args) {
    if (count < 3) return 2;
    const std::string fixture = args[1], folder = args[2];
    bool ok = say("a clip that starts with undecodable leading pictures stays on the GPU decoder", leading(fixture, folder + "/desktop_leading.mkv"));
    ok = say("a GPU decoder that stops giving pictures is replaced by the software decoder", dead(fixture)) && ok;
    ok = say("a damaged picture does not decode the groups before it again", damaged(fixture)) && ok;
    ok = say("a jump in a long group keeps few packets in memory", bounded(fixture)) && ok;
    ok = say("a running jump can be interrupted from another thread and the decoder goes on afterwards", interrupted(fixture)) && ok;
    return ok ? 0 : 1;
}

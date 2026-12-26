#include "absent/media.h"
#include "read_common.h"
#include "readers.h"
#include <cstdio>
#include <cstring>
#include <mutex>
#include "portable.h"

namespace absent {

namespace {

enum class Sniffed { Unknown, Mp4, Matroska, Ogg, Wave, RawAudio, TransportStream, Avi, Caf };

Sniffed sniff(const uint8_t* b, size_t n) {
    auto at = [&](size_t i, const char* text) { size_t k = strlen(text); return n >= i + k && memcmp(b + i, text, k) == 0; };
    if (at(4, "ftyp") || at(4, "moov") || at(4, "mdat") || at(4, "free") || at(4, "wide") || at(4, "skip")) return Sniffed::Mp4;
    if (n >= 4 && b[0] == 0x1A && b[1] == 0x45 && b[2] == 0xDF && b[3] == 0xA3) return Sniffed::Matroska;
    if (at(0, "OggS")) return Sniffed::Ogg;
    if ((at(0, "RIFF") || at(0, "RF64") || at(0, "BW64")) && at(8, "WAVE")) return Sniffed::Wave;
    if (at(0, "RIFF") && (at(8, "AVI ") || at(8, "AVIX"))) return Sniffed::Avi;
    if (at(0, "caff")) return Sniffed::Caf;
    if (at(0, "#!AMR")) return Sniffed::RawAudio;
    if (at(0, ".snd") || (at(0, "riff\x2E\x91\xCF\x11") && at(24, "wave"))) return Sniffed::Wave;
    if (at(0, "FORM") && (at(8, "AIFF") || at(8, "AIFC"))) return Sniffed::Wave;
    if (n >= 189 && b[0] == 0x47 && b[188] == 0x47 && (n < 377 || b[376] == 0x47)) return Sniffed::TransportStream;
    if (n >= 389 && b[4] == 0x47 && b[196] == 0x47 && b[388] == 0x47) return Sniffed::TransportStream;
    if (n >= 205 && b[0] == 0x47 && b[204] == 0x47) return Sniffed::TransportStream;
    if (at(0, "fLaC") || at(0, "ID3") || at(0, "TTA1")) return Sniffed::RawAudio;
    if (n >= 2 && b[0] == 0xFF && (b[1] & 0xE0) == 0xE0) return Sniffed::RawAudio;
    if (n >= 2 && b[0] == 0x0B && b[1] == 0x77) return Sniffed::RawAudio;
    return Sniffed::Unknown;
}

const std::map<std::string, std::string> kNoTags;

struct Indexed {
    std::mutex lock;
    std::unique_ptr<Reader> owner;
    FileReader* file = nullptr;
};

class SharedReader : public Reader {
public:
    const char* format() const override { return index->owner->format(); }
    const std::vector<Track>& tracks() const override { return index->owner->tracks(); }
    const std::map<std::string, std::string>& tags() const override { return index->owner->tags(); }
    const std::vector<uint8_t>& attachedPicture() const override { return index->owner->attachedPicture(); }
    double statedSeconds() const override { return index->owner->statedSeconds(); }
    bool read(const Track& track, uint32_t sample, uint8_t* out) override {
        return borrowed([&](Reader& r) { return r.read(track, sample, out); });
    }
    bool readHead(const Track& track, uint32_t sample, uint8_t* out, size_t count) override {
        return borrowed([&](Reader& r) { return r.readHead(track, sample, out, count); });
    }
    bool readAlpha(const Track& track, uint32_t sample, std::vector<uint8_t>& out) override {
        return borrowed([&](Reader& r) { return r.readAlpha(track, sample, out); });
    }

    std::shared_ptr<Indexed> index;
    Source source;

private:
    template <class F>
    bool borrowed(F use) {
        std::lock_guard<std::mutex> hold(index->lock);
        index->file->source.swap(source);
        const bool done = use(*index->owner);
        index->file->source.swap(source);
        return done;
    }
};

std::unique_ptr<Reader> openShared(const std::string& path, std::string* error, std::unique_ptr<Reader> (*open)(const std::string&, std::string*)) {
    auto shared = std::make_unique<SharedReader>();
    shared->index = std::static_pointer_cast<Indexed>(sharedIndex(path, IndexKind::Reader, [&]() -> std::shared_ptr<void> {
        auto made = std::make_shared<Indexed>();
        made->owner = open(path, error);
        if (!made->owner) return nullptr;
        made->file = static_cast<FileReader*>(made->owner.get());
        made->file->source.swap(shared->source);
        return made;
    }));
    if (!shared->index) return nullptr;
    if (shared->source.ready() || shared->source.open(path)) return shared;
    if (error) *error = "cannot open file";
    return nullptr;
}

}

const std::map<std::string, std::string>& Reader::tags() const { return kNoTags; }

double Reader::statedSeconds() const { return -1; }

const std::vector<uint8_t>& Reader::attachedPicture() const {
    static const std::vector<uint8_t> none;
    return none;
}

bool Reader::readAlpha(const Track&, uint32_t, std::vector<uint8_t>&) { return false; }

bool Reader::readHead(const Track& track, uint32_t index, uint8_t* out, size_t count) {
    if (index >= track.samples.size() || count > track.samples[index].size) return false;
    std::vector<uint8_t> whole(track.samples[index].size);
    if (!read(track, index, whole.data())) return false;
    std::copy_n(whole.begin(), count, out);
    return true;
}

const Track* Reader::first(Kind kind) const {
    for (const Track& t : tracks()) if (t.kind == kind && !t.samples.empty()) return &t;
    return nullptr;
}

const Track* Reader::pick(Kind kind, int index) const {
    if (index < 0) return first(kind);
    if (size_t(index) >= tracks().size()) return nullptr;
    const Track& t = tracks()[size_t(index)];
    return t.kind == kind && !t.samples.empty() ? &t : nullptr;
}

std::unique_ptr<Reader> Reader::open(const std::string& path, std::string* error) {
    FILE* file = openRead(path);
    if (!file) {
        if (error) *error = "cannot open file";
        return nullptr;
    }
    uint8_t head[400] = {};
    size_t n = fread(head, 1, sizeof head, file);
    fclose(file);
    if (n >= 4 && memcmp(head, "DKIF", 4) == 0) return openIvf(path, error);
    if (n >= 32 && memcmp(head, "wvpk", 4) == 0) return openShared(path, error, openWavpack);
    if (n >= 14 && memcmp(head, "\0\0\1\xBA", 4) == 0) return openProgramStream(path, error);
    if (n >= 16 && memcmp(head, "\x06\x0E\x2B\x34\x02\x05\x01\x01\x0D\x01\x02\x01\x01\x02", 14) == 0) return openShared(path, error, openMxf);
    if (n >= 400 && memcmp(head, "\x1F\x07\0", 3) == 0 && (head[3] & 0x7F) == 0x3F && head[80] >> 5 == 1 && head[240] >> 5 == 2) return openTape(path, error);
    if (n >= 8 && memcmp(head, "\x89PNG", 4) == 0)
        if (auto reader = openApng(path)) return reader;
    if (n >= 9 && memcmp(head, "FLV", 3) == 0 && head[3] < 5) return openShared(path, error, openFlv);
    static const uint8_t windowsMedia[16] = {0x30, 0x26, 0xB2, 0x75, 0x8E, 0x66, 0xCF, 0x11, 0xA6, 0xD9, 0x00, 0xAA, 0x00, 0x62, 0xCE, 0x6C};
    if (n >= 16 && memcmp(head, windowsMedia, 16) == 0) return openShared(path, error, openAsf);
    switch (sniff(head, n)) {
        case Sniffed::Mp4: return Mp4Reader::open(path, error);
        case Sniffed::Matroska: return openShared(path, error, openMatroska);
        case Sniffed::Ogg: return openShared(path, error, openOgg);
        case Sniffed::Wave: return openWave(path, error);
        case Sniffed::RawAudio: return openShared(path, error, openRawAudio);
        case Sniffed::TransportStream: return openTransportStream(path, error);
        case Sniffed::Avi: return openShared(path, error, openAvi);
        case Sniffed::Caf: return openCaf(path, error);
        case Sniffed::Unknown: break;
    }
    if (auto reader = openPlainVideo(path)) return reader;
    if (auto reader = openShared(path, nullptr, openRawAudio)) return reader;
    if (error) *error = "file format not recognised";
    return nullptr;
}

}

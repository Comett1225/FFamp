#include "audio_codec.h"
#include "read_common.h"
#include "readers.h"
#include <algorithm>
#include <cstring>

namespace absent {

namespace {

const uint32_t kWhole = 0x1800;
const uint32_t kMostFrames = 150000;

struct Block {
    uint32_t size = 0;
    uint32_t frames = 0;
    uint32_t flags = 0;
};

bool blockAt(Source& source, uint64_t at, Block& out) {
    if (source.size() < 32 || at > source.size() - 32) return false;
    const uint8_t* h = source.view(at, 32);
    if (!h || memcmp(h, "wvpk", 4) != 0) return false;
    const uint32_t stated = le32(h + 4);
    if (stated < 24 || stated > (1u << 24) || stated + uint64_t(8) > source.size() - at) return false;
    out.size = stated - 24;
    out.frames = le32(h + 20);
    out.flags = le32(h + 24);
    return true;
}

void apeTags(Source& source, Tags& tags, std::vector<uint8_t>& cover) {
    static const char* const names[][2] = {{"title", "title"}, {"artist", "artist"}, {"album", "album"}, {"year", "date"}, {"genre", "genre"}, {"comment", "comment"},
        {"track", "track"}, {"copyright", "copyright"}, {"composer", "composer"}, {"album artist", "album_artist"}};
    uint64_t end = source.size();
    std::vector<uint8_t> foot;
    if (end >= 160 && source.load(end - 128, 3, foot, 3) && memcmp(foot.data(), "TAG", 3) == 0) end -= 128;
    if (end < 32 || !source.load(end - 32, 32, foot, 32) || memcmp(foot.data(), "APETAGEX", 8) != 0) return;
    const uint32_t size = le32(foot.data() + 12);
    std::vector<uint8_t> items;
    if (size < 32 || size > end || !source.load(end - size, size - 32, items, 32u << 20)) return;
    size_t at = 0;
    for (uint32_t count = le32(foot.data() + 16); count-- && items.size() - at > 8;) {
        const uint32_t length = le32(items.data() + at), flags = le32(items.data() + at + 4);
        at += 8;
        const uint8_t* key = items.data() + at;
        const uint8_t* zero = static_cast<const uint8_t*>(memchr(key, 0, items.size() - at));
        if (!zero) return;
        std::string name(key, zero);
        at += name.size() + 1;
        if (length > items.size() - at) return;
        const uint8_t* value = items.data() + at;
        at += length;
        for (char& c : name) c = c >= 'A' && c <= 'Z' ? char(c + 32) : c;
        if ((flags & 6) == 2) {
            const uint8_t* picture = name.compare(0, 9, "cover art") == 0 && length ? static_cast<const uint8_t*>(memchr(value, 0, length)) : nullptr;
            if (picture && cover.empty()) cover.assign(picture + 1, value + length);
        } else if ((flags & 6) == 0) {
            for (const auto& known : names)
                if (name == known[0] && !tags.count(known[1])) tags[known[1]] = std::string(value, value + length);
        }
    }
}

class WavpackReader : public FileReader {
public:
    bool read(const Track& track, uint32_t index, uint8_t* out) override {
        if (index >= track.samples.size()) return false;
        const Sample& s = track.samples[index];
        uint64_t at = s.offset;
        size_t done = 0;
        Block block;
        while (done < s.size) {
            if (!blockAt(source, at, block)) return false;
            const bool whole = (block.flags & kWhole) == kWhole;
            const size_t head = (done ? 8 : 12) + (whole ? 0 : 4);
            if (block.size + uint64_t(head) > s.size - done) return false;
            const uint8_t* h = source.view(at, 32);
            if (!h) return false;
            if (!done) memcpy(out, h + 20, 4);
            memcpy(out + done + (done ? 0 : 4), h + 24, 8);
            if (!whole)
                for (int k = 0; k < 4; ++k) out[done + head - 4 + size_t(k)] = uint8_t(block.size >> (8 * k));
            if (!source.read(at + 32, out + done + head, block.size)) return false;
            done += head + block.size;
            at += 32 + uint64_t(block.size);
        }
        return true;
    }
};

}

std::unique_ptr<Reader> openWavpack(const std::string& path, std::string* error) {
    auto fail = [&](const char* text) {
        if (error) *error = text;
        return nullptr;
    };
    auto reader = std::make_unique<WavpackReader>();
    Source& source = reader->source;
    if (!source.open(path)) return fail("cannot open file");
    reader->name = "wv";
    Track track;
    track.id = 1;
    track.kind = Kind::Audio;
    track.codec = track.configType = fourcc("wvpk");
    int64_t time = 0;
    uint64_t at = 0;
    Block block;
    while (true) {
        if (!blockAt(source, at, block)) {
            at = at < source.size() ? source.find(at + 1, source.size(), reinterpret_cast<const uint8_t*>("wvpk"), 4) : source.size();
            if (at >= source.size()) break;
            continue;
        }
        if (!block.frames || block.frames > kMostFrames || !(block.flags & 0x800)) {
            at += 32 + uint64_t(block.size);
            continue;
        }
        if (track.samples.empty()) {
            const uint8_t* h = source.view(at, 32);
            if (!h) break;
            track.config.assign(h + 8, h + 10);
            track.bits = int(block.flags & 3) * 8 + 8;
            track.floating = block.flags & 0x80;
        }
        Sample s;
        s.offset = at;
        s.duration = block.frames;
        s.pts = s.dts = time;
        s.sync = true;
        uint64_t size = 4;
        bool complete = false;
        Block next = block;
        do {
            size += 8 + ((next.flags & kWhole) == kWhole ? 0 : 4) + uint64_t(next.size);
            at += 32 + uint64_t(next.size);
            complete = next.flags & 0x1000;
        } while (!complete && size < (1u << 26) && blockAt(source, at, next) && next.frames == s.duration && !(next.flags & 0x800));
        if (!complete) continue;
        s.size = uint32_t(size);
        time += s.duration;
        track.samples.push_back(s);
    }
    if (track.samples.empty()) return fail("no sound frames in this file");
    std::vector<uint8_t> first(track.samples[0].size);
    if (!reader->read(track, 0, first.data())) return fail("cannot read the first audio packet");
    auto decoder = openWavpackAudio(track, first, error);
    if (!decoder) return nullptr;
    track.sampleRate = decoder->rate;
    track.channels = decoder->channels;
    track.channelMask = decoder->layout;
    track.timescale = uint32_t(track.sampleRate);
    if (track.sampleRate < 1) return fail("WavPack block not understood");
    apeTags(source, reader->found, reader->cover);
    indexTrack(track);
    reader->list.push_back(std::move(track));
    return reader;
}

const char* openTta(FileReader& reader, uint64_t at) {
    Source& source = reader.source;
    reader.name = "tta";
    Track track;
    if (source.size() - at < 26 || !source.load(at, 22, track.config, 22)) return "file is too short";
    const uint8_t* c = track.config.data();
    track.id = 1;
    track.kind = Kind::Audio;
    track.codec = track.configType = fourcc("TTA1");
    track.channels = int(le16(c + 6));
    track.bits = int(le16(c + 8));
    const uint32_t rate = le32(c + 10), total = le32(c + 14);
    if (rate < 1 || rate > 0x7FFFFF || !total) return "TTA layout not supported";
    track.sampleRate = int(rate);
    track.timescale = rate;
    const uint32_t length = uint32_t(uint64_t(rate) * 256 / 245);
    const uint64_t count = (uint64_t(total) + length - 1) / length;
    at += 22;
    std::vector<uint8_t> table;
    if (count * 4 + 4 > source.size() - at || !source.load(at, count * 4, table, count * 4)) return "TTA file without its frame table";
    at += count * 4 + 4;
    for (uint64_t i = 0; i < count; ++i) {
        const uint32_t size = le32(table.data() + i * 4);
        if (size < 4 || size > source.size() - at) break;
        Sample s;
        s.offset = at;
        s.size = size;
        s.pts = s.dts = int64_t(i * length);
        s.duration = uint32_t(std::min<uint64_t>(length, total - i * length));
        s.sync = true;
        at += size;
        track.samples.push_back(s);
    }
    if (track.samples.empty()) return "no sound frames in this file";
    apeTags(source, reader.found, reader.cover);
    id3v1(source, reader.found);
    indexTrack(track);
    reader.list.push_back(std::move(track));
    return nullptr;
}

}

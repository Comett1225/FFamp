#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace absent {

class NvFruc {
public:
    virtual ~NvFruc() = default;
    virtual bool interpolate(const uint8_t* previous, double previousTime, const uint8_t* current, double currentTime,
                             double middleTime, std::vector<uint8_t>& out) = 0;
};

bool nvFrucAvailable();
std::unique_ptr<NvFruc> openNvFruc(int width, int height, std::string* error);

}

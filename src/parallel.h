#pragma once
#include <cstddef>
#include <functional>

namespace absent {

int workerLimit();
int workerCores();

class QuietWork {
public:
    explicit QuietWork(int limit);
    ~QuietWork();
    QuietWork(const QuietWork&) = delete;
    QuietWork& operator=(const QuietWork&) = delete;

private:
    int before;
};

size_t parallelWidth();
int encoderThreads();
void parallelFor(size_t count, const std::function<void(size_t)>& job);

}

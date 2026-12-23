#pragma once
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <string>

#ifdef _WIN32
#define fseeko _fseeki64
#define ftello _ftelli64
#endif

namespace absent {

FILE* openFile(const std::string& path, const char* mode);
void removeFile(const std::string& path);
bool renameFile(const std::string& from, const std::string& to);
std::string systemProblem();
bool sameFile(const std::string& a, const std::string& b);
int64_t fileBytes(const std::string& path);

struct FileMark {
    uint64_t volume = 0;
    uint64_t file = 0;
    uint64_t bytes = 0;
    int64_t changed = 0;
    bool operator==(const FileMark&) const = default;
};
bool fileMark(const std::string& path, FileMark& mark);

bool utcParts(time_t seconds, struct tm& parts);

}

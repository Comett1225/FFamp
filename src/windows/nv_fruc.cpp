#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "nv_fruc.h"

#include <windows.h>

#include <cstring>
#include <mutex>

namespace absent {
namespace {

using NvFrucHandle = void*;

constexpr int kResourceCuda = 0;
constexpr int kSurfaceNv12 = 0;
constexpr int kCudaResourceDevicePtr = 0;

struct NvFrucFrameData {
    void* frame = nullptr;
    double timestamp = 0;
    size_t surfacePitch = 0;
    void* repeated = nullptr;
    uint32_t reserved[32] = {};
};

union NvFrucSyncWait {
    struct { uint64_t fence; } fenceWait;
    struct { uint64_t render; uint64_t interpolated; } mutexWait;
};

union NvFrucSyncSignal {
    struct { uint64_t fence; } fenceSignal;
    struct { uint64_t render; uint64_t interpolated; } mutexSignal;
};

struct NvFrucProcessIn {
    NvFrucFrameData input;
    uint32_t skipWarp : 1;
    NvFrucSyncWait wait;
    uint32_t reserved[32] = {};
};

struct NvFrucProcessOut {
    NvFrucFrameData output;
    NvFrucSyncSignal signal;
    uint32_t reserved[32] = {};
};

struct NvFrucCreateParam {
    uint32_t width = 0;
    uint32_t height = 0;
    void* device = nullptr;
    int resourceType = kResourceCuda;
    int surfaceFormat = kSurfaceNv12;
    int cudaResourceType = kCudaResourceDevicePtr;
    uint32_t reserved[32] = {};
};

struct NvFrucRegisterParam {
    void* resources[10] = {};
    void* fence = nullptr;
    uint32_t count = 0;
};

struct NvFrucUnregisterParam {
    void* resources[10] = {};
    uint32_t count = 0;
};

using CreateFn = int (*)(const NvFrucCreateParam*, NvFrucHandle*);
using RegisterFn = int (*)(NvFrucHandle, const NvFrucRegisterParam*);
using UnregisterFn = int (*)(NvFrucHandle, const NvFrucUnregisterParam*);
using ProcessFn = int (*)(NvFrucHandle, const NvFrucProcessIn*, NvFrucProcessOut*);
using DestroyFn = int (*)(NvFrucHandle);

struct FrucApi {
    HMODULE library = nullptr;
    CreateFn create = nullptr;
    RegisterFn registerResource = nullptr;
    UnregisterFn unregisterResource = nullptr;
    ProcessFn process = nullptr;
    DestroyFn destroy = nullptr;

    ~FrucApi() {
        if (library) FreeLibrary(library);
    }

    template <typename T>
    T find(const char* first, const char* second) {
        auto symbol = reinterpret_cast<T>(GetProcAddress(library, first));
        if (!symbol) symbol = reinterpret_cast<T>(GetProcAddress(library, second));
        return symbol;
    }

    bool load() {
        library = LoadLibraryA("NvOFFRUC.dll");
        if (!library) library = LoadLibraryA("NvFRUC.dll");
        if (!library) return false;
        create = find<CreateFn>("NvOFFRUCCreate", "NvFRUCCreate");
        registerResource = find<RegisterFn>("NvOFFRUCRegisterResource", "NvFRUCRegisterResource");
        unregisterResource = find<UnregisterFn>("NvOFFRUCUnregisterResource", "NvFRUCUnregisterResource");
        process = find<ProcessFn>("NvOFFRUCProcess", "NvFRUCProcess");
        destroy = find<DestroyFn>("NvOFFRUCDestroy", "NvFRUCDestroy");
        return create && registerResource && unregisterResource && process && destroy;
    }
};

using CudaContext = void*;
using CudaDevicePtr = unsigned long long;
using CudaResult = int;

constexpr int kCudaSuccess = 0;

struct CudaApi {
    HMODULE library = nullptr;
    CudaResult (*init)(unsigned int) = nullptr;
    CudaResult (*createContext)(CudaContext*, unsigned int, int) = nullptr;
    CudaResult (*destroyContext)(CudaContext) = nullptr;
    CudaResult (*pushContext)(CudaContext) = nullptr;
    CudaResult (*popContext)(CudaContext*) = nullptr;
    CudaResult (*alloc)(CudaDevicePtr*, size_t) = nullptr;
    CudaResult (*free)(CudaDevicePtr) = nullptr;
    CudaResult (*copyToDevice)(CudaDevicePtr, const void*, size_t) = nullptr;
    CudaResult (*copyFromDevice)(void*, CudaDevicePtr, size_t) = nullptr;

    ~CudaApi() {
        if (library) FreeLibrary(library);
    }

    template <typename T>
    T find(const char* first, const char* second) {
        auto symbol = reinterpret_cast<T>(GetProcAddress(library, first));
        if (!symbol) symbol = reinterpret_cast<T>(GetProcAddress(library, second));
        return symbol;
    }

    bool load() {
        library = LoadLibraryA("nvcuda.dll");
        if (!library) return false;
        init = find<decltype(init)>("cuInit", "cuInit");
        createContext = find<decltype(createContext)>("cuCtxCreate_v2", "cuCtxCreate");
        destroyContext = find<decltype(destroyContext)>("cuCtxDestroy_v2", "cuCtxDestroy");
        pushContext = find<decltype(pushContext)>("cuCtxPushCurrent_v2", "cuCtxPushCurrent");
        popContext = find<decltype(popContext)>("cuCtxPopCurrent_v2", "cuCtxPopCurrent");
        alloc = find<decltype(alloc)>("cuMemAlloc_v2", "cuMemAlloc");
        free = find<decltype(free)>("cuMemFree_v2", "cuMemFree");
        copyToDevice = find<decltype(copyToDevice)>("cuMemcpyHtoD_v2", "cuMemcpyHtoD");
        copyFromDevice = find<decltype(copyFromDevice)>("cuMemcpyDtoH_v2", "cuMemcpyDtoH");
        return init && createContext && destroyContext && pushContext && popContext && alloc && free && copyToDevice && copyFromDevice;
    }
};

std::mutex& cudaStartLock() {
    static std::mutex lock;
    return lock;
}

bool startCuda(const CudaApi& cuda) {
    static bool started = false;
    static bool ok = false;
    std::lock_guard<std::mutex> hold(cudaStartLock());
    if (!started) {
        ok = cuda.init(0) == kCudaSuccess;
        started = true;
    }
    return ok;
}

bool probe() {
    FrucApi api;
    if (!api.load()) return false;
    CudaApi cuda;
    if (!cuda.load() || !startCuda(cuda)) return false;
    CudaContext context = nullptr;
    if (cuda.createContext(&context, 0, 0) != kCudaSuccess) return false;
    NvFrucCreateParam param;
    param.width = 64;
    param.height = 64;
    NvFrucHandle handle = nullptr;
    const bool ok = api.create(&param, &handle) == 0;
    if (handle) api.destroy(handle);
    CudaContext popped = nullptr;
    cuda.popContext(&popped);
    cuda.destroyContext(context);
    return ok;
}

bool available() {
    static bool value = probe();
    return value;
}

struct NvFrucImpl : NvFruc {
    CudaApi cuda;
    FrucApi api;
    CudaContext context = nullptr;
    CudaDevicePtr previous = 0;
    CudaDevicePtr current = 0;
    CudaDevicePtr middle = 0;
    NvFrucHandle handle = nullptr;
    int width = 0;
    int height = 0;
    size_t bytes = 0;

    ~NvFrucImpl() override {
        if (handle) {
            NvFrucUnregisterParam unregister;
            unregister.resources[0] = reinterpret_cast<void*>(previous);
            unregister.resources[1] = reinterpret_cast<void*>(current);
            unregister.resources[2] = reinterpret_cast<void*>(middle);
            unregister.count = 3;
            api.unregisterResource(handle, &unregister);
            api.destroy(handle);
        }
        if (context) {
            cuda.pushContext(context);
            if (middle) cuda.free(middle);
            if (current) cuda.free(current);
            if (previous) cuda.free(previous);
            CudaContext popped = nullptr;
            cuda.popContext(&popped);
            cuda.destroyContext(context);
        }
    }

    bool open(int w, int h, std::string* error) {
        width = w;
        height = h;
        bytes = size_t(w) * (size_t(h) + size_t(h) / 2);
        if (!api.load()) {
            if (error) *error = "NvOFFRUC is not installed";
            return false;
        }
        if (!cuda.load() || !startCuda(cuda)) {
            if (error) *error = "CUDA is not available for NvOFFRUC";
            return false;
        }
        if (cuda.createContext(&context, 0, 0) != kCudaSuccess) {
            if (error) *error = "CUDA context for NvOFFRUC failed";
            return false;
        }
        cuda.pushContext(context);
        if (cuda.alloc(&previous, bytes) != kCudaSuccess || cuda.alloc(&current, bytes) != kCudaSuccess ||
            cuda.alloc(&middle, bytes) != kCudaSuccess) {
            if (error) *error = "NvOFFRUC CUDA frames failed";
            return false;
        }
        NvFrucCreateParam param;
        param.width = uint32_t(w);
        param.height = uint32_t(h);
        if (api.create(&param, &handle) != 0) {
            if (error) *error = "the GPU has no Optical Flow engine";
            return false;
        }
        NvFrucRegisterParam registration;
        registration.resources[0] = reinterpret_cast<void*>(previous);
        registration.resources[1] = reinterpret_cast<void*>(current);
        registration.resources[2] = reinterpret_cast<void*>(middle);
        registration.count = 3;
        if (api.registerResource(handle, &registration) != 0) {
            if (error) *error = "NvOFFRUC refused its frames";
            return false;
        }
        return true;
    }

    bool upload(CudaDevicePtr target, const uint8_t* frame) {
        return cuda.copyToDevice(target, frame, bytes) == kCudaSuccess;
    }

    bool download(CudaDevicePtr source, std::vector<uint8_t>& out) {
        out.resize(bytes);
        return cuda.copyFromDevice(out.data(), source, bytes) == kCudaSuccess;
    }

    bool start(const uint8_t* frame, double timestamp) override {
        if (!handle) {
            problem = "no NvOFFRUC session";
            return false;
        }
        if (!upload(previous, frame)) {
            problem = "uploading the first frame failed";
            return false;
        }
        bool repeated = false;
        NvFrucProcessIn input;
        NvFrucProcessOut output;
        input.input.frame = reinterpret_cast<void*>(previous);
        input.input.timestamp = timestamp;
        input.input.surfacePitch = size_t(width);
        output.output.frame = reinterpret_cast<void*>(middle);
        output.output.timestamp = timestamp;
        output.output.surfacePitch = size_t(width);
        output.output.repeated = &repeated;
        const int status = api.process(handle, &input, &output);
        if (status != 0) {
            problem = "the first process returned " + std::to_string(status);
            return false;
        }
        seeded = true;
        useCurrent = true;
        return true;
    }

    bool next(const uint8_t* frame, double timestamp, double middleTime, std::vector<uint8_t>& out) override {
        if (!handle || !seeded) {
            problem = "interpolation was not started";
            return false;
        }
        CudaDevicePtr target = useCurrent ? current : previous;
        if (!upload(target, frame)) {
            problem = "uploading a frame failed";
            return false;
        }
        useCurrent = !useCurrent;
        bool repeated = false;
        NvFrucProcessIn input;
        NvFrucProcessOut output;
        input.input.frame = reinterpret_cast<void*>(target);
        input.input.timestamp = timestamp;
        input.input.surfacePitch = size_t(width);
        output.output.frame = reinterpret_cast<void*>(middle);
        output.output.timestamp = middleTime;
        output.output.surfacePitch = size_t(width);
        output.output.repeated = &repeated;
        const int status = api.process(handle, &input, &output);
        if (status != 0) {
            problem = "process returned " + std::to_string(status);
            return false;
        }
        if (!download(middle, out)) {
            problem = "downloading the interpolated frame failed";
            return false;
        }
        return true;
    }

    const std::string& error() const override { return problem; }

    bool seeded = false;
    bool useCurrent = true;
    std::string problem;
};

}

bool nvFrucAvailable() {
    return available();
}

std::unique_ptr<NvFruc> openNvFruc(int width, int height, std::string* error) {
    if (width <= 0 || height <= 0 || (width & 1) || (height & 1)) return nullptr;
    auto fruc = std::make_unique<NvFrucImpl>();
    if (!fruc->open(width, height, error)) return nullptr;
    return fruc;
}

}

#pragma once

#include <cstdint>

namespace we {

inline constexpr uint32_t kVirtualWidth = 1920;
inline constexpr uint32_t kVirtualHeight = 1080;
inline constexpr uint32_t kMaxPrimitives = 4096;
inline constexpr uint32_t kMaxThreads = 32;
inline constexpr uint32_t kVolatileGlobalCount = 1867;
inline constexpr uint32_t kNonVolatileGlobalCount = 2060;
inline constexpr uint32_t kTotalGlobalCount = kVolatileGlobalCount + kNonVolatileGlobalCount;
inline constexpr uint32_t kGlobalSaveExactBytes = 1065347;

enum class DomainId : uint16_t {
    kUnknown = 0,
    kGraph = 1,
    kBgm = 2,
    kVoice = 3,
    kSe = 4,
    kPatch = 5,
};

enum class NvsgType : uint8_t {
    kBgr24 = 0,
    kBgra32 = 1,
    kBgra32MultiFrame = 2,
    kGrayscaleMask8 = 3,
    kBinaryGaijiMask = 4,
};

enum class StatusCode : int32_t {
    kOk = 0,
    kInvalidArgument = 1,
    kNotFound = 2,
    kCorruptFormat = 3,
    kIoError = 4,
    kUnsupported = 5,
};

struct ColorRgba {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    uint8_t a = 255;
};

struct RectI {
    int32_t x = 0;
    int32_t y = 0;
    int32_t w = 0;
    int32_t h = 0;
};

}  // namespace we

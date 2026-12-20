#pragma once
#include "JackpotProtocol.h"

namespace orcs
{
constexpr uint32_t TIME_WINDOW_MS = 60000;

inline bool parseTimeReply(const uint8_t *data, size_t size, const char *nonce, uint32_t &utc)
{
    if (!data || size >= 100 || std::strlen(nonce) != 32)
        return false;
    const char *p = reinterpret_cast<const char *>(data), *end = p + size;
    uint64_t value = 0;
    if (!takeLiteral(p, end, "JPT1;NONCE=") || !takeLiteral(p, end, nonce) || !takeLiteral(p, end, ";UTC=") ||
        !takeNumber(p, end, value) || p != end || value < 1600000000 || value > UINT32_MAX - 60)
        return false;
    utc = uint32_t(value);
    return true;
}
} // namespace orcs

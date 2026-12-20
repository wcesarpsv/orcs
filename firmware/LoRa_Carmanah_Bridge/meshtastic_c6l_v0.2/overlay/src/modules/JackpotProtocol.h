#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

namespace orcs
{
constexpr uint32_t SENDER = 0x92560428;
constexpr uint32_t RECEIVER = 0xf115b064;
constexpr uint32_t MAX_VALIDITY = 300;
constexpr uint32_t PANEL_HOLD_MS = 6UL * 60 * 60 * 1000;

struct Jackpot {
    uint16_t values[3] = {};
    uint32_t generated = 0;
    uint32_t expires = 0;
    uint64_t sequence = 0;
};

inline bool takeLiteral(const char *&p, const char *end, const char *literal)
{
    const size_t length = std::strlen(literal);
    if (size_t(end - p) < length || std::memcmp(p, literal, length))
        return false;
    p += length;
    return true;
}

inline bool takeNumber(const char *&p, const char *end, uint64_t &value)
{
    if (p == end || *p < '0' || *p > '9')
        return false;
    value = 0;
    while (p != end && *p >= '0' && *p <= '9') {
        const unsigned digit = unsigned(*p++ - '0');
        if (value > (std::numeric_limits<uint64_t>::max() - digit) / 10)
            return false;
        value = value * 10 + digit;
    }
    return true;
}

inline bool parseJackpot(const uint8_t *data, size_t size, Jackpot &out)
{
    if (!data || size == 0 || size >= 200)
        return false;
    const char *p = reinterpret_cast<const char *>(data), *end = p + size;
    uint64_t numbers[6] = {};
    const char *labels[] = {"JP1;RJone=", ";RJtwo=", ";RJthree=", ";GEN=", ";EXP=", ";SEQ="};
    for (size_t i = 0; i < 6; ++i)
        if (!takeLiteral(p, end, labels[i]) || !takeNumber(p, end, numbers[i]))
            return false;
    if (p != end || numbers[0] < 1 || numbers[0] > 200 || numbers[1] < 1 || numbers[1] > 200 || numbers[2] > 200 ||
        numbers[3] > UINT32_MAX || numbers[4] > UINT32_MAX || numbers[5] == 0)
        return false;
    out = {{uint16_t(numbers[0]), uint16_t(numbers[1]), uint16_t(numbers[2])},
           uint32_t(numbers[3]),
           uint32_t(numbers[4]),
           numbers[5]};
    return true;
}

inline const char *freshnessError(const Jackpot &value, uint32_t now)
{
    if (now < 1600000000)
        return "CLOCK_UNSET";
    if (value.expires <= value.generated || value.expires - value.generated > MAX_VALIDITY)
        return "INVALID_TTL";
    if (value.expires <= now)
        return "EXPIRED";
    if (value.generated > now)
        return value.generated - now <= 30 ? nullptr : "CLOCK_BEHIND";
    return now - value.generated <= MAX_VALIDITY ? nullptr : "OLD_DATA";
}

inline bool isFresh(const Jackpot &value, uint32_t now)
{
    return freshnessError(value, now) == nullptr;
}

inline bool authorizedEnvelope(uint32_t from, uint32_t to, uint32_t local, bool encrypted, bool viaMqtt, size_t keySize)
{
    return from == SENDER && to == RECEIVER && local == RECEIVER && encrypted && !viaMqtt && keySize == 32;
}
} // namespace orcs

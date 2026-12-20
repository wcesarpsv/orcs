#pragma once
#define ORCS_JACKPOT_BRIDGE 1
#define M5STACK_UNITC6L 1
#define HAS_SCREEN 0
#define IRAM_ATTR
#define LOG_INFO(...) ((void)0)
#define LOG_WARN(...) ((void)0)
#define LOG_ERROR(...) ((void)0)
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <sys/time.h>
#include <vector>
inline uint32_t fakeMs = 0, fakeUtc = 0;
inline uint32_t millis()
{
    return fakeMs;
}
struct meshtastic_MeshPacket {
    uint32_t from = 0, to = 0, id = 0, hop_limit = 0, channel = 0;
    bool pki_encrypted = false, via_mqtt = false, want_ack = false;
    struct {
        size_t size = 0;
        uint8_t bytes[32] = {};
    } public_key;
    struct {
        struct {
            size_t size = 0;
            uint8_t bytes[240] = {};
        } payload;
    } decoded;
};
enum class ProcessMessage { CONTINUE };
constexpr int meshtastic_PortNum_TEXT_MESSAGE_APP = 1, RX_SRC_LOCAL = 1;
struct SinglePortModule {
    SinglePortModule(const char *, int) {}
    virtual ~SinglePortModule() = default;
    virtual ProcessMessage handleReceived(const meshtastic_MeshPacket &) = 0;
    virtual bool wantUIFrame() { return false; }
    meshtastic_MeshPacket *allocDataPacket() { return new meshtastic_MeshPacket; }
};
namespace concurrency
{
struct Lock {};
struct LockGuard {
    explicit LockGuard(Lock *) {}
};
struct OSThread {
    OSThread(const char *, int) {}
    virtual int32_t runOnce() = 0;
};
} // namespace concurrency
struct Preferences {
    static inline std::map<std::string, std::vector<uint8_t>> data;
    bool begin(const char *, bool) { return true; }
    size_t getBytesLength(const char *k) { return data[k].size(); }
    size_t getBytes(const char *k, void *out, size_t n)
    {
        if (data[k].size() != n)
            return 0;
        std::memcpy(out, data[k].data(), n);
        return n;
    }
    size_t putBytes(const char *k, const void *v, size_t n)
    {
        data[k] = std::vector<uint8_t>((const uint8_t *)v, (const uint8_t *)v + n);
        return n;
    }
    uint64_t getULong64(const char *k, uint64_t d)
    {
        uint64_t v = d;
        getBytes(k, &v, sizeof(v));
        return v;
    }
    size_t putULong64(const char *k, uint64_t v) { return putBytes(k, &v, sizeof(v)); }
};
struct MockService {
    std::vector<meshtastic_MeshPacket> sent;
    void sendToMesh(meshtastic_MeshPacket *p, int, bool)
    {
        sent.push_back(*p);
        delete p;
    }
};
inline MockService mockService;
inline auto *service = &mockService;
struct MockNodeDB {
    uint32_t getNodeNum() { return 0xf115b064; }
};
inline MockNodeDB mockNodeDB;
inline auto *nodeDB = &mockNodeDB;
enum RTCQuality { RTCQualityDevice = 1, RTCQualityNTP = 3 };
enum RTCSetResult { RTCSetResultSuccess = 1 };
inline uint32_t getValidTime(RTCQuality)
{
    return fakeUtc;
}
inline RTCSetResult perhapsSetRTC(RTCQuality, const timeval *tv, bool)
{
    fakeUtc = tv->tv_sec;
    return RTCSetResultSuccess;
}
struct Throttle {
    static bool isWithinTimespanMs(uint32_t last, uint32_t span) { return uint32_t(fakeMs - last) < span; }
};
using esp_err_t = int;
constexpr int ESP_OK = 0;
struct esp_ieee802154_frame_info_t {};
using esp_ieee802154_tx_error_t = int;
inline unsigned radioTransmits = 0;
inline int esp_ieee802154_enable()
{
    return 0;
}
inline int esp_ieee802154_set_promiscuous(bool)
{
    return 0;
}
inline int esp_ieee802154_set_rx_when_idle(bool)
{
    return 0;
}
inline int esp_ieee802154_set_channel(int)
{
    return 0;
}
inline int esp_ieee802154_set_panid(int)
{
    return 0;
}
inline int esp_ieee802154_set_short_address(int)
{
    return 0;
}
inline int esp_ieee802154_receive()
{
    return 0;
}
inline void esp_ieee802154_receive_handle_done(const uint8_t *) {}
inline int esp_ieee802154_transmit(const uint8_t *, bool)
{
    ++radioTransmits;
    return 0;
}
inline void esp_fill_random(void *p, size_t n)
{
    static uint8_t counter = 0;
    std::memset(p, ++counter, n);
}

#include "JackpotBridgeModule.h"
#include <cassert>
#include <iostream>

extern "C" void esp_ieee802154_transmit_done(const uint8_t *, const uint8_t *, esp_ieee802154_frame_info_t *);
struct Bridge : JackpotBridgeModule {
    using JackpotBridgeModule::handleReceived;
    using JackpotBridgeModule::runOnce;
};
meshtastic_MeshPacket message(const std::string &text)
{
    meshtastic_MeshPacket p;
    p.from = orcs::SENDER;
    p.to = orcs::RECEIVER;
    p.pki_encrypted = true;
    p.public_key.size = 32;
    std::memset(p.public_key.bytes, 42, 32);
    p.decoded.payload.size = text.size();
    std::memcpy(p.decoded.payload.bytes, text.data(), text.size());
    return p;
}
std::string jackpot(uint32_t generated, uint64_t sequence)
{
    return "JP1;RJone=70;RJtwo=20;RJthree=10;GEN=" + std::to_string(generated) + ";EXP=" + std::to_string(generated + 300) +
           ";SEQ=" + std::to_string(sequence);
}
void complete(Bridge &b)
{
    esp_ieee802154_transmit_done(nullptr, nullptr, nullptr);
    b.runOnce();
}
void initialize(Bridge &b)
{
    b.handleReceived(message("JPT1;GET"));
    b.runOnce();
    const auto &p = mockService.sent.back();
    std::string challenge((const char *)p.decoded.payload.bytes, p.decoded.payload.size);
    b.handleReceived(message(challenge + ";UTC=1797796191"));
    b.runOnce();
}
void scenario(bool renew, uint32_t start)
{
    Preferences::data.clear();
    mockService.sent.clear();
    radioTransmits = 0;
    fakeMs = start;
    fakeUtc = 0;
    Bridge b;
    initialize(b);
    const uint32_t utc = fakeUtc;
    b.handleReceived(message(jackpot(utc, 1)));
    b.runOnce();
    assert(radioTransmits == 1);
    complete(b);
    fakeMs = start + 1500;
    b.runOnce();
    assert(radioTransmits == 2);
    complete(b);
    fakeMs = start + 3000;
    b.runOnce();
    assert(radioTransmits == 3);
    complete(b);
    fakeMs = start + 300001;
    fakeUtc = utc + 301;
    b.runOnce();
    assert(radioTransmits == 4);
    complete(b);
    uint32_t accepted = start;
    if (renew) {
        fakeMs = start + 5 * 60 * 60 * 1000;
        fakeUtc = utc + 5 * 60 * 60;
        b.handleReceived(message(jackpot(fakeUtc, 2)));
        b.runOnce();
        complete(b);
        accepted = fakeMs;
    }
    // Expired and replayed packets must never renew the local six-hour lease.
    fakeMs = accepted + orcs::PANEL_HOLD_MS - 1;
    fakeUtc = utc + 50000;
    b.handleReceived(message(jackpot(utc, 3)));
    b.handleReceived(message(jackpot(fakeUtc, renew ? 2 : 1)));
    const unsigned before = radioTransmits;
    b.runOnce();
    assert(radioTransmits == before + 1);
    complete(b);
    fakeMs = accepted + orcs::PANEL_HOLD_MS;
    const unsigned stopped = radioTransmits;
    b.runOnce();
    assert(radioTransmits == stopped);
    fakeMs += 10000;
    b.runOnce();
    assert(radioTransmits == stopped);
    // A fresh accepted snapshot restarts output after the six-hour stop.
    b.handleReceived(message(jackpot(fakeUtc, 4)));
    b.runOnce();
    assert(radioTransmits == stopped + 1);
    complete(b);
}
int main()
{
    scenario(false, 20000);
    scenario(true, 20000);
    scenario(false, 0xffff0000u);
    std::cout << "PASS: output after message expiry, exact six-hour stop, valid renewal, rejected/replayed packets, recovery and "
                 "millis rollover\n";
}

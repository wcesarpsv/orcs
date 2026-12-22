#include "JackpotBridgeModule.h"
#include <cassert>
#include <iostream>

struct Bridge : JackpotBridgeModule {
    using JackpotBridgeModule::handleReceived;
    using JackpotBridgeModule::runOnce;
};
meshtastic_MeshPacket message(const std::string &text, uint8_t key = 42)
{
    meshtastic_MeshPacket p;
    p.from = orcs::SENDER;
    p.to = orcs::RECEIVER;
    p.pki_encrypted = true;
    p.public_key.size = 32;
    std::memset(p.public_key.bytes, key, 32);
    p.decoded.payload.size = text.size();
    std::memcpy(p.decoded.payload.bytes, text.data(), text.size());
    return p;
}
std::string lastText()
{
    const auto &p = mockService.sent.back();
    assert(p.to == orcs::SENDER && p.pki_encrypted && p.public_key.size == 32);
    return std::string((const char *)p.decoded.payload.bytes, p.decoded.payload.size);
}
std::string challenge(Bridge &b)
{
    b.handleReceived(message("JPT1;GET"));
    b.runOnce();
    auto s = lastText();
    assert(s.rfind("JPT1;NONCE=", 0) == 0);
    return s;
}
int main()
{
    fakeMs = 20000;
    Bridge b;
    auto p = message("JPT1;GET");
    p.pki_encrypted = false;
    b.handleReceived(p);
    b.runOnce();
    assert(mockService.sent.empty());
    auto req = challenge(b);
    b.handleReceived(message(req + ";UTC=1797796191", 43));
    assert(fakeUtc == 0);
    fakeMs += 60000;
    b.handleReceived(message(req + ";UTC=1797796191"));
    assert(fakeUtc == 0);
    req = challenge(b);
    b.handleReceived(message(req + ";UTC=1797796191"));
    b.runOnce();
    assert(fakeUtc == 1797796191 && lastText().rfind("JPT1ACK;", 0) == 0);
    b.handleReceived(message(req + ";UTC=1797796200"));
    assert(fakeUtc == 1797796191);
    auto jp = "JP1;RJone=70;RJtwo=20;RJthree=10;GEN=1797796180;EXP=1797796480;SEQ=123";
    b.handleReceived(message(jp));
    b.runOnce();
    assert(radioTransmits == 1);
    // Simulate a cold boot, retaining only NVS identity and sequence.
    fakeUtc = 0;
    fakeMs = 20000;
    mockService.sent.clear();
    radioTransmits = 0;
    Bridge rebooted;
    rebooted.handleReceived(message(jp));
    rebooted.runOnce();
    assert(radioTransmits == 0);
    rebooted.runOnce();
    req = lastText();
    assert(req.rfind("JPT1;NONCE=", 0) == 0);
    rebooted.handleReceived(message(req + ";UTC=1797796191", 43));
    assert(fakeUtc == 0);
    rebooted.handleReceived(message(req + ";UTC=1797796191"));
    rebooted.runOnce();
    assert(fakeUtc == 1797796191);
    rebooted.handleReceived(message(jp));
    rebooted.runOnce();
    assert(radioTransmits == 0);
    auto fresh = "JP1;RJone=80;RJtwo=14;RJthree=14;GEN=1797796180;EXP=1797796480;SEQ=124";
    rebooted.handleReceived(message(fresh));
    rebooted.runOnce();
    assert(radioTransmits == 1);
    fakeUtc = 0;
    fakeMs = 0xfffffff0u;
    mockService.sent.clear();
    Bridge rollover;
    req = challenge(rollover);
    fakeMs = 20;
    rollover.handleReceived(message(req + ";UTC=1797796191"));
    rollover.runOnce();
    assert(fakeUtc == 1797796191);
    std::cout << "PASS: real bridge cold boot, automatic clock request, key checks, timeout, single-use reply, sequence "
                 "persistence and Carmanah start\n";
}

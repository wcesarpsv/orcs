#include "BenchProtocol.h"
#include "DirectRadioFrame.h"
#include "JackpotProtocol.h"
#include <cassert>
#include <cstring>
#include <iostream>
#include <string>

static bool parse(const std::string &text, orcs::Jackpot &out)
{
    return orcs::parseJackpot(reinterpret_cast<const uint8_t *>(text.data()), text.size(), out);
}

int main()
{
    const std::string valid = "JP1;RJone=70;RJtwo=20;RJthree=10;GEN=1797097066;"
                              "EXP=1797097366;SEQ=1797097085752933600";
    orcs::Jackpot packet;
    assert(parse(valid, packet));
    assert(packet.values[0] == 70 && packet.values[1] == 20 && packet.values[2] == 10);
    assert(packet.sequence == 1797097085752933600ULL);
    assert(orcs::isFresh(packet, 1797097085));
    assert(!orcs::isFresh(packet, 0));
    assert(!orcs::isFresh(packet, packet.expires));
    assert(!orcs::isFresh(packet, packet.generated - 31));
    assert(std::strcmp(orcs::freshnessError(packet, packet.generated - 31), "CLOCK_BEHIND") == 0);
    assert(std::strcmp(orcs::freshnessError(packet, packet.expires), "EXPIRED") == 0);
    assert(std::strcmp(orcs::freshnessError(packet, 0), "CLOCK_UNSET") == 0);
    assert(orcs::isFresh(packet, packet.generated - 30));
    auto invalid = packet;
    invalid.expires = invalid.generated + 301;
    assert(std::strcmp(orcs::freshnessError(invalid, invalid.generated), "INVALID_TTL") == 0);
    assert(!orcs::isFresh(invalid, invalid.generated));
    invalid.expires = invalid.generated;
    assert(!orcs::isFresh(invalid, invalid.generated));
    assert(!parse(valid + ";garbage", packet));
    assert(!parse(valid + std::string(1, '\0'), packet));
    for (size_t length = 0; length < valid.size(); ++length) {
        // A truncated sequence can still be valid, so only test the fixed prefix.
        if (length <= valid.find("SEQ=") + 4)
            assert(!parse(valid.substr(0, length), packet));
    }
    for (const char *bad :
         {"JP1;RJone=0;RJtwo=20;RJthree=10;GEN=1;EXP=2;SEQ=1", "JP1;RJone=-1;RJtwo=20;RJthree=10;GEN=1;EXP=2;SEQ=1",
          "JP1;RJone=70;RJtwo=201;RJthree=10;GEN=1;EXP=2;SEQ=1", "JP1;RJone=70;RJtwo=20;RJthree=201;GEN=1;EXP=2;SEQ=1",
          "JP1;RJone=70;RJtwo=20;RJthree=10;GEN=4294967296;EXP=2;SEQ=1",
          "JP1;RJone=70;RJtwo=20;RJthree=10;GEN=1;EXP=4294967296;SEQ=1",
          "JP1;RJone=70;RJtwo=20;RJthree=10;GEN=1;EXP=2;SEQ=18446744073709551616",
          "JP1;RJone=70;RJtwo=20;RJthree=10;GEN=1;EXP=2;SEQ=0"})
        assert(!parse(bad, packet));
    assert(parse("JP1;RJone=1;RJtwo=200;RJthree=0;GEN=1;EXP=2;SEQ=18446744073709551615", packet));
    assert(packet.values[2] == 0 && packet.sequence == UINT64_MAX);
    assert(orcs::authorizedEnvelope(orcs::SENDER, orcs::RECEIVER, orcs::RECEIVER, true, false, 32));
    assert(!orcs::authorizedEnvelope(orcs::SENDER + 1, orcs::RECEIVER, orcs::RECEIVER, true, false, 32));
    assert(!orcs::authorizedEnvelope(orcs::SENDER, 0xffffffff, orcs::RECEIVER, true, false, 32));
    assert(!orcs::authorizedEnvelope(orcs::SENDER, orcs::RECEIVER, orcs::SENDER, true, false, 32));
    assert(!orcs::authorizedEnvelope(orcs::SENDER, orcs::RECEIVER, orcs::RECEIVER, false, false, 32));
    assert(!orcs::authorizedEnvelope(orcs::SENDER, orcs::RECEIVER, orcs::RECEIVER, true, true, 32));
    assert(!orcs::authorizedEnvelope(orcs::SENDER, orcs::RECEIVER, orcs::RECEIVER, true, false, 0));
    char message[48];
    assert(benchBuildRJ("one", 35, message, sizeof(message)));
    assert(std::strcmp(message, ":0e6cRJone$35;") == 0);
    uint8_t frame[128];
    assert(buildDirectRadioFrame(message, 7, frame, sizeof(frame)));
    const uint8_t golden[] = {0x1b, 0x61, 0x88, 0x07, 0x32, 0x33, 0,   0,   1,   0,   0x10, 0,   ':', '0',
                              'e',  '6',  'c',  'R',  'J',  'o',  'n', 'e', '$', '3', '5',  ';', 0,   0};
    assert(std::memcmp(frame, golden, sizeof(golden)) == 0);
    assert(!benchBuildRJ("four", 35, message, sizeof(message)));
    assert(!buildDirectRadioFrame("test", 1, frame, 4));
    std::cout << "PASS: actual received payload, freshness, ranges, malformed "
                 "data, overflow, authorization and golden Carmanah frame\n";
}


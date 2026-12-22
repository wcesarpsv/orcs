#include "JackpotTimeProtocol.h"
#include <cassert>
#include <string>

int main()
{
    const char *nonce = "0123456789ABCDEF0123456789ABCDEF";
    const std::string prefix = std::string("JPT1;NONCE=") + nonce + ";UTC=";
    uint32_t utc = 0;
    auto parse = [&](const std::string &s) {
        return orcs::parseTimeReply(reinterpret_cast<const uint8_t *>(s.data()), s.size(), nonce, utc);
    };
    assert(parse(prefix + "1797796191") && utc == 1797796191);
    assert(!parse(prefix + "0"));
    assert(!parse(prefix + "1599999999"));
    assert(!parse(prefix + "4294967296"));
    assert(!parse(prefix + "18446744073709551616"));
    assert(!parse(prefix + "1797796191;extra"));
    assert(!parse(prefix + "-1"));
    assert(!parse(prefix));
    assert(!parse(std::string("JPT1;NONCE=FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF;UTC=1797796191")));
    assert(!parse(std::string("JPT1;NONCE=0123456789ABCDEF;UTC=1797796191")));
    std::string embedded = prefix + "1797796191";
    embedded.push_back('\0');
    assert(!parse(embedded));
    assert(!orcs::parseTimeReply(nullptr, 0, nonce, utc));
}

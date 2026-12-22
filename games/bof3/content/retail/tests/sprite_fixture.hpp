#pragma once

#include <cstddef>
#include <vector>

inline std::vector<std::byte> sprite_fixture() {
    using std::byte;
    std::vector<byte> bytes(125);
    bytes[0] = byte{16};
    bytes[4] = byte{32};
    bytes[8] = byte{100};
    bytes[12] = byte{116};
    bytes[16] = byte{4};
    bytes[20] = bytes[22] = byte{1};
    bytes[29] = byte{0xef};
    bytes[32] = byte{4};
    bytes[99] = byte{0x80};
    bytes[100] = byte{2};
    bytes[102] = bytes[103] = byte{1};
    bytes[104] = byte{3};
    bytes[106] = byte{2};
    bytes[108] = byte{1};
    bytes[110] = byte{0xfe};
    bytes[115] = byte{0xde};
    bytes[118] = byte{1};
    bytes[119] = byte{0xfa};
    return bytes;
}

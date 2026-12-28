#pragma once

#include <engine/core/scalars.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <memory>

namespace platform::os {

struct UdpAddress {
    std::array<core::u8, 4> ipv4{127u, 0u, 0u, 1u};
    core::u16 port = 0u;
};

enum class UdpError : core::u8 {
    Ok = 0u,
    BindFailed,
    NotOpen,
    WouldBlock,
    SendFailed,
    UnsupportedPlatform,
};

struct UdpReceived {
    UdpAddress from{};
    core::usize bytes = 0u;
};

class IUdpSocket {
public:
    virtual ~IUdpSocket() = default;

    [[nodiscard]] virtual UdpAddress LocalAddress() const noexcept = 0;
    [[nodiscard]] virtual bool IsOpen() const noexcept = 0;
    [[nodiscard]] virtual core::Expected<core::usize, UdpError> SendTo(UdpAddress to, core::ByteSpan datagram) = 0;
    [[nodiscard]] virtual core::Opt<UdpReceived> PollReceive(core::MutByteSpan buffer) = 0;
    virtual void Close() noexcept = 0;
};

[[nodiscard]] core::Expected<std::unique_ptr<IUdpSocket>, UdpError> OpenUdpSocket(UdpAddress bind_address);

} // namespace platform::os

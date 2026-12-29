#pragma once

#include <engine/core/scalars.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <utility>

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

class UdpSocket {
public:
    UdpSocket() noexcept = default;
    ~UdpSocket() noexcept { Close(); }

    UdpSocket(const UdpSocket&) = delete;
    UdpSocket& operator=(const UdpSocket&) = delete;

    UdpSocket(UdpSocket&& other) noexcept
        : m_handle(std::exchange(other.m_handle, kInvalidHandle)), m_local(std::exchange(other.m_local, UdpAddress{})) {
    }

    UdpSocket& operator=(UdpSocket&& other) noexcept {
        if (this != &other) {
            Close();
            m_handle = std::exchange(other.m_handle, kInvalidHandle);
            m_local = std::exchange(other.m_local, UdpAddress{});
        }
        return *this;
    }

    [[nodiscard]] UdpAddress LocalAddress() const noexcept { return m_local; }
    [[nodiscard]] bool IsOpen() const noexcept { return m_handle != kInvalidHandle; }
    [[nodiscard]] core::Expected<core::usize, UdpError> SendTo(UdpAddress to, core::ByteSpan datagram) const;
    [[nodiscard]] core::Opt<UdpReceived> PollReceive(core::MutByteSpan buffer) const;
    void Close() noexcept;

private:
    static constexpr core::uptr kInvalidHandle = ~core::uptr{0u};

    friend core::Expected<UdpSocket, UdpError> OpenUdpSocket(UdpAddress bind_address);

    UdpSocket(core::uptr handle, UdpAddress local) noexcept : m_handle(handle), m_local(local) {}

    core::uptr m_handle = kInvalidHandle;
    UdpAddress m_local{};
};

[[nodiscard]] core::Expected<UdpSocket, UdpError> OpenUdpSocket(UdpAddress bind_address);

} // namespace platform::os

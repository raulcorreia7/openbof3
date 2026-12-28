#include <engine/net/transport.hpp>

namespace net {

Expected<std::unique_ptr<ITransport>, TransportError> MakeUdpTransport(const UdpTransportConfig& config) {
    if (config.trust == TransportTrust::AuthenticatedSession && !config.auth.HasNonZeroKey()) {
        return std::unexpected(TransportError::MissingSessionKey);
    }
    return std::unexpected(TransportError::UnsupportedPlatform);
}

} // namespace net

#include <engine/core/raii/scope_exit.hpp>
#include <engine/core/raii/unique_resource.hpp>
#include <engine/core/scalars.hpp>
#include <engine/platform/http/http_client.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <limits>
#include <utility>

#if defined(_WIN32)
  #include <winsock2.h>
  #include <ws2tcpip.h>
#else
  #include <cerrno>
  #include <netdb.h>
  #include <sys/socket.h>
  #include <sys/time.h>
  #include <unistd.h>
#endif

namespace platform {
namespace {

using namespace core;
using io::HttpByteRange;
using io::HttpRangeResponse;
using io::ReadError;

constexpr auto kFailed = std::unexpected(ReadError::SourceFailed);
constexpr i32 kDecimal = 10;
constexpr i32 kHexadecimal = 16;
constexpr usize kReadBufferBytes = 16u * kBytesPerKiB;
constexpr i32 kTimeoutSeconds = 15;

#if defined(_WIN32)
using Socket = SOCKET;
constexpr Socket kInvalidSocket = INVALID_SOCKET;
using SocketLength = i32;
void CloseSocket(Socket socket) {
    ::closesocket(socket);
}
#else
using Socket = i32;
constexpr Socket kInvalidSocket = -1;
using SocketLength = socklen_t;
void CloseSocket(Socket socket) {
    ::close(socket);
}
#endif

struct Endpoint {
    Str host;
    Str port = "80";
    StrView authority;
    StrView target;
};

Opt<u64> ParseNumber(StrView text, i32 base = kDecimal) {
    if (text.empty()) return std::nullopt;
    u64 value{};
    const auto* start = text.data();
    const auto* end = start + text.size();
    const auto [ptr, ec] = std::from_chars(start, end, value, base);
    if (ec != std::errc{} || ptr != end) return std::nullopt;
    return value;
}

Opt<Endpoint> ParseURL(StrView url) {
    constexpr StrView kScheme = "http://";
    constexpr char kDelete = 0x7f;
    if (!url.starts_with(kScheme) || url.contains('#') || url.contains('\\') ||
        std::ranges::any_of(url, [](char c) { return c <= ' ' || c == kDelete; }))
        return std::nullopt;
    url.remove_prefix(kScheme.size());
    const auto slash = url.find('/');
    Endpoint result;
    result.authority = url.substr(0u, slash);
    result.target = slash == StrView::npos ? "/" : url.substr(slash);
    if (result.authority.find_first_of("@?") != StrView::npos) return std::nullopt;
    auto host = result.authority;
    if (host.starts_with('[')) {
        const auto close = host.find(']');
        if (close == StrView::npos) return std::nullopt;
        result.host = host.substr(1u, close - 1u);
        host.remove_prefix(close + 1u);
    } else {
        result.host = host.substr(0u, host.find(':'));
        host.remove_prefix(result.host.size());
    }
    if (result.host.empty()) return std::nullopt;
    if (!host.empty()) {
        if (!host.starts_with(':')) return std::nullopt;
        const auto port = ParseNumber(host.substr(1u));
        if (!port || !*port || *port > std::numeric_limits<u16>::max()) return std::nullopt;
        result.port = std::to_string(*port);
    }
    return result;
}

void SetSocketOptions(Socket socket) {
#if defined(_WIN32)
    constexpr DWORD kMillisPerSecond = 1000;
    constexpr DWORD kTimeout = kTimeoutSeconds * kMillisPerSecond;
#else
    constexpr timeval kTimeout{kTimeoutSeconds, 0};
#endif
    for (const i32 option : {SO_RCVTIMEO, SO_SNDTIMEO}) {
        ::setsockopt(socket, SOL_SOCKET, option, reinterpret_cast<const char*>(&kTimeout), sizeof(kTimeout));
    }
#if defined(SO_NOSIGPIPE)
    constexpr i32 kEnabled = 1;
    ::setsockopt(socket, SOL_SOCKET, SO_NOSIGPIPE, &kEnabled, sizeof(kEnabled));
#endif
}

Socket Connect(const Endpoint& endpoint) {
    addrinfo hints{};
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_family = AF_UNSPEC;
    hints.ai_flags = AI_NUMERICSERV;
    addrinfo* addresses = nullptr;
    if (::getaddrinfo(endpoint.host.c_str(), endpoint.port.c_str(), &hints, &addresses) != 0) return kInvalidSocket;
    const auto cleanup = raii::MakeUniqueResource(addresses, ::freeaddrinfo);
    for (const auto* addr = addresses; addr; addr = addr->ai_next) {
        const auto socket = ::socket(addr->ai_family, addr->ai_socktype, addr->ai_protocol);
        if (socket == kInvalidSocket) continue;
        SetSocketOptions(socket);
        if (::connect(socket, addr->ai_addr, static_cast<SocketLength>(addr->ai_addrlen)) == 0) return socket;
        CloseSocket(socket);
    }
    return kInvalidSocket;
}

bool SendAll(Socket socket, StrView data) {
    while (!data.empty()) {
#if defined(_WIN32)
        const auto count = static_cast<i32>(std::min<usize>(data.size(), std::numeric_limits<i32>::max()));
        const auto sent = ::send(socket, data.data(), count, 0);
#else
  #if defined(MSG_NOSIGNAL)
        constexpr i32 kFlags = MSG_NOSIGNAL;
  #else
        constexpr i32 kFlags = 0;
  #endif
        const auto sent = ::send(socket, data.data(), data.size(), kFlags);
        if (sent < 0 && errno == EINTR) continue;
#endif
        if (sent <= 0) return false;
        data.remove_prefix(static_cast<usize>(sent));
    }
    return true;
}

// Keep bytes already received beyond a header or chunk boundary for the next read.
class ResponseReader {
public:
    explicit ResponseReader(Socket socket) : m_socket(socket) {}

    Opt<Str> Line() {
        Str line;
        do {
            if (m_pending.empty() && !Receive()) return std::nullopt;
            const auto newline = m_pending.find('\n');
            const auto count = newline == StrView::npos ? m_pending.size() : newline + 1u;
            line.append(m_pending.substr(0u, count));
            m_pending.remove_prefix(count);
        } while (line.back() != '\n');
        if (!line.ends_with("\r\n")) return std::nullopt;
        line.resize(line.size() - 2u);
        return line;
    }

    bool Append(std::vector<byte>& body, u64 length) {
        if (length > body.max_size() - body.size()) return false;
        while (length != 0u) {
            if (m_pending.empty() && !Receive()) return false;
            const auto count = static_cast<usize>(std::min<u64>(length, m_pending.size()));
            const auto bytes = std::as_bytes(std::span{m_pending}.first(count));
            body.insert(body.end(), bytes.begin(), bytes.end());
            m_pending.remove_prefix(count);
            length -= count;
        }
        return true;
    }

private:
    bool Receive() {
#if defined(_WIN32)
        const auto count = ::recv(m_socket, m_buffer.data(), static_cast<i32>(m_buffer.size()), 0);
#else
        auto count = ::recv(m_socket, m_buffer.data(), m_buffer.size(), 0);
        while (count < 0 && errno == EINTR) count = ::recv(m_socket, m_buffer.data(), m_buffer.size(), 0);
#endif
        if (count <= 0) return false;
        m_pending = StrView{m_buffer.data(), static_cast<usize>(count)};
        return true;
    }

    Socket m_socket;
    std::array<char, kReadBufferBytes> m_buffer{};
    StrView m_pending;
};

bool ReadChunks(ResponseReader& reader, std::vector<byte>& body, u64 limit) {
    while (auto line = reader.Line()) {
        const auto length = ParseNumber(TrimAscii(StrView{*line}.substr(0u, line->find(';'))), kHexadecimal);
        if (!length || *length > limit - body.size()) return false;
        if (*length == 0u) {
            while (auto trailer = reader.Line()) {
                if (trailer->empty()) return true;
            }
            return false;
        }
        if (!reader.Append(body, *length) || reader.Line() != "") return false;
    }
    return false;
}

Str RangeSpec(HttpByteRange range) {
    return std::to_string(range.first) + "-" + std::to_string(range.last);
}

bool IsSafeHeaderValue(StrView value) noexcept {
    constexpr unsigned char kSpace = 0x20u;
    constexpr unsigned char kDelete = 0x7fu;
    return !std::ranges::any_of(value, [](char c) noexcept {
        const auto uc = static_cast<unsigned char>(c);
        return uc < kSpace || uc == kDelete;
    });
}

Expected<HttpRangeResponse, ReadError> ReadResponse(Socket socket, Opt<HttpByteRange> range, bool allow_precond_fail) {
    ResponseReader reader{socket};
    const auto status_line = reader.Line();
    if (!status_line) return kFailed;
    const auto line = StrView{*status_line};
    constexpr StrView kPrefix = "HTTP/1.1 ";
    if (!line.starts_with(kPrefix) && !line.starts_with("HTTP/1.0 ")) return kFailed;
    const auto code = line.substr(kPrefix.size());
    const auto status = ParseNumber(code.substr(0u, code.find(' ')));
    const bool ok_status = status == HttpRangeResponse::kOK || status == HttpRangeResponse::kPartialContent ||
                           (allow_precond_fail && status == HttpRangeResponse::kPreconditionFailed);
    if (!ok_status) return kFailed;

    Opt<u64> length;
    bool chunked = false;
    Str etag;
    for (;;) {
        const auto header = reader.Line();
        if (!header) return kFailed;
        if (header->empty()) break;
        const auto colon = header->find(':');
        if (colon == Str::npos || colon == 0u) return kFailed;
        const auto name = StrView{*header}.substr(0u, colon);
        const auto value = TrimAscii(StrView{*header}.substr(colon + 1u));
        if (EqualsIgnoreCaseAscii(name, "Content-Length")) {
            if (length) return kFailed;
            length = ParseNumber(value);
            if (!length) return kFailed;
        } else if (EqualsIgnoreCaseAscii(name, "Transfer-Encoding")) {
            if (chunked || !EqualsIgnoreCaseAscii(value, "chunked")) return kFailed;
            chunked = true;
        } else if (EqualsIgnoreCaseAscii(name, "Content-Range")) {
            if (status == HttpRangeResponse::kPartialContent &&
                (!range || !value.starts_with("bytes " + RangeSpec(*range) + "/"))) {
                return kFailed;
            }
        } else if (EqualsIgnoreCaseAscii(name, "ETag")) {
            etag = Str{value};
        }
    }

    if (status == HttpRangeResponse::kPreconditionFailed) {
        return HttpRangeResponse{static_cast<u16>(*status), {}, std::move(etag)};
    }
    if (chunked == length.has_value()) return kFailed;
    HttpRangeResponse result{static_cast<u16>(*status), {}, std::move(etag)};
    const u64 limit = range ? range->last - range->first + 1u : result.body.max_size();
    if (chunked) {
        if (!ReadChunks(reader, result.body, limit)) return kFailed;
    } else if (*length > limit || !reader.Append(result.body, *length)) {
        return kFailed;
    }
    return result;
}

Expected<HttpRangeResponse, ReadError> ExecuteHttpGet(StrView url, const io::HttpRequestOptions& req,
                                                      bool allow_precond_fail) {
    const auto endpoint = ParseURL(url);
    if (!endpoint || (req.range && req.range->last < req.range->first)) return kFailed;
    if (!IsSafeHeaderValue(req.if_match) || !IsSafeHeaderValue(req.if_range)) return kFailed;
#if defined(_WIN32)
    WSADATA data{};
    if (::WSAStartup(MAKEWORD(2, 2), &data) != 0) return kFailed;
    const auto cleanup = core::raii::MakeScopeExit([] { ::WSACleanup(); });
#endif
    const auto socket = core::raii::MakeUniqueResourceChecked(Connect(*endpoint), kInvalidSocket, CloseSocket);
    if (!socket) return kFailed;
    core::Str request = "GET " + core::Str{endpoint->target} + " HTTP/1.1\r\nHost: " + core::Str{endpoint->authority} +
                        "\r\nConnection: close\r\nAccept-Encoding: identity\r\n";
    if (req.range) request += "Range: bytes=" + RangeSpec(*req.range) + "\r\n";
    if (!req.if_match.empty()) request += "If-Match: " + core::Str{req.if_match} + "\r\n";
    if (!req.if_range.empty()) request += "If-Range: " + core::Str{req.if_range} + "\r\n";
    request += "\r\n";
    if (!SendAll(socket.Get(), request)) return kFailed;
    return ReadResponse(socket.Get(), req.range, allow_precond_fail);
}

} // namespace

core::Expected<io::HttpRangeResponse, io::ReadError> HttpGet(core::StrView url, core::Opt<io::HttpByteRange> range) {
    return ExecuteHttpGet(url, io::HttpRequestOptions{.range = range}, false);
}

core::Expected<io::HttpRangeResponse, io::ReadError> HttpGetConditional(core::StrView url,
                                                                        const io::HttpRequestOptions& req) {
    return ExecuteHttpGet(url, req, true);
}

} // namespace platform

#include <engine/core/random/rng.hpp>
#include <engine/net/transport.hpp>

#include <algorithm>
#include <utility>

namespace net {

struct LoopbackNetwork::Impl {
    struct ScheduledPacket {
        u64 deliver_at_ms = 0u;
        u64 sequence = 0u;
        Endpoint from{};
        Endpoint to{};
        std::vector<byte> data{};
    };

    struct PeerSlot {
        Endpoint endpoint{};
        std::weak_ptr<LoopbackTransport> transport{};
    };

    FaultConfig faults{};
    core::Xoshiro256PlusPlus rng{0u};
    u64 now_ms = 0u;
    u64 next_seq = 0u;
    u64 dropped_by_loss = 0u;
    u64 reordered_packets = 0u;
    u64 corrupted_packets = 0u;
    std::vector<PeerSlot> peers{};
    std::vector<ScheduledPacket> queue{};

    explicit Impl(FaultConfig cfg) noexcept : faults(cfg), rng(cfg.seed) {}

    [[nodiscard]] std::shared_ptr<LoopbackTransport> FindPeer(Endpoint endpoint) const noexcept {
        for (const auto& slot : peers) {
            if (slot.endpoint == endpoint) return slot.transport.lock();
        }
        return nullptr;
    }

    void FlushDue() {
        std::ranges::stable_sort(queue, [](const ScheduledPacket& a, const ScheduledPacket& b) {
            if (a.deliver_at_ms != b.deliver_at_ms) return a.deliver_at_ms < b.deliver_at_ms;
            return a.sequence < b.sequence;
        });

        usize delivered = 0u;
        while (delivered < queue.size() && queue[delivered].deliver_at_ms <= now_ms) {
            auto& pkt = queue[delivered];
            if (auto target = FindPeer(pkt.to); target != nullptr && target->IsOpen()) {
                target->EnqueueDelivered(
                    ReceivedPacket{.from = pkt.from, .data = std::move(pkt.data), .received_at_ms = now_ms});
            }
            ++delivered;
        }
        if (delivered > 0u) {
            queue.erase(queue.begin(), queue.begin() + static_cast<isize>(delivered));
        }
    }
};

LoopbackNetwork::LoopbackNetwork(FaultConfig faults) : m_impl(std::make_unique<Impl>(faults)) {}
LoopbackNetwork::~LoopbackNetwork() = default;

std::shared_ptr<LoopbackNetwork> LoopbackNetwork::Create(FaultConfig faults) {
    return std::shared_ptr<LoopbackNetwork>(new LoopbackNetwork(faults));
}

std::shared_ptr<LoopbackTransport> LoopbackNetwork::CreateEndpoint(Endpoint endpoint, TransportTrust trust) {
    auto transport = std::make_shared<LoopbackTransport>(shared_from_this(), endpoint, trust);
    std::erase_if(m_impl->peers, [endpoint](const Impl::PeerSlot& slot) {
        return slot.endpoint == endpoint || slot.transport.expired();
    });
    m_impl->peers.push_back(Impl::PeerSlot{.endpoint = endpoint, .transport = transport});
    return transport;
}

void LoopbackNetwork::SetFaultConfig(FaultConfig faults) noexcept {
    m_impl->faults = faults;
    m_impl->rng = core::Xoshiro256PlusPlus{faults.seed};
}

FaultConfig LoopbackNetwork::GetFaultConfig() const noexcept {
    return m_impl->faults;
}

void LoopbackNetwork::AdvanceMs(u64 delta_ms) {
    m_impl->now_ms += delta_ms;
    m_impl->FlushDue();
}

u64 LoopbackNetwork::NowMs() const noexcept {
    return m_impl->now_ms;
}

void LoopbackNetwork::InjectRawPacket(Endpoint from, Endpoint to, ByteSpan datagram, u64 delay_ms) {
    Impl::ScheduledPacket pkt{};
    pkt.deliver_at_ms = m_impl->now_ms + delay_ms;
    pkt.sequence = m_impl->next_seq++;
    pkt.from = from;
    pkt.to = to;
    pkt.data.assign(datagram.begin(), datagram.end());
    m_impl->queue.push_back(std::move(pkt));
    if (delay_ms == 0u) {
        m_impl->FlushDue();
    }
}

u64 LoopbackNetwork::DroppedByLoss() const noexcept {
    return m_impl->dropped_by_loss;
}

u64 LoopbackNetwork::ReorderedPackets() const noexcept {
    return m_impl->reordered_packets;
}

u64 LoopbackNetwork::CorruptedPackets() const noexcept {
    return m_impl->corrupted_packets;
}

Expected<usize, TransportError> LoopbackNetwork::EnqueueSend(Endpoint from, Endpoint to, ByteSpan datagram) {
    if (datagram.size() > kMaxDatagramBytes) return std::unexpected(TransportError::MessageTooLarge);

    const FaultConfig& cfg = m_impl->faults;
    if (cfg.loss_rate > 0.0f && m_impl->rng.NextF32() < cfg.loss_rate) {
        ++m_impl->dropped_by_loss;
        return datagram.size();
    }

    u64 delay = cfg.base_latency_ms;
    if (cfg.jitter_ms > 0u) {
        delay += m_impl->rng.Range(0u, cfg.jitter_ms);
    }
    if (cfg.reorder_rate > 0.0f && m_impl->rng.NextF32() < cfg.reorder_rate) {
        delay += std::max(u32{1u}, cfg.reorder_extra_ms);
        ++m_impl->reordered_packets;
    }

    std::vector<byte> payload(datagram.begin(), datagram.end());
    if (cfg.corrupt_rate > 0.0f && !payload.empty() && m_impl->rng.NextF32() < cfg.corrupt_rate) {
        constexpr u8 kCorruptXorMask = 0x5Au;
        const auto idx = static_cast<usize>(m_impl->rng.Range(0u, static_cast<u64>(payload.size() - 1u)));
        payload[idx] = static_cast<byte>(static_cast<u8>(payload[idx]) ^ kCorruptXorMask);
        ++m_impl->corrupted_packets;
    }

    Impl::ScheduledPacket pkt{};
    pkt.deliver_at_ms = m_impl->now_ms + delay;
    pkt.sequence = m_impl->next_seq++;
    pkt.from = from;
    pkt.to = to;
    pkt.data = std::move(payload);
    m_impl->queue.push_back(std::move(pkt));
    if (delay == 0u) {
        m_impl->FlushDue();
    }
    return datagram.size();
}

void LoopbackNetwork::UnregisterEndpoint(Endpoint endpoint) noexcept {
    std::erase_if(m_impl->peers, [endpoint](const Impl::PeerSlot& slot) {
        return slot.endpoint == endpoint || slot.transport.expired();
    });
}

LoopbackTransport::LoopbackTransport(std::shared_ptr<LoopbackNetwork> network, Endpoint local,
                                     TransportTrust trust) noexcept
    : m_network(std::move(network)), m_local(local), m_trust(trust) {}

LoopbackTransport::~LoopbackTransport() {
    Close();
}

Expected<usize, TransportError> LoopbackTransport::SendTo(Endpoint to, ByteSpan datagram) {
    if (!m_open || m_network == nullptr) return std::unexpected(TransportError::NotOpen);
    return m_network->EnqueueSend(m_local, to, datagram);
}

Opt<ReceivedPacket> LoopbackTransport::PollReceive() {
    if (!m_open || m_inbox_head >= m_inbox.size()) return std::nullopt;
    ReceivedPacket pkt = std::move(m_inbox[m_inbox_head++]);
    if (m_inbox_head == m_inbox.size()) {
        m_inbox.clear();
        m_inbox_head = 0u;
    }
    return pkt;
}

void LoopbackTransport::Close() noexcept {
    if (!m_open) return;
    m_open = false;
    if (m_network != nullptr) {
        m_network->UnregisterEndpoint(m_local);
    }
    m_inbox.clear();
    m_inbox_head = 0u;
}

void LoopbackTransport::AdvanceMs(u64 delta_ms) {
    if (m_network != nullptr) m_network->AdvanceMs(delta_ms);
}

u64 LoopbackTransport::NowMs() const noexcept {
    return m_network != nullptr ? m_network->NowMs() : 0u;
}

void LoopbackTransport::EnqueueDelivered(ReceivedPacket packet) {
    if (!m_open) return;
    m_inbox.push_back(std::move(packet));
}

} // namespace net

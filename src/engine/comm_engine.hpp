#pragma once

#include "core/types.hpp"
#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace quad {

/**
 * @brief Thread-safe pub/sub event bus and non-blocking WinSock2 UDP loopback telemetry/command engine.
 *
 * Gracefully degrades to in-memory pub/sub if UDP sockets fail to initialize or bind.
 */
class CommEngine {
public:
    CommEngine();
    ~CommEngine();

    CommEngine(const CommEngine&) = delete;
    CommEngine& operator=(const CommEngine&) = delete;
    CommEngine(CommEngine&&) noexcept;
    CommEngine& operator=(CommEngine&&) noexcept;

    /** Initializes non-blocking UDP loopback TX/RX sockets on the given ports. */
    bool init(int txPort = 14550, int rxPort = 14551);

    /** Closes active UDP sockets and releases WinSock2 resources. */
    void shutdown();

    /** Publishes an event onto the message bus and invokes registered topic subscribers. */
    void publish(CommTopic topic, const std::string& source, const std::string& payload, float value = 0.0f);

    /** Registers a callback handler for messages on the given topic. */
    void subscribe(CommTopic topic, std::function<void(const CommMessage&)> handler);

    /**
     * Builds a TelemetryPacket with simulated RF link metrics (RSSI, link quality, packet loss)
     * and broadcasts compact JSON telemetry over UDP TX at ~20 Hz.
     */
    TelemetryPacket buildAndBroadcastTelemetry(const DroneState& drone, const Vector3& gcsPos, float dt);

    /**
     * Polls the non-blocking UDP RX socket for remote commands (e.g. "THROTTLE=0.5 PITCH=-0.2").
     * Returns true if one or more valid command packets were parsed on this poll.
     */
    bool pollRemoteCommand(ControlInput& outRemoteInput, bool& outHasOverride);

    /** Returns up to maxCount most recent messages from the comm history buffer. */
    std::vector<CommMessage> getRecentMessages(size_t maxCount = 12) const;

    /** Returns true if UDP TX/RX sockets are initialized and active. */
    bool isUdpActive() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace quad

#include "engine/comm_engine.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <mutex>
#include <unordered_map>
#include <utility>

#ifdef _WIN32
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOGDI
        #define NOGDI
    #endif
    #ifndef NOUSER
        #define NOUSER
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <winsock2.h>
    #include <ws2tcpip.h>
    #ifdef _MSC_VER
        #pragma comment(lib, "ws2_32.lib")
    #endif
#else
    using SOCKET = int;
    constexpr SOCKET INVALID_SOCKET = -1;
    constexpr int SOCKET_ERROR = -1;
#endif

namespace quad {

namespace {

constexpr size_t kMaxRecentMessages = 64;
constexpr float kTelemetryBroadcastPeriodSec = 0.05f; // ~20 Hz
constexpr float kTelemetryLogPeriodSec = 2.0f;
constexpr float kRemoteOverrideTimeoutSec = 1.5f;
constexpr float kRadToDeg = 57.29577951308232f;

std::string toUpperAscii(std::string s) {
    for (char& ch : s) {
        ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    }
    return s;
}

std::string trimAscii(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) {
        --end;
    }
    return s.substr(start, end - start);
}

bool tryParseFloat(const std::string& token, float& outVal) {
    if (token.empty()) {
        return false;
    }
    const std::string upper = toUpperAscii(token);
    if (upper == "TRUE" || upper == "ON") {
        outVal = 1.0f;
        return true;
    }
    if (upper == "FALSE" || upper == "OFF") {
        outVal = 0.0f;
        return true;
    }
    char* endPtr = nullptr;
    const float parsed = std::strtof(token.c_str(), &endPtr);
    if (endPtr == token.c_str() || !std::isfinite(parsed)) {
        return false;
    }
    // Reject trailing non-whitespace garbage attached to number
    while (*endPtr != '\0') {
        if (!std::isspace(static_cast<unsigned char>(*endPtr))) {
            return false;
        }
        ++endPtr;
    }
    outVal = parsed;
    return true;
}

// Parses whitespace/comma-separated KEY=VAL pairs or compact JSON key:value pairs.
bool parseRemoteCommandText(const std::string& raw, ControlInput& outCmd, bool& outClearOverride) {
    outCmd = ControlInput{};
    outClearOverride = false;
    bool matched = false;

    auto isDelim = [](char c) {
        return std::isspace(static_cast<unsigned char>(c)) ||
               c == ',' || c == ';' || c == '{' || c == '}' || c == '"';
    };

    size_t i = 0;
    const size_t n = raw.size();
    while (i < n) {
        while (i < n && isDelim(raw[i])) {
            ++i;
        }
        if (i >= n) {
            break;
        }

        const size_t keyStart = i;
        while (i < n && !isDelim(raw[i]) && raw[i] != '=' && raw[i] != ':') {
            ++i;
        }
        const std::string key = toUpperAscii(raw.substr(keyStart, i - keyStart));
        if (key.empty()) {
            ++i;
            continue;
        }

        if (key == "RELEASE" || key == "CLEAR" || key == "STOP" || key == "NONE" || key == "CANCEL") {
            outClearOverride = true;
            matched = true;
            continue;
        }

        // Advance past optional spaces before '=' or ':'
        size_t sepPos = i;
        while (sepPos < n && std::isspace(static_cast<unsigned char>(raw[sepPos]))) {
            ++sepPos;
        }
        if (sepPos >= n || (raw[sepPos] != '=' && raw[sepPos] != ':')) {
            i = sepPos;
            continue;
        }
        i = sepPos + 1;

        while (i < n && (std::isspace(static_cast<unsigned char>(raw[i])) || raw[i] == '"')) {
            ++i;
        }
        const size_t valStart = i;
        while (i < n && !isDelim(raw[i])) {
            ++i;
        }
        const std::string valStr = raw.substr(valStart, i - valStart);

        float val = 0.0f;
        if (!tryParseFloat(valStr, val)) {
            continue;
        }

        if (key == "THROTTLE" || key == "THR" || key == "T") {
            outCmd.throttle = std::clamp(val, -1.0f, 1.0f);
            matched = true;
        } else if (key == "PITCH" || key == "P") {
            outCmd.pitch = std::clamp(val, -1.0f, 1.0f);
            matched = true;
        } else if (key == "ROLL" || key == "R") {
            outCmd.roll = std::clamp(val, -1.0f, 1.0f);
            matched = true;
        } else if (key == "YAW" || key == "Y") {
            outCmd.yaw = std::clamp(val, -1.0f, 1.0f);
            matched = true;
        } else if (key == "BOOST" || key == "B") {
            outCmd.boost = (val > 0.5f);
            matched = true;
        } else if (key == "BRAKE" || key == "BRK") {
            outCmd.brake = (val > 0.5f);
            matched = true;
        } else if (key == "OVERRIDE") {
            if (val <= 0.5f) {
                outClearOverride = true;
            }
            matched = true;
        }
    }

    return matched;
}

} // namespace

struct CommEngine::Impl {
    mutable std::mutex mutex;
    std::chrono::steady_clock::time_point startTime = std::chrono::steady_clock::now();

    std::deque<CommMessage> recentMessages;
    std::unordered_map<int, std::vector<std::function<void(const CommMessage&)>>> subscribers;

    bool wsaStarted = false;
    bool udpActive = false;
    SOCKET txSocket = INVALID_SOCKET;
    SOCKET rxSocket = INVALID_SOCKET;
#ifdef _WIN32
    sockaddr_in txAddr{};
#endif
    int txPort = 14550;
    int rxPort = 14551;

    uint32_t txSeq = 0;
    float txAccumulator = kTelemetryBroadcastPeriodSec;
    float logTelemetryAccumulator = kTelemetryLogPeriodSec;
    float simTimeSec = 0.0f;
    TelemetryPacket latestPacket{};

    ControlInput lastRemoteInput{};
    bool remoteOverrideActive = false;
    std::chrono::steady_clock::time_point lastRemoteCmdTime{};

    uint64_t nowMsLocked() const {
        const auto elapsed = std::chrono::steady_clock::now() - startTime;
        return static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count());
    }

    void appendMessageLocked(const CommMessage& msg) {
        recentMessages.push_back(msg);
        while (recentMessages.size() > kMaxRecentMessages) {
            recentMessages.pop_front();
        }
    }

    std::vector<std::function<void(const CommMessage&)>> copyHandlersLocked(CommTopic topic) const {
        auto it = subscribers.find(static_cast<int>(topic));
        if (it == subscribers.end()) {
            return {};
        }
        return it->second;
    }

    void shutdownLocked() {
#ifdef _WIN32
        if (txSocket != INVALID_SOCKET) {
            closesocket(txSocket);
            txSocket = INVALID_SOCKET;
        }
        if (rxSocket != INVALID_SOCKET) {
            closesocket(rxSocket);
            rxSocket = INVALID_SOCKET;
        }
        if (wsaStarted) {
            WSACleanup();
            wsaStarted = false;
        }
        txAddr = sockaddr_in{};
#endif
        udpActive = false;
    }
};

CommEngine::CommEngine() : impl_(std::make_unique<Impl>()) {}

CommEngine::~CommEngine() {
    if (impl_) {
        shutdown();
    }
}

CommEngine::CommEngine(CommEngine&&) noexcept = default;
CommEngine& CommEngine::operator=(CommEngine&&) noexcept = default;

bool CommEngine::init(int txPort, int rxPort) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->shutdownLocked();

    if (txPort <= 0 || txPort > 65535 || rxPort <= 0 || rxPort > 65535) {
        return false;
    }

    impl_->txPort = txPort;
    impl_->rxPort = rxPort;
    impl_->txSeq = 0;
    impl_->txAccumulator = kTelemetryBroadcastPeriodSec;
    impl_->logTelemetryAccumulator = kTelemetryLogPeriodSec;

#ifdef _WIN32
    WSADATA wsaData{};
    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
        return false;
    }
    impl_->wsaStarted = true;

    impl_->txSocket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (impl_->txSocket == INVALID_SOCKET) {
        impl_->shutdownLocked();
        return false;
    }

    u_long nonBlocking = 1;
    if (ioctlsocket(impl_->txSocket, FIONBIO, &nonBlocking) != 0) {
        impl_->shutdownLocked();
        return false;
    }

    impl_->txAddr = sockaddr_in{};
    impl_->txAddr.sin_family = AF_INET;
    impl_->txAddr.sin_port = htons(static_cast<u_short>(txPort));
    if (inet_pton(AF_INET, "127.0.0.1", &impl_->txAddr.sin_addr) != 1) {
        impl_->shutdownLocked();
        return false;
    }

    impl_->rxSocket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (impl_->rxSocket == INVALID_SOCKET) {
        impl_->shutdownLocked();
        return false;
    }

    nonBlocking = 1;
    if (ioctlsocket(impl_->rxSocket, FIONBIO, &nonBlocking) != 0) {
        impl_->shutdownLocked();
        return false;
    }

    sockaddr_in rxAddr{};
    rxAddr.sin_family = AF_INET;
    rxAddr.sin_port = htons(static_cast<u_short>(rxPort));
    if (inet_pton(AF_INET, "127.0.0.1", &rxAddr.sin_addr) != 1) {
        impl_->shutdownLocked();
        return false;
    }

    if (bind(impl_->rxSocket, reinterpret_cast<const sockaddr*>(&rxAddr), sizeof(rxAddr)) == SOCKET_ERROR) {
        impl_->shutdownLocked();
        return false;
    }

    impl_->udpActive = true;
    return true;
#else
    return false;
#endif
}

void CommEngine::shutdown() {
    if (!impl_) {
        return;
    }
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->shutdownLocked();
}

void CommEngine::publish(CommTopic topic, const std::string& source, const std::string& payload, float value) {
    CommMessage msg{};
    msg.topic = topic;
    msg.source = source;
    msg.payload = payload;
    msg.value = value;

    std::vector<std::function<void(const CommMessage&)>> handlers;
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        msg.timestampMs = impl_->nowMsLocked();
        impl_->appendMessageLocked(msg);
        handlers = impl_->copyHandlersLocked(topic);
    }

    for (const auto& handler : handlers) {
        if (handler) {
            handler(msg);
        }
    }
}

void CommEngine::subscribe(CommTopic topic, std::function<void(const CommMessage&)> handler) {
    if (!handler) {
        return;
    }
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->subscribers[static_cast<int>(topic)].push_back(std::move(handler));
}

TelemetryPacket CommEngine::buildAndBroadcastTelemetry(const DroneState& drone, const Vector3& gcsPos, float dt) {
    const float safeDt = (dt > 0.0f && dt < 1.0f) ? dt : 0.0f;

    const float dx = drone.position.x - gcsPos.x;
    const float dy = drone.position.y - gcsPos.y;
    const float dz = drone.position.z - gcsPos.z;
    const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);

    TelemetryPacket pkt{};
    pkt.position = drone.position;
    pkt.velocity = drone.velocity;
    pkt.pitchDeg = drone.pitch * kRadToDeg;
    pkt.rollDeg = drone.roll * kRadToDeg;
    pkt.yawDeg = drone.yaw * kRadToDeg;
    pkt.altitudeM = drone.position.y;
    pkt.speedMps = std::sqrt(
        drone.velocity.x * drone.velocity.x +
        drone.velocity.y * drone.velocity.y +
        drone.velocity.z * drone.velocity.z);
    pkt.batteryPct = drone.batteryPct;
    pkt.hullPct = drone.hullPct;
    pkt.motorDuty = drone.motors.duty;
    pkt.flightMode = drone.mode;
    pkt.armed = drone.armed;

    bool shouldBroadcast = false;
    bool shouldLogSummary = false;
    std::vector<std::function<void(const CommMessage&)>> handlers;
    char jsonBuf[512]{};
    int jsonLen = 0;

    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->simTimeSec += safeDt;
        pkt.timestampMs = impl_->nowMsLocked();

        const float baseRssi = -38.0f - distance * 0.45f;
        const float rfRipple = 0.25f * std::sin(impl_->simTimeSec * 4.1f);
        pkt.rssiDbm = std::clamp(baseRssi + rfRipple, -110.0f, -30.0f);

        const float qualityNorm = std::clamp((pkt.rssiDbm + 100.0f) / 60.0f, 0.0f, 1.0f);
        pkt.linkQualityPct = qualityNorm * 100.0f;

        const float weakSignal = std::clamp((85.0f - pkt.linkQualityPct) / 85.0f, 0.0f, 1.0f);
        pkt.packetLossPct = std::clamp(weakSignal * weakSignal * 40.0f, 0.0f, 100.0f);

        impl_->txAccumulator += safeDt;
        impl_->logTelemetryAccumulator += safeDt;

        if (impl_->txAccumulator >= kTelemetryBroadcastPeriodSec || impl_->txSeq == 0) {
            impl_->txAccumulator = std::fmod(impl_->txAccumulator, kTelemetryBroadcastPeriodSec);
            ++impl_->txSeq;
            pkt.seq = impl_->txSeq;
            shouldBroadcast = true;

            jsonLen = std::snprintf(
                jsonBuf, sizeof(jsonBuf),
                "{\"seq\":%u,\"ts\":%llu,\"pos\":[%.2f,%.2f,%.2f],\"vel\":[%.2f,%.2f,%.2f],"
                "\"att\":[%.1f,%.1f,%.1f],\"alt\":%.2f,\"spd\":%.2f,\"bat\":%.1f,\"hull\":%.1f,"
                "\"mot\":[%.2f,%.2f,%.2f,%.2f],\"rssi\":%.1f,\"lq\":%.1f,\"loss\":%.1f,\"mode\":%d,\"armed\":%d}",
                pkt.seq,
                static_cast<unsigned long long>(pkt.timestampMs),
                pkt.position.x, pkt.position.y, pkt.position.z,
                pkt.velocity.x, pkt.velocity.y, pkt.velocity.z,
                pkt.pitchDeg, pkt.rollDeg, pkt.yawDeg,
                pkt.altitudeM, pkt.speedMps,
                pkt.batteryPct, pkt.hullPct,
                pkt.motorDuty[0], pkt.motorDuty[1], pkt.motorDuty[2], pkt.motorDuty[3],
                pkt.rssiDbm, pkt.linkQualityPct, pkt.packetLossPct,
                static_cast<int>(pkt.flightMode),
                pkt.armed ? 1 : 0);

#ifdef _WIN32
            if (jsonLen > 0 && impl_->udpActive && impl_->txSocket != INVALID_SOCKET) {
                const int clampedLen = std::min(jsonLen, static_cast<int>(sizeof(jsonBuf) - 1));
                sendto(
                    impl_->txSocket,
                    jsonBuf,
                    clampedLen,
                    0,
                    reinterpret_cast<const sockaddr*>(&impl_->txAddr),
                    sizeof(impl_->txAddr));
            }
#endif

            handlers = impl_->copyHandlersLocked(CommTopic::TELEMETRY_FRAME);
            if (impl_->logTelemetryAccumulator >= kTelemetryLogPeriodSec) {
                impl_->logTelemetryAccumulator = 0.0f;
                shouldLogSummary = true;
            }
        } else {
            pkt.seq = impl_->txSeq;
        }

        impl_->latestPacket = pkt;
    }

    if (shouldBroadcast && (!handlers.empty() || shouldLogSummary)) {
        CommMessage msg{};
        msg.topic = CommTopic::TELEMETRY_FRAME;
        msg.timestampMs = pkt.timestampMs;
        msg.source = "TELEM_TX";
        msg.value = pkt.rssiDbm;
        if (shouldLogSummary) {
            char summaryBuf[128]{};
            std::snprintf(summaryBuf, sizeof(summaryBuf),
                          "seq=%u alt=%.1fm spd=%.1fm/s rssi=%.0fdBm",
                          pkt.seq, pkt.altitudeM, pkt.speedMps, pkt.rssiDbm);
            msg.payload = summaryBuf;
            std::lock_guard<std::mutex> lock(impl_->mutex);
            impl_->appendMessageLocked(msg);
        } else if (jsonLen > 0) {
            msg.payload.assign(jsonBuf, static_cast<size_t>(std::min(jsonLen, static_cast<int>(sizeof(jsonBuf) - 1))));
        }

        for (const auto& handler : handlers) {
            if (handler) {
                handler(msg);
            }
        }
    }

    return pkt;
}

bool CommEngine::pollRemoteCommand(ControlInput& outRemoteInput, bool& outHasOverride) {
    bool receivedPacket = false;
    std::vector<std::pair<std::string, float>> acceptedLogs;

    {
        std::lock_guard<std::mutex> lock(impl_->mutex);

#ifdef _WIN32
        if (impl_->udpActive && impl_->rxSocket != INVALID_SOCKET) {
            char rxBuf[1024]{};
            for (int iter = 0; iter < 32; ++iter) {
                sockaddr_in senderAddr{};
                int senderLen = sizeof(senderAddr);
                const int bytesRead = recvfrom(
                    impl_->rxSocket,
                    rxBuf,
                    static_cast<int>(sizeof(rxBuf) - 1),
                    0,
                    reinterpret_cast<sockaddr*>(&senderAddr),
                    &senderLen);

                if (bytesRead <= 0) {
                    if (bytesRead == SOCKET_ERROR) {
                        const int err = WSAGetLastError();
                        if (err == WSAECONNRESET) {
                            continue;
                        }
                    }
                    break;
                }

                rxBuf[bytesRead] = '\0';
                const std::string rawText = trimAscii(std::string(rxBuf, static_cast<size_t>(bytesRead)));
                if (rawText.empty()) {
                    continue;
                }

                ControlInput parsed{};
                bool clearOverride = false;
                if (parseRemoteCommandText(rawText, parsed, clearOverride)) {
                    receivedPacket = true;
                    if (clearOverride) {
                        impl_->remoteOverrideActive = false;
                        impl_->lastRemoteInput = ControlInput{};
                        acceptedLogs.emplace_back(rawText, 0.0f);
                    } else {
                        impl_->remoteOverrideActive = true;
                        impl_->lastRemoteInput = parsed;
                        impl_->lastRemoteCmdTime = std::chrono::steady_clock::now();
                        acceptedLogs.emplace_back(rawText, parsed.throttle);
                    }
                }
            }
        }
#endif

        if (impl_->remoteOverrideActive) {
            const float elapsedSec = std::chrono::duration<float>(
                std::chrono::steady_clock::now() - impl_->lastRemoteCmdTime).count();
            if (elapsedSec > kRemoteOverrideTimeoutSec) {
                impl_->remoteOverrideActive = false;
                impl_->lastRemoteInput = ControlInput{};
            }
        }

        outHasOverride = impl_->remoteOverrideActive;
        outRemoteInput = impl_->remoteOverrideActive ? impl_->lastRemoteInput : ControlInput{};
    }

    for (const auto& entry : acceptedLogs) {
        publish(CommTopic::UDP_REMOTE_CMD, "UDP_RX", entry.first, entry.second);
    }

    return receivedPacket;
}

std::vector<CommMessage> CommEngine::getRecentMessages(size_t maxCount) const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (maxCount == 0 || impl_->recentMessages.empty()) {
        return {};
    }
    const size_t count = std::min(maxCount, impl_->recentMessages.size());
    const auto beginIt = impl_->recentMessages.end() - static_cast<std::ptrdiff_t>(count);
    return std::vector<CommMessage>(beginIt, impl_->recentMessages.end());
}

bool CommEngine::isUdpActive() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->udpActive;
}

} // namespace quad

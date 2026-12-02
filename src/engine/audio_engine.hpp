#pragma once

#include <core/types.hpp>
#include <cstdint>
#include <vector>

namespace quad {

/**
 * @brief Procedural audio synthesis & playback engine using raylib Wave/Sound.
 *
 * Synthesizes all flight, skim, relay, and UI sound effects into PCM Wave buffers
 * at initialization without requiring external audio asset files.
 */
class AudioEngine {
public:
    AudioEngine() = default;
    ~AudioEngine();

    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    bool init();
    void shutdown();

    void setMuted(bool muted);
    bool isMuted() const;

    void updateDroneAudio(bool armed, float rotorFactor, bool boosting, float batteryPct, float dt,
                          bool skimming = false, bool overdrive = false);

    void playGatePass(int combo);
    void playPickup(PickupKind kind);
    void playCollision(float impulse);
    void playMissionClear();

    void playSkimTick(int combo);
    void playOverdriveIgnite();
    void playRelayTick(float progress);
    void playUpgradeInstall();

private:
    static constexpr int kSampleRate = 44100;

    Sound synthesizeSoundFromPcm(const std::vector<int16_t>& samples) const;
    Sound buildRotorHumSound() const;
    Sound buildSkimWhooshSound() const;
    Sound buildGateChimeSound() const;
    Sound buildOrbPickupSound() const;
    Sound buildBatteryPickupSound() const;
    Sound buildCollisionCrunchSound() const;
    Sound buildLowBatteryBeepSound() const;
    Sound buildMissionClearFanfareSound() const;
    Sound buildSkimTickSound() const;
    Sound buildOverdriveIgniteSound() const;
    Sound buildRelayTickSound() const;
    Sound buildUpgradeInstallSound() const;

    void unloadSoundSafe(Sound& sound);

    bool initialized_ = false;
    bool ready_ = false;
    bool muted_ = false;

    Sound rotorHumSound_{};
    Sound skimWhooshSound_{};
    Sound gateChimeSound_{};
    Sound orbPickupSound_{};
    Sound batteryPickupSound_{};
    Sound collisionCrunchSound_{};
    Sound lowBatteryBeepSound_{};
    Sound missionClearFanfareSound_{};
    Sound skimTickSound_{};
    Sound overdriveIgniteSound_{};
    Sound relayTickSound_{};
    Sound upgradeInstallSound_{};

    float smoothedRotor_ = 0.0f;
    float smoothedSkimVol_ = 0.0f;
    float lowBatteryTimer_ = 0.0f;
    double lastCollisionTime_ = -10.0;
    double lastRelayTickTime_ = -10.0;
};

} // namespace quad

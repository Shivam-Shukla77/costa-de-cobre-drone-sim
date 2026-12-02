#pragma once

#include "core/types.hpp"
#include "engine/model_loader.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace quad {

/**
 * @brief Manages shared and pooled R3D_AnimationPlayer instances for animated
 *        Costa de Cobre world props and encounters.
 *
 * Only allocates animation players for props that are currently loaded with a
 * valid skeleton and animation library; unrigged/static props cleanly fall back
 * to nullptr on every accessor.
 */
class PropAnimator {
public:
    static constexpr int kMaxRelayPlayers = 4;
    static constexpr int kMaxBoatPlayers = 3;

    PropAnimator() = default;
    ~PropAnimator();

    PropAnimator(const PropAnimator&) = delete;
    PropAnimator& operator=(const PropAnimator&) = delete;

    /**
     * @brief Looks up hero animated prop assets in @p loader, caches clip indices,
     *        and allocates/configures shared and pooled R3D_AnimationPlayers.
     */
    bool init(const ModelLoader& loader);

    /**
     * @brief Unloads all owned R3D_AnimationPlayer instances and clears state.
     *        Safe to call repeatedly (idempotent).
     */
    void shutdown();

    /**
     * @brief Smoothly updates playback speeds, clip states, and GPU skinning
     *        poses for all active animated props and encounter pools.
     */
    void update(float dt,
                float windSpeedMps,
                SkyTheme skyTheme,
                bool cargoNearLighthouse,
                const std::vector<WorldEncounter>& encounters,
                const ModelLoader& loader);

    /**
     * @brief Triggers the wake-blast pennant burst animation on race gates.
     */
    void triggerGateCleared();

    /**
     * @brief Returns a shared animation player for @p modelId (or nullptr if not
     *        rigged/animated or unloaded). Supports wind/alert variants via
     *        @p variantKey and @p preferGustOrAlert.
     */
    R3D_AnimationPlayer* getPropPlayer(const std::string& modelId,
                                       int variantKey = 0,
                                       bool preferGustOrAlert = false) const;

    /**
     * @brief Returns the pooled animation player assigned to @p encounterId for
     *        @p modelId, or nullptr if unassigned, unrigged, or unloaded.
     */
    R3D_AnimationPlayer* getEncounterPlayer(int encounterId,
                                            const std::string& modelId) const;

    /** Returns true after init() has succeeded and before shutdown(). */
    bool isReady() const;

    /** Returns the number of currently valid allocated R3D_AnimationPlayer instances. */
    int getActivePlayerCount() const;

private:
    struct SharedPlayerSlot {
        mutable R3D_AnimationPlayer player{};
        bool valid = false;
        int activeClip = -1;
        float currentSpeed = 1.0f;
    };

    struct EncounterPlayerSlot {
        mutable R3D_AnimationPlayer player{};
        bool valid = false;
        int encounterId = -1;
        int activeClip = -1;
        float currentSpeed = 1.0f;
        bool completed = false;
        bool activelyEngaged = false;
        uint64_t lastSeenFrame = 0;
    };

    void updateLighthouse(float dt, SkyTheme skyTheme, bool cargoNearLighthouse, const ModelLoader& loader);
    void updatePalms(float dt, float safeWindMps, const ModelLoader& loader);
    void updateRaceGates(float dt, float safeWindMps, const ModelLoader& loader);
    void updateRelayPool(float dt, const std::vector<WorldEncounter>& encounters, const ModelLoader& loader);
    void updateBoatPool(float dt, float safeWindMps, const std::vector<WorldEncounter>& encounters, const ModelLoader& loader);

    bool initialized_ = false;
    uint64_t frameCounter_ = 0;

    // Lighthouse tower ("beacon_sweep")
    SharedPlayerSlot lighthousePlayer_{};
    int lighthouseClipSweep_ = -1;

    // Coastal palm ("breeze_sway", 2 out-of-phase instancing buckets)
    SharedPlayerSlot palmCalmPlayer_{};
    SharedPlayerSlot palmGustPlayer_{};
    int palmClipSway_ = -1;

    // Race gate ("gate_idle_wind" + burst "gate_cleared")
    SharedPlayerSlot gateIdlePlayer_{};
    SharedPlayerSlot gateBurstPlayer_{};
    int gateClipIdle_ = -1;
    int gateClipCleared_ = -1;
    float gateClearedDurationSec_ = 0.6f;
    float gateBurstTimer_ = 0.0f;

    // RF relay dish pool ("relay_scan", "relay_lock", "relay_hacked")
    std::array<EncounterPlayerSlot, kMaxRelayPlayers> relayPlayers_{};
    int relayClipScan_ = -1;
    int relayClipLock_ = -1;
    int relayClipHacked_ = -1;

    // Trawler boat pool ("sea_cruise", "alert_evade")
    std::array<EncounterPlayerSlot, kMaxBoatPlayers> boatPlayers_{};
    int boatClipCruise_ = -1;
    int boatClipEvade_ = -1;
};

} // namespace quad

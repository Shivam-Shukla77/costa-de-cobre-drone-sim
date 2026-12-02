#pragma once

#include "core/types.hpp"
#include "engine/audio_engine.hpp"
#include "engine/comm_engine.hpp"
#include "engine/control_engine.hpp"
#include "engine/model_loader.hpp"
#include "engine/physics_engine.hpp"
#include "engine/prop_animator.hpp"
#include "engine/render_engine.hpp"
#include "engine/ui_engine.hpp"
#include "engine/world_streamer.hpp"

#include <deque>
#include <string>
#include <vector>

namespace quad {

/**
 * @brief Top-level Costa de Cobre game orchestrator tying WorldStreamer, Physics,
 *        Control, Comm, ModelLoader, Render, Audio, and Almeria Avionics UI together.
 */
class GameWorld {
public:
    GameWorld() = default;
    ~GameWorld();

    bool init(int screenW,
              int screenH,
              const std::string& workspaceRoot,
              QualityPreset initialPreset = QualityPreset::BALANCED,
              int smokeFrames = 0);
    void shutdown();

    /** Runs one frame of input, simulation, rendering, and UI. Returns false when quit requested. */
    bool tick(float rawDt);

private:
    void setupMissionEntities();
    void setupAiSwarm();
    void selectDrone(int index, bool resetTransform);
    void applyUpgradesToPlayerSpec();
    void rebuildPlayerAnimPlayer();
    void unloadAiAnimPlayers();

    void handleHotkeys();
    ControlInput gatherPlayerInput() const;
    void applyUiAction(const UIAction& action);

    void updatePlaying(float dt);
    void updateKineticAndStunts(float simDt, const ControlInput& input, bool effectiveBoost);
    void updateWorldEncounters(float simDt);
    void updateAiDrones(float dt);
    void checkGateAndPickupTriggers(float dt);
    void pushTelemetrySample(float dt);
    void setStatusBanner(const std::string& msg, float durationSec = 2.6f);

    int getProtectedEncounterId() const;
    Vector3 getLaunchPosition() const;
    void addFever(float amount);
    void awardStunt(const char* label, int basePts, int cuGain, float feverGain, bool bumpCombo);
    void bankPendingStunts(bool playAudio = true);
    void bankCopperAtPad(int padId);

    void loadSaveData();
    void saveProgress() const;

    GameHudSnapshot buildHudSnapshot() const;

    std::string workspaceRoot_;
    std::string assetsDir_;
    std::string savePath_;

    // Engines
    PhysicsEngine physics_;
    ControlEngine control_;
    CommEngine comm_;
    ModelLoader loader_;
    RenderEngine render_;
    AudioEngine audio_;
    UIEngine ui_;
    WorldStreamer streamer_;
    PropAnimator propAnimator_;

    // State
    GameScreen screen_ = GameScreen::TITLE_MENU;
    GameScreen workbenchReturnScreen_ = GameScreen::TITLE_MENU;
    GameModeType gameMode_ = GameModeType::FREE_FLIGHT;
    CameraViewMode camMode_ = CameraViewMode::CHASE;
    RenderSettings renderSettings_{};
    bool quitRequested_ = false;
    int smokeFramesRemaining_ = 0;

    int selectedDroneIndex_ = 0;
    const LoadedModelAsset* playerAsset_ = nullptr;
    DroneSpec basePlayerSpec_{};
    DroneSpec playerSpec_{};
    DroneState player_{};
    R3D_AnimationPlayer playerAnim_{};
    bool playerHasAnim_ = false;

    // Kinetic loop, stunts, upgrades & persistent profile
    FlightJuiceState juice_{};
    StuntTracker stunts_{};
    PlayerProfile profile_{};
    float skimTickAccum_ = 0.0f;
    float feverDecayDelay_ = 0.0f;
    float recentInvertedGrace_ = 0.0f;
    float splitSStartAlt_ = 0.0f;
    float needleThreadSec_ = 0.0f;
    float needleCooldown_ = 0.0f;
    float carveCooldown_ = 0.0f;
    float lowBattWarnCooldown_ = 0.0f;
    bool wasBoosting_ = false;
    Vector3 lastLocalWind_{ 0.0f, 0.0f, 0.0f };

    // Streamed world & mission entities
    std::vector<const ArenaCollider*> nearbyColliders_;
    std::vector<const ArenaCollider*> aiColliders_;
    std::vector<WorldEncounter> encounters_;
    std::vector<WindVolume> activeWinds_;
    std::vector<RaceGate> gates_;
    std::vector<PickupItem> pickups_;
    std::vector<AiDrone> aiDrones_;

    // Mission & scoring
    int activeGateIdx_ = 0;
    int gatesCleared_ = 0;
    int currentLap_ = 1;
    int totalLaps_ = 2;
    int score_ = 0;
    int combo_ = 1;
    float comboTimer_ = 0.0f;
    float missionTimer_ = 0.0f;
    float currentLapTimer_ = 0.0f;
    int orbsCollected_ = 0;
    int totalOrbs_ = 0;
    int rivalsTagged_ = 0;

    float simTimeSec_ = 0.0f;
    float smoothFps_ = 60.0f;
    float lastFrameMs_ = 16.6f;
    float scopeSampleAccum_ = 0.0f;
    std::deque<float> altHist_;
    std::deque<float> speedHist_;
    std::deque<float> motorHist_;

    TelemetryPacket lastTelemetry_{};
    std::string statusBanner_;
    float statusBannerTimer_ = 0.0f;
};

} // namespace quad

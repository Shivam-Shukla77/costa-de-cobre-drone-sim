#include "game/game_world.hpp"

#include <raymath.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <tuple>

namespace quad {

namespace {

constexpr size_t kScopeHistoryCap = 96;
constexpr float kOverdriveDurationSec = 8.0f;
constexpr int kUpgradeCosts[5] = { 120, 250, 450, 800, 1400 };

std::string stripTrailingSlashes(std::string s) {
    while (!s.empty() && (s.back() == '/' || s.back() == '\\')) {
        s.pop_back();
    }
    return s;
}

void pushHistory(std::deque<float>& q, float v) {
    if (q.size() >= kScopeHistoryCap) {
        q.pop_front();
    }
    q.push_back(v);
}

DroneSpec computeEffectiveSpec(const DroneSpec& base, const UpgradeLevels& upg) {
    DroneSpec out = base;
    const int motor = std::clamp(upg.motorKv, 0, 5);
    const int lipo  = std::clamp(upg.lipoCRating, 0, 5);
    const int prop  = std::clamp(upg.propPitch, 0, 5);

    out.maxThrustRatio     *= (1.0f + 0.08f * static_cast<float>(motor));
    out.maxSpeedMps        *= (1.0f + 0.07f * static_cast<float>(motor));
    out.batteryDrainPerSec *= std::max(0.45f, 1.0f - 0.08f * static_cast<float>(lipo));
    out.agility            *= (1.0f + 0.09f * static_cast<float>(prop));
    return out;
}

float distanceToColliderSurface(Vector3 pos, float droneRadius, const ArenaCollider& col) {
    if (!col.solid) {
        return 999.0f;
    }
    switch (col.shape) {
        case ColliderShape::SPHERE: {
            const float d = Vector3Distance(pos, col.center) - std::max(0.05f, col.halfExtents.x);
            return std::max(0.0f, d - droneRadius);
        }
        case ColliderShape::BOX: {
            const Vector3 closest = {
                Clamp(pos.x, col.center.x - col.halfExtents.x, col.center.x + col.halfExtents.x),
                Clamp(pos.y, col.center.y - col.halfExtents.y, col.center.y + col.halfExtents.y),
                Clamp(pos.z, col.center.z - col.halfExtents.z, col.center.z + col.halfExtents.z)
            };
            return std::max(0.0f, Vector3Distance(pos, closest) - droneRadius);
        }
        case ColliderShape::CYLINDER: {
            const float dx = pos.x - col.center.x;
            const float dz = pos.z - col.center.z;
            const float horizDist = std::hypot(dx, dz);
            const float radialOut = std::max(0.0f, horizDist - std::max(0.05f, col.halfExtents.x));
            const float vertOut   = std::max(0.0f, std::fabs(pos.y - col.center.y) - std::max(0.05f, col.halfExtents.y));
            const float dist = std::hypot(radialOut, vertOut);
            return std::max(0.0f, dist - droneRadius);
        }
    }
    return 999.0f;
}

int* getUpgradeField(UpgradeLevels& u, int index) {
    switch (index) {
        case 0: return &u.motorKv;
        case 1: return &u.lipoCRating;
        case 2: return &u.propPitch;
        case 3: return &u.carbonArmor;
        case 4: return &u.longAntenna;
        default: return nullptr;
    }
}

} // namespace

GameWorld::~GameWorld() {
    shutdown();
}

bool GameWorld::init(int screenW,
                     int screenH,
                     const std::string& workspaceRoot,
                     QualityPreset initialPreset,
                     int smokeFrames) {
    workspaceRoot_ = stripTrailingSlashes(workspaceRoot);
    assetsDir_ = workspaceRoot_ + "/assets";
    savePath_ = workspaceRoot_ + "/savegame.txt";
    smokeFramesRemaining_ = std::max(0, smokeFrames);

    renderSettings_.qualityPreset = initialPreset;
    renderSettings_.skyTheme = SkyTheme::OUTDOOR_GOLDEN;

    loadSaveData();

    comm_.init(14550, 14551);
    comm_.subscribe(CommTopic::COLLISION_EVENT, [this](const CommMessage& msg) {
        if (msg.value > 3.5f) {
            setStatusBanner("IMPACT WARNING!", 1.5f);
        }
    });

    if (!render_.init(screenW, screenH, initialPreset)) {
        return false;
    }

    render_.loadGroundTextures(assetsDir_ + "/textures");
    render_.applySettings(renderSettings_);

    audio_.init();
    ui_.init(assetsDir_);

    loader_.scanAndLoadDirectory(assetsDir_, &comm_);
    propAnimator_.init(loader_);

    // Stream Las Negras terrain & dynamic coastal encounters
    streamer_.setWindowRadius(initialPreset == QualityPreset::PI_3A_TURBO ? 1 : 2);
    if (!streamer_.init(assetsDir_ + "/terrain/las_negras_dem.bin", true)) {
        TraceLog(LOG_WARNING, "GameWorld: DEM missing at %s/terrain/las_negras_dem.bin; using procedural FBM",
                 assetsDir_.c_str());
    }
    streamer_.update(Vector3{ 0.0f, 0.0f, 0.0f }, encounters_, -1);
    streamer_.gatherActiveWinds(activeWinds_);

    // Prefer perfboard_v2 as initial showcase drone if available
    int defaultIdx = 0;
    const auto& drones = loader_.getDrones();
    for (size_t i = 0; i < drones.size(); ++i) {
        if (drones[i] && drones[i]->id == "perfboard_v2") {
            defaultIdx = static_cast<int>(i);
            break;
        }
    }
    selectDrone(defaultIdx, true);

    setupMissionEntities();
    setupAiSwarm();

    setStatusBanner("COSTA DE COBRE READY // SELECT SORTIE OR LAUNCH", 3.5f);
    comm_.publish(CommTopic::MODE_CHANGED, "GameWorld", "Systems online", 1.0f);
    return true;
}

void GameWorld::shutdown() {
    saveProgress();
    unloadAiAnimPlayers();
    if (playerHasAnim_) {
        R3D_UnloadAnimationPlayer(playerAnim_);
        playerAnim_ = R3D_AnimationPlayer{};
        playerHasAnim_ = false;
    }
    propAnimator_.shutdown();
    streamer_.shutdown();
    loader_.unloadAll();
    ui_.shutdown();
    audio_.shutdown();
    render_.shutdown();
    comm_.shutdown();
}

void GameWorld::unloadAiAnimPlayers() {
    for (AiDrone& ai : aiDrones_) {
        if (ai.hasAnim) {
            R3D_UnloadAnimationPlayer(ai.animPlayer);
            ai.animPlayer = R3D_AnimationPlayer{};
            ai.hasAnim = false;
        }
    }
}

void GameWorld::rebuildPlayerAnimPlayer() {
    if (playerHasAnim_) {
        R3D_UnloadAnimationPlayer(playerAnim_);
        playerAnim_ = R3D_AnimationPlayer{};
        playerHasAnim_ = false;
    }
    if (playerAsset_ && playerAsset_->valid && playerAsset_->hasAnimations && playerAsset_->hasSkeleton) {
        playerAnim_ = R3D_LoadAnimationPlayer(playerAsset_->model.skeleton, playerAsset_->animLib);
        if (R3D_IsAnimationPlayerValid(playerAnim_)) {
            int clipIdx = loader_.findAnimationIndex(playerAsset_, "Spin");
            if (clipIdx < 0) {
                clipIdx = 0;
            }
            R3D_SetAnimationLoop(&playerAnim_, clipIdx, true);
            R3D_PlayAnimation(&playerAnim_, clipIdx);
            R3D_SetAnimationSpeed(&playerAnim_, clipIdx, 0.0f);
            playerHasAnim_ = true;
        }
    }
}

Vector3 GameWorld::getLaunchPosition() const {
    const float h = std::max(WorldStreamer::kSeaLevel, streamer_.sampleHeight(0.0f, 0.0f));
    return Vector3{ 0.0f, h + 0.08f, 0.0f };
}

void GameWorld::applyUpgradesToPlayerSpec() {
    playerSpec_ = computeEffectiveSpec(basePlayerSpec_, profile_.upgrades);
}

void GameWorld::selectDrone(int index, bool resetTransform) {
    const auto& drones = loader_.getDrones();
    if (drones.empty()) {
        playerAsset_ = nullptr;
        basePlayerSpec_ = DroneSpec{ "fallback", "Fallback Quad", "Built-in procedural quadcopter", "" };
        applyUpgradesToPlayerSpec();
        selectedDroneIndex_ = 0;
    } else {
        selectedDroneIndex_ = std::clamp(index, 0, static_cast<int>(drones.size()) - 1);
        playerAsset_ = drones[static_cast<size_t>(selectedDroneIndex_)];
        basePlayerSpec_ = playerAsset_->droneSpec;
        applyUpgradesToPlayerSpec();
        rebuildPlayerAnimPlayer();
    }

    if (resetTransform) {
        const ControllerState savedCtrl = player_.ctrl;
        const bool spotlight = player_.spotlightOn;
        player_ = DroneState{};
        player_.ctrl = savedCtrl;
        player_.spotlightOn = spotlight;
        player_.position = getLaunchPosition();
        player_.orientation = QuaternionIdentity();
        player_.mode = FlightMode::DISARMED;
        control_.resetController(player_);
    }

    comm_.publish(CommTopic::MODEL_LOADED, "Hangar", "Selected " + playerSpec_.displayName, playerSpec_.visualScale);
}

void GameWorld::setupMissionEntities() {
    gates_.clear();
    pickups_.clear();

    for (WorldEncounter& enc : encounters_) {
        enc.active = true;
        enc.completed = false;
        enc.progress = 0.0f;
        if (enc.kind == EncounterKind::CORNICE_SPRINT_GATE) {
            enc.timeRemaining = 35.0f;
        }
    }

    juice_ = FlightJuiceState{};
    stunts_ = StuntTracker{};
    profile_.unbankedCopper = 0;
    skimTickAccum_ = 0.0f;
    feverDecayDelay_ = 0.0f;
    recentInvertedGrace_ = 0.0f;
    splitSStartAlt_ = 0.0f;
    needleThreadSec_ = 0.0f;
    needleCooldown_ = 0.0f;
    carveCooldown_ = 0.0f;
    lowBattWarnCooldown_ = 0.0f;
    wasBoosting_ = false;

    activeGateIdx_ = 0;
    gatesCleared_ = 0;
    currentLap_ = 1;
    totalLaps_ = 2;
    score_ = 0;
    combo_ = 1;
    comboTimer_ = 0.0f;
    missionTimer_ = 0.0f;
    currentLapTimer_ = 0.0f;
    orbsCollected_ = 0;
    totalOrbs_ = 0;
    rivalsTagged_ = 0;

    if (gameMode_ == GameModeType::FREE_FLIGHT) {
        return;
    }

    // Terrain-anchored Las Negras coastal circuit for structured modes
    const std::vector<std::tuple<float, float, float, float, Color>> gateSpecs = {
        {   0.0f, -14.0f,  2.8f,   0.0f, Color{ 217, 119,  54, 255 } },
        {  14.0f, -32.0f,  4.0f, -35.0f, Color{ 234, 179,   8, 255 } },
        {  36.0f, -26.0f,  4.8f, -80.0f, Color{ 107, 142,  78, 255 } },
        {  42.0f,   2.0f,  4.2f,-120.0f, Color{ 200,  75,  49, 255 } },
        {  22.0f,  28.0f,  4.6f,-160.0f, Color{ 234, 179,   8, 255 } },
        { -14.0f,  34.0f,  4.0f, 165.0f, Color{ 217, 119,  54, 255 } },
        { -34.0f,  14.0f,  4.5f, 115.0f, Color{ 107, 142,  78, 255 } },
        { -24.0f, -12.0f,  3.5f,  55.0f, Color{ 200,  75,  49, 255 } },
    };

    for (size_t i = 0; i < gateSpecs.size(); ++i) {
        const float gx = std::get<0>(gateSpecs[i]);
        const float gz = std::get<1>(gateSpecs[i]);
        const float agl = std::get<2>(gateSpecs[i]);
        const float groundY = std::max(WorldStreamer::kSeaLevel, streamer_.sampleHeight(gx, gz));

        RaceGate g;
        g.index = static_cast<int>(i);
        g.position = Vector3{ gx, groundY + agl, gz };
        g.yawDeg = std::get<3>(gateSpecs[i]);
        g.baseColor = std::get<4>(gateSpecs[i]);
        g.passRadius = 2.65f;
        g.passed = false;
        gates_.push_back(g);
    }

    const std::vector<std::tuple<float, float, float>> orbSpecs = {
        {   0.0f,  -8.0f, 2.6f },
        {  24.0f, -30.0f, 4.5f },
        {  40.0f, -12.0f, 4.2f },
        {  34.0f,  16.0f, 4.0f },
        {   6.0f,  34.0f, 4.2f },
        { -24.0f,  26.0f, 4.5f },
        { -34.0f,  -2.0f, 4.2f },
        { -16.0f, -20.0f, 3.6f },
        {  14.0f,   2.0f, 6.2f },
        { -12.0f,   4.0f, 5.8f },
    };
    int nextId = 1;
    for (size_t i = 0; i < orbSpecs.size(); ++i) {
        const float ox = std::get<0>(orbSpecs[i]);
        const float oz = std::get<1>(orbSpecs[i]);
        const float agl = std::get<2>(orbSpecs[i]);
        const float groundY = std::max(WorldStreamer::kSeaLevel, streamer_.sampleHeight(ox, oz));

        PickupItem item;
        item.id = nextId++;
        item.kind = PickupKind::DATA_ORB;
        item.position = Vector3{ ox, groundY + agl, oz };
        item.radius = 1.55f;
        item.active = true;
        item.bobPhase = static_cast<float>(i) * 0.7f;
        pickups_.push_back(item);
    }
    totalOrbs_ = static_cast<int>(orbSpecs.size());

    const std::vector<std::tuple<float, float, float>> battSpecs = {
        {   5.0f,  -5.0f, 1.8f },
        {  28.0f, -36.0f, 2.6f },
        {  44.0f,  10.0f, 2.5f },
        {  -8.0f,  38.0f, 2.5f },
        { -32.0f, -14.0f, 2.5f },
    };
    for (size_t i = 0; i < battSpecs.size(); ++i) {
        const float bx = std::get<0>(battSpecs[i]);
        const float bz = std::get<1>(battSpecs[i]);
        const float agl = std::get<2>(battSpecs[i]);
        const float groundY = std::max(WorldStreamer::kSeaLevel, streamer_.sampleHeight(bx, bz));

        PickupItem item;
        item.id = nextId++;
        item.kind = PickupKind::BATTERY_CELL;
        item.position = Vector3{ bx, groundY + agl, bz };
        item.radius = 1.65f;
        item.active = true;
        item.bobPhase = static_cast<float>(i) * 1.1f;
        pickups_.push_back(item);
    }
}

void GameWorld::setupAiSwarm() {
    unloadAiAnimPlayers();
    aiDrones_.clear();

    const LoadedModelAsset* rivalAsset = loader_.findById("rival_drone");
    if (!rivalAsset) {
        rivalAsset = playerAsset_;
    }

    const std::vector<std::vector<std::tuple<float, float, float>>> pathSpecs = {
        {
            { -18.0f, -16.0f, 6.5f }, { 16.0f, -18.0f, 7.2f },
            {  24.0f,  14.0f, 7.8f }, { -20.0f, 16.0f, 6.8f }
        },
        {
            {  30.0f, -26.0f, 7.5f }, { 38.0f,  12.0f, 6.5f },
            {  -4.0f,  32.0f, 8.2f }, { -32.0f, -8.0f, 7.2f }
        },
        {
            {   0.0f, -36.0f, 8.8f }, { 32.0f, -10.0f, 9.2f },
            {   8.0f,  26.0f, 8.5f }, { -28.0f,  8.0f, 9.0f }
        }
    };

    const int rivalClipIdx = [&]() {
        const int idx = loader_.findAnimationIndex(rivalAsset, "Spin");
        return (idx >= 0) ? idx : 0;
    }();

    for (size_t i = 0; i < pathSpecs.size(); ++i) {
        AiDrone ai;
        ai.id = static_cast<int>(i + 1);
        ai.modelId = rivalAsset ? rivalAsset->id : "";
        ai.currentWaypoint = 0;
        ai.phaseOffset = static_cast<float>(i) * 1.4f;

        for (const auto& [wx, wz, agl] : pathSpecs[i]) {
            const float terrainH = std::max(WorldStreamer::kSeaLevel, streamer_.sampleHeight(wx, wz));
            ai.waypoints.push_back(Vector3{ wx, terrainH + agl, wz });
        }

        ai.spec.id = "rival_" + std::to_string(i + 1);
        ai.spec.displayName = "Patrol Drone #" + std::to_string(i + 1);
        ai.spec.massKg = 0.08f;
        ai.spec.maxThrustRatio = 2.85f;
        ai.spec.maxSpeedMps = 13.5f + static_cast<float>(i) * 2.0f;
        ai.spec.agility = 1.15f;
        ai.spec.dragCoeff = 0.48f;
        ai.spec.batteryDrainPerSec = 0.0f;
        ai.spec.visualScale = rivalAsset ? rivalAsset->recommendedScale : 10.0f;
        ai.spec.collisionRadius = 0.85f;

        ai.state.position = ai.waypoints[0];
        ai.state.armed = true;
        ai.state.grounded = false;
        ai.state.mode = FlightMode::AI_PATROL;
        ai.state.ctrl.targetAltitude = ai.waypoints[0].y;
        ai.state.batteryPct = 100.0f;
        ai.state.hullPct = 100.0f;

        if (rivalAsset && rivalAsset->valid && rivalAsset->hasAnimations && rivalAsset->hasSkeleton) {
            ai.animPlayer = R3D_LoadAnimationPlayer(rivalAsset->model.skeleton, rivalAsset->animLib);
            if (R3D_IsAnimationPlayerValid(ai.animPlayer)) {
                R3D_SetAnimationLoop(&ai.animPlayer, rivalClipIdx, true);
                R3D_PlayAnimation(&ai.animPlayer, rivalClipIdx);
                R3D_SetAnimationSpeed(&ai.animPlayer, rivalClipIdx, 12.0f);
                ai.hasAnim = true;
            }
        }
        aiDrones_.push_back(ai);
    }
}

void GameWorld::setStatusBanner(const std::string& msg, float durationSec) {
    statusBanner_ = msg;
    statusBannerTimer_ = durationSec;
}

int GameWorld::getProtectedEncounterId() const {
    if (juice_.carryingCargo && juice_.activeCargoPadId >= 0) {
        return juice_.activeCargoPadId;
    }
    return -1;
}

void GameWorld::addFever(float amount) {
    if (juice_.overdriveTimer > 0.0f || amount <= 0.0f) {
        return;
    }
    juice_.feverPct = std::min(100.0f, juice_.feverPct + amount);
    feverDecayDelay_ = 5.0f;
}

void GameWorld::awardStunt(const char* label, int basePts, int cuGain, float feverGain, bool bumpCombo) {
    const int odMult = (juice_.overdriveTimer > 0.0f) ? 2 : 1;
    if (bumpCombo) {
        combo_ = std::min(8, combo_ + 1);
        comboTimer_ = 7.0f;
    }
    const int pts = basePts * combo_ * odMult;
    const int cu = cuGain * odMult;

    stunts_.pendingScore += pts;
    stunts_.pendingCopper += cu;
    stunts_.settleSec = 0.0f;
    stunts_.lastTrickLabel = TextFormat("%s +%d Cu", label, cu);
    stunts_.trickBannerTimer = 1.65f;

    addFever(feverGain);
}

void GameWorld::bankPendingStunts(bool playAudio) {
    if (stunts_.pendingScore <= 0 && stunts_.pendingCopper <= 0) {
        return;
    }
    const int bankedPts = stunts_.pendingScore;
    const int bankedCu  = stunts_.pendingCopper;
    score_ += bankedPts;
    profile_.unbankedCopper += bankedCu;
    if (score_ > profile_.highScore) {
        profile_.highScore = score_;
    }

    stunts_.pendingScore = 0;
    stunts_.pendingCopper = 0;
    stunts_.settleSec = 0.0f;
    stunts_.lastTrickLabel = TextFormat("BANKED +%d PTS (+%d Cu)", bankedPts, bankedCu);
    stunts_.trickBannerTimer = 1.6f;

    if (playAudio) {
        audio_.playGatePass(combo_);
    }
}

void GameWorld::bankCopperAtPad(int padId) {
    (void)padId;
    bankPendingStunts(false);
    if (profile_.unbankedCopper <= 0) {
        return;
    }
    const int gained = profile_.unbankedCopper;
    profile_.copperCredits += gained;
    profile_.unbankedCopper = 0;
    audio_.playUpgradeInstall();
    saveProgress();
    setStatusBanner(TextFormat("PAD BANK // +%d Cu SECURED (%d Cu TOTAL)", gained, profile_.copperCredits), 2.6f);
}

void GameWorld::applyUiAction(const UIAction& action) {
    switch (action.type) {
        case UIActionType::NONE:
            break;

        case UIActionType::START_GAME:
            if (action.intParam >= 0 && action.intParam < static_cast<int>(loader_.getDrones().size())) {
                selectDrone(action.intParam, true);
            }
            streamer_.update(Vector3{ 0.0f, 0.0f, 0.0f }, encounters_, -1);
            streamer_.gatherActiveWinds(activeWinds_);
            setupMissionEntities();
            setupAiSwarm();
            selectDrone(selectedDroneIndex_, true);
            player_.armed = true;
            player_.mode = FlightMode::STABILIZE_HOVER;
            player_.ctrl.targetAltitude = player_.position.y;
            screen_ = GameScreen::PLAYING;
            if (camMode_ == CameraViewMode::SHOWCASE) {
                camMode_ = CameraViewMode::CHASE;
            }
            setStatusBanner("MOTORS ARMED // HOLD SPACE TO LAUNCH", 3.0f);
            comm_.publish(CommTopic::MODE_CHANGED, "Mission", "Flight started", static_cast<float>(gameMode_));
            break;

        case UIActionType::OPEN_HANGAR:
            screen_ = GameScreen::HANGAR_SELECT;
            camMode_ = CameraViewMode::SHOWCASE;
            player_.armed = false;
            player_.mode = FlightMode::DISARMED;
            player_.position = getLaunchPosition();
            player_.velocity = Vector3{ 0.0f, 0.0f, 0.0f };
            player_.orientation = QuaternionIdentity();
            control_.resetController(player_);
            break;

        case UIActionType::OPEN_WORKBENCH:
            if (screen_ != GameScreen::WORKBENCH_UPGRADES) {
                workbenchReturnScreen_ = screen_;
                screen_ = GameScreen::WORKBENCH_UPGRADES;
            }
            break;

        case UIActionType::CLOSE_WORKBENCH:
            if (screen_ == GameScreen::WORKBENCH_UPGRADES) {
                screen_ = workbenchReturnScreen_;
            }
            break;

        case UIActionType::BACK_TO_TITLE:
            screen_ = GameScreen::TITLE_MENU;
            camMode_ = CameraViewMode::SHOWCASE;
            selectDrone(selectedDroneIndex_, true);
            streamer_.update(Vector3{ 0.0f, 0.0f, 0.0f }, encounters_, -1);
            streamer_.gatherActiveWinds(activeWinds_);
            break;

        case UIActionType::RESUME_GAME:
            if (screen_ == GameScreen::PAUSED) {
                screen_ = GameScreen::PLAYING;
            }
            break;

        case UIActionType::RESTART_MISSION:
            streamer_.update(Vector3{ 0.0f, 0.0f, 0.0f }, encounters_, -1);
            streamer_.gatherActiveWinds(activeWinds_);
            setupMissionEntities();
            setupAiSwarm();
            selectDrone(selectedDroneIndex_, true);
            player_.armed = true;
            player_.mode = FlightMode::STABILIZE_HOVER;
            player_.ctrl.targetAltitude = player_.position.y;
            screen_ = GameScreen::PLAYING;
            setStatusBanner("SORTIE RESET // READY FOR TAKEOFF", 2.5f);
            break;

        case UIActionType::SELECT_DRONE:
            selectDrone(action.intParam, true);
            break;

        case UIActionType::RESCAN_MODELS: {
            const bool found = loader_.rescanNewAssets(assetsDir_, &comm_);
            if (found) {
                propAnimator_.init(loader_);
            }
            setStatusBanner(found ? "NEW 3D MODELS LOADED!" : "ASSET SCAN COMPLETE (UP TO DATE)", 2.5f);
            break;
        }

        case UIActionType::SET_GAME_MODE:
            gameMode_ = static_cast<GameModeType>(std::clamp(action.intParam, 0, 3));
            break;

        case UIActionType::SET_FLIGHT_MODE: {
            const FlightMode nextMode = static_cast<FlightMode>(std::clamp(action.intParam, 0, 4));
            player_.mode = nextMode;
            player_.armed = (nextMode != FlightMode::DISARMED);
            if (nextMode == FlightMode::STABILIZE_HOVER) {
                player_.ctrl.targetAltitude = std::max(0.08f, player_.position.y);
            }
            comm_.publish(CommTopic::MODE_CHANGED, "Control", "Flight mode changed", static_cast<float>(nextMode));
            break;
        }

        case UIActionType::SET_SKY_THEME:
            renderSettings_.skyTheme = static_cast<SkyTheme>(std::clamp(action.intParam, 0, 2));
            render_.applySettings(renderSettings_);
            break;

        case UIActionType::SET_CAMERA_MODE:
            camMode_ = static_cast<CameraViewMode>(std::clamp(action.intParam, 0, 3));
            break;

        case UIActionType::SET_QUALITY_PRESET: {
            renderSettings_.qualityPreset = static_cast<QualityPreset>(std::clamp(action.intParam, 0, 2));
            render_.applySettings(renderSettings_);
            const int targetRadius = (renderSettings_.qualityPreset == QualityPreset::PI_3A_TURBO) ? 1 : 2;
            streamer_.setWindowRadius(targetRadius);
            streamer_.update(player_.position, encounters_, getProtectedEncounterId());
            streamer_.gatherActiveWinds(activeWinds_);
            setStatusBanner("QUALITY: " + action.strParam, 1.8f);
            break;
        }

        case UIActionType::TOGGLE_SPOTLIGHT:
            player_.spotlightOn = !player_.spotlightOn;
            break;

        case UIActionType::TOGGLE_MUTE:
            audio_.setMuted(!audio_.isMuted());
            break;

        case UIActionType::TOGGLE_BLOOM:
            renderSettings_.enableBloom = (action.intParam != 0);
            render_.applySettings(renderSettings_);
            break;

        case UIActionType::TOGGLE_SSAO:
            renderSettings_.enableSsao = (action.intParam != 0);
            render_.applySettings(renderSettings_);
            break;

        case UIActionType::UPDATE_PID:
            comm_.publish(CommTopic::FLIGHT_COMMAND, "PIDTuner", "Gain updated", action.floatParam);
            break;

        case UIActionType::APPLY_PRESET_PID:
            control_.applyPidPreset(player_.ctrl, action.intParam);
            setStatusBanner("PID PRESET APPLIED: " + action.strParam, 2.0f);
            break;

        case UIActionType::BUY_UPGRADE: {
            int* tierPtr = getUpgradeField(profile_.upgrades, action.intParam);
            if (tierPtr && *tierPtr >= 0 && *tierPtr < 5) {
                const int cost = kUpgradeCosts[*tierPtr];
                if (profile_.copperCredits >= cost) {
                    profile_.copperCredits -= cost;
                    ++(*tierPtr);
                    applyUpgradesToPlayerSpec();
                    audio_.playUpgradeInstall();
                    saveProgress();
                    setStatusBanner(TextFormat("INSTALLED %s TIER %d/5", action.strParam.c_str(), *tierPtr), 2.4f);
                }
            }
            break;
        }

        case UIActionType::BANK_COPPER:
            bankCopperAtPad(action.intParam);
            break;

        case UIActionType::QUIT_GAME:
            quitRequested_ = true;
            break;
    }
}

void GameWorld::handleHotkeys() {
    if (IsKeyPressed(KEY_M)) {
        audio_.setMuted(!audio_.isMuted());
    }

    if (IsKeyPressed(KEY_U)) {
        if (screen_ == GameScreen::WORKBENCH_UPGRADES) {
            screen_ = workbenchReturnScreen_;
            return;
        } else if (screen_ == GameScreen::PLAYING ||
                   screen_ == GameScreen::PAUSED ||
                   screen_ == GameScreen::TITLE_MENU ||
                   screen_ == GameScreen::HANGAR_SELECT) {
            workbenchReturnScreen_ = screen_;
            screen_ = GameScreen::WORKBENCH_UPGRADES;
            return;
        }
    }

    if (IsKeyPressed(KEY_ESCAPE)) {
        if (screen_ == GameScreen::PLAYING) {
            screen_ = GameScreen::PAUSED;
            return;
        } else if (screen_ == GameScreen::PAUSED) {
            screen_ = GameScreen::PLAYING;
            return;
        } else if (screen_ == GameScreen::WORKBENCH_UPGRADES) {
            screen_ = workbenchReturnScreen_;
            return;
        } else if (screen_ == GameScreen::HANGAR_SELECT) {
            applyUiAction(UIAction{ UIActionType::BACK_TO_TITLE, 0, 0.0f, "" });
            return;
        } else if (screen_ == GameScreen::TITLE_MENU) {
            quitRequested_ = true;
            return;
        }
    }

    if (screen_ == GameScreen::PLAYING) {
        if (IsKeyPressed(KEY_P) || IsKeyPressed(KEY_TAB)) {
            screen_ = GameScreen::PAUSED;
            return;
        }
        if (IsKeyPressed(KEY_T)) {
            ui_.toggleTuner();
        }
        if (IsKeyPressed(KEY_C) || IsKeyPressed(KEY_F)) {
            const int next = (static_cast<int>(camMode_) + 1) % 3;
            camMode_ = static_cast<CameraViewMode>(next);
        }
        if (IsKeyPressed(KEY_L)) {
            player_.spotlightOn = !player_.spotlightOn;
        }
        if (IsKeyPressed(KEY_H)) {
            if (player_.mode == FlightMode::STABILIZE_HOVER) {
                player_.mode = FlightMode::SPORT_ANGLE;
                setStatusBanner("FLIGHT MODE: SPORT ANGLE", 1.8f);
            } else if (player_.mode == FlightMode::SPORT_ANGLE) {
                player_.mode = FlightMode::ACRO_RATE;
                setStatusBanner("FLIGHT MODE: ACRO RATE", 1.8f);
            } else {
                player_.mode = FlightMode::STABILIZE_HOVER;
                player_.ctrl.targetAltitude = std::max(0.08f, player_.position.y);
                player_.armed = true;
                setStatusBanner("FLIGHT MODE: STABILIZE HOVER", 1.8f);
            }
            comm_.publish(CommTopic::MODE_CHANGED, "Pilot", "Switched flight mode", static_cast<float>(player_.mode));
        }
        if (IsKeyPressed(KEY_X)) {
            player_.armed = false;
            player_.mode = FlightMode::DISARMED;
            setStatusBanner("MOTORS DISARMED", 1.8f);
        }
        if (IsKeyPressed(KEY_R)) {
            applyUiAction(UIAction{ UIActionType::RESTART_MISSION, 0, 0.0f, "" });
        }
    } else if (screen_ == GameScreen::PAUSED) {
        if (IsKeyPressed(KEY_P) || IsKeyPressed(KEY_TAB)) {
            screen_ = GameScreen::PLAYING;
        }
    }
}

ControlInput GameWorld::gatherPlayerInput() const {
    ControlInput in;

    if (IsKeyDown(KEY_SPACE)) {
        in.throttle += 1.0f;
    }
    if (IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_Z)) {
        in.throttle -= 1.0f;
    }

    in.pitch = static_cast<float>(IsKeyDown(KEY_S) || IsKeyDown(KEY_DOWN))
             - static_cast<float>(IsKeyDown(KEY_W) || IsKeyDown(KEY_UP));
    in.roll  = static_cast<float>(IsKeyDown(KEY_A))
             - static_cast<float>(IsKeyDown(KEY_D));
    in.yaw   = static_cast<float>(IsKeyDown(KEY_Q) || IsKeyDown(KEY_LEFT))
             - static_cast<float>(IsKeyDown(KEY_E) || IsKeyDown(KEY_RIGHT));

    in.boost = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
    in.brake = IsKeyDown(KEY_B);
    return in;
}

void GameWorld::updateAiDrones(float dt) {
    for (AiDrone& ai : aiDrones_) {
        if (ai.tagged) {
            if (gameMode_ == GameModeType::FREE_FLIGHT) {
                ai.respawnTimer -= dt;
                if (ai.respawnTimer <= 0.0f) {
                    ai.tagged = false;
                    // Re-anchor around player's current coastal zone
                    const float angle = ai.phaseOffset + simTimeSec_ * 0.4f;
                    const float rx = player_.position.x + std::cos(angle) * 34.0f;
                    const float rz = player_.position.z + std::sin(angle) * 34.0f;
                    const float h = std::max(WorldStreamer::kSeaLevel, streamer_.sampleHeight(rx, rz));
                    ai.state.position = Vector3{ rx, h + 10.0f, rz };
                    ai.state.velocity = Vector3Zero();
                    ai.state.ctrl.targetAltitude = ai.state.position.y;
                }
            }
            continue;
        }

        // In open-world FREE_FLIGHT, keep patrol loop roaming near the player's coastal corridor
        if (gameMode_ == GameModeType::FREE_FLIGHT && !ai.waypoints.empty()) {
            const float distFromPlayer = Vector3Distance(ai.state.position, player_.position);
            if (distFromPlayer > 145.0f) {
                const float baseAng = ai.phaseOffset;
                for (size_t k = 0; k < ai.waypoints.size(); ++k) {
                    const float a = baseAng + static_cast<float>(k) * (PI * 0.5f);
                    const float wx = player_.position.x + std::cos(a) * 36.0f;
                    const float wz = player_.position.z + std::sin(a) * 36.0f;
                    const float wh = std::max(WorldStreamer::kSeaLevel, streamer_.sampleHeight(wx, wz));
                    ai.waypoints[k] = Vector3{ wx, wh + 8.5f + 1.5f * static_cast<float>(k % 2), wz };
                }
                ai.state.position = ai.waypoints[0];
                ai.state.velocity = Vector3Zero();
                ai.state.ctrl.targetAltitude = ai.waypoints[0].y;
                ai.currentWaypoint = 1 % static_cast<int>(ai.waypoints.size());
            }
        }

        Vector3 targetWp = ai.state.position;
        if (!ai.waypoints.empty()) {
            Vector3& wp = ai.waypoints[static_cast<size_t>(ai.currentWaypoint)];
            const float wpGround = std::max(WorldStreamer::kSeaLevel, streamer_.sampleHeight(wp.x, wp.z));
            if (wp.y < wpGround + 5.0f) {
                wp.y = wpGround + 7.5f;
            }
            targetWp = wp;
            if (Vector3Distance(ai.state.position, wp) < 2.6f) {
                ai.currentWaypoint = (ai.currentWaypoint + 1) % static_cast<int>(ai.waypoints.size());
            }
        }

        const float aiGroundY = streamer_.sampleHeight(ai.state.position.x, ai.state.position.z);
        Vector3 toWp = Vector3Subtract(targetWp, ai.state.position);
        toWp.y = 0.0f;
        const float horizLen = Vector3Length(toWp);
        const Vector3 aheadDir = (horizLen > 0.1f) ? Vector3Scale(toWp, 1.0f / horizLen) : Vector3{ 0.0f, 0.0f, -1.0f };
        const float aheadGroundY = streamer_.sampleHeight(ai.state.position.x + aheadDir.x * 10.0f,
                                                          ai.state.position.z + aheadDir.z * 10.0f);
        const float minSafeAltY = std::max({ WorldStreamer::kSeaLevel, aiGroundY, aheadGroundY }) + 4.5f;

        const ControlInput aiInput = control_.computeAiWaypointControl(ai, dt, minSafeAltY);
        const MotorMix aiMix = control_.updatePlayerControl(ai.state, ai.spec, aiInput, dt);

        streamer_.gatherNearbyColliders(ai.state.position, 8.0f, aiColliders_);
        const Vector3 aiWind = (renderSettings_.skyTheme == SkyTheme::INDOOR_HANGAR)
            ? Vector3Zero()
            : streamer_.sampleWindAt(ai.state.position, simTimeSec_);
        physics_.stepDrone(ai.state, ai.spec, aiMix, aiColliders_, dt, aiGroundY, aiWind, 1.0f);

        if (ai.hasAnim && ai.animPlayer.activeAnimIndex >= 0) {
            R3D_SetAnimationSpeed(&ai.animPlayer, ai.animPlayer.activeAnimIndex, aiMix.animSpeedMultiplier);
            R3D_UpdateAnimationPlayer(&ai.animPlayer, dt);
        }
    }
}

void GameWorld::updateKineticAndStunts(float simDt, const ControlInput& input, bool effectiveBoost) {
    (void)input;

    if (stunts_.trickBannerTimer > 0.0f) {
        stunts_.trickBannerTimer = std::max(0.0f, stunts_.trickBannerTimer - simDt);
    }
    if (needleCooldown_ > 0.0f) {
        needleCooldown_ = std::max(0.0f, needleCooldown_ - simDt);
    }
    if (carveCooldown_ > 0.0f) {
        carveCooldown_ = std::max(0.0f, carveCooldown_ - simDt);
    }

    const float groundY = streamer_.sampleHeight(player_.position.x, player_.position.z);
    const float surfaceY = (groundY < 0.05f) ? WorldStreamer::kSeaLevel : groundY;
    juice_.aglMeters = std::max(0.0f, player_.position.y - surfaceY);

    float minObsDist = 999.0f;
    for (const ArenaCollider* col : nearbyColliders_) {
        if (!col) continue;
        minObsDist = std::min(minObsDist, distanceToColliderSurface(player_.position, playerSpec_.collisionRadius, *col));
    }
    juice_.nearestObstacleDist = minObsDist;

    const float horizSpeed = std::hypot(player_.velocity.x, player_.velocity.z);
    const float totalSpeed = Vector3Length(player_.velocity);
    const bool overdriving = (juice_.overdriveTimer > 0.0f);

    juice_.isSkimming = player_.armed && !player_.grounded && horizSpeed > 4.5f &&
                        (juice_.aglMeters < 2.4f || juice_.nearestObstacleDist < 2.2f);
    juice_.isRazorSkim = player_.armed && !player_.grounded && horizSpeed > 8.0f &&
                         (juice_.aglMeters < 1.15f || juice_.nearestObstacleDist < 1.15f);

    const float lipoMult = 1.0f + 0.18f * static_cast<float>(profile_.upgrades.lipoCRating);

    if (overdriving) {
        juice_.boostCapacitorPct = 100.0f;
    } else if (effectiveBoost) {
        const float drainRate = 26.0f / (1.0f + 0.12f * static_cast<float>(profile_.upgrades.lipoCRating));
        juice_.boostCapacitorPct = std::max(0.0f, juice_.boostCapacitorPct - drainRate * simDt);
    } else if (juice_.isSkimming) {
        const float chargeRate = (juice_.isRazorSkim ? 44.0f : 24.0f) * lipoMult;
        juice_.boostCapacitorPct = std::min(100.0f, juice_.boostCapacitorPct + chargeRate * simDt);
    } else if (player_.grounded && juice_.nearbyPadId >= 0) {
        juice_.boostCapacitorPct = std::min(100.0f, juice_.boostCapacitorPct + 45.0f * simDt);
    } else {
        juice_.boostCapacitorPct = std::min(100.0f, juice_.boostCapacitorPct + 3.2f * simDt);
    }

    // Skim ticks & fever accumulation
    if (juice_.isSkimming) {
        stunts_.skimSec += simDt;
        skimTickAccum_ += simDt;
        const float tickInterval = juice_.isRazorSkim ? 0.30f : 0.48f;
        if (skimTickAccum_ >= tickInterval) {
            skimTickAccum_ -= tickInterval;
            audio_.playSkimTick(combo_);

            const int odMult = overdriving ? 2 : 1;
            const int pts = (juice_.isRazorSkim ? 45 : 25) * combo_ * odMult;
            const int cu  = (juice_.isRazorSkim ? 3 : 2) * odMult;
            stunts_.pendingScore += pts;
            stunts_.pendingCopper += cu;
            stunts_.settleSec = 0.0f;
            addFever(juice_.isRazorSkim ? 10.5f : 6.0f);

            stunts_.lastTrickLabel = juice_.isRazorSkim
                ? TextFormat("RAZOR SKIM! (+%d Cu pend)", stunts_.pendingCopper)
                : TextFormat("GROUND SKIM (+%d Cu pend)", stunts_.pendingCopper);
            stunts_.trickBannerTimer = 1.15f;
        }
    } else {
        skimTickAccum_ = 0.0f;
    }

    // Gentle fever decay only after prolonged coasting outside Overdrive
    if (!overdriving) {
        if (feverDecayDelay_ > 0.0f) {
            feverDecayDelay_ = std::max(0.0f, feverDecayDelay_ - simDt);
        } else if (juice_.feverPct > 0.0f) {
            juice_.feverPct = std::max(0.0f, juice_.feverPct - 2.5f * simDt);
        }
    }

    // Airborne Stunt Detection
    const Vector3 droneUp = Vector3RotateByQuaternion(Vector3{ 0.0f, 1.0f, 0.0f }, player_.orientation);

    if (player_.armed && !player_.grounded && juice_.aglMeters > 0.45f) {
        // 1. Barrel Roll (360 deg body Z rotation)
        if (std::fabs(player_.angularVel.z) > 0.85f) {
            stunts_.accumRollRad += player_.angularVel.z * simDt;
        } else {
            stunts_.accumRollRad *= std::exp(-3.5f * simDt);
        }
        if (std::fabs(stunts_.accumRollRad) >= 5.65f) {
            stunts_.accumRollRad = 0.0f;
            awardStunt("BARREL ROLL!", 320, 8, 14.0f, true);
        }

        // 2. Flip (360 deg body X rotation)
        if (std::fabs(player_.angularVel.x) > 0.85f) {
            stunts_.accumPitchRad += player_.angularVel.x * simDt;
        } else {
            stunts_.accumPitchRad *= std::exp(-3.5f * simDt);
        }
        if (std::fabs(stunts_.accumPitchRad) >= 5.65f) {
            const bool backflip = (stunts_.accumPitchRad > 0.0f);
            stunts_.accumPitchRad = 0.0f;
            awardStunt(backflip ? "BACKFLIP!" : "FRONTFLIP!", 350, 9, 16.0f, true);
        }

        // 3. Inverted Flight & Split-S Pullout
        if (droneUp.y < -0.35f) {
            stunts_.invertedSec += simDt;
            recentInvertedGrace_ = 1.6f;
            splitSStartAlt_ = std::max(splitSStartAlt_, player_.position.y);
            if (stunts_.invertedSec >= 1.0f) {
                stunts_.invertedSec = 0.0f;
                awardStunt("INVERTED FLIGHT!", 260, 7, 14.0f, true);
            }
        } else {
            stunts_.invertedSec = 0.0f;
            if (recentInvertedGrace_ > 0.0f) {
                recentInvertedGrace_ = std::max(0.0f, recentInvertedGrace_ - simDt);
                if (droneUp.y > 0.70f && totalSpeed > 11.0f && (splitSStartAlt_ - player_.position.y) > 2.8f) {
                    recentInvertedGrace_ = 0.0f;
                    splitSStartAlt_ = 0.0f;
                    awardStunt("SPLIT-S MANEUVER!", 460, 12, 20.0f, true);
                }
            }
        }

        // 4. Needle Thread (high-speed tight obstacle clearance)
        if (needleCooldown_ <= 0.0f && juice_.nearestObstacleDist < 1.35f && horizSpeed > 9.5f) {
            needleThreadSec_ += simDt;
            if (needleThreadSec_ >= 0.16f) {
                needleThreadSec_ = 0.0f;
                needleCooldown_ = 2.5f;
                audio_.playSkimTick(combo_);
                awardStunt("NEEDLE THREAD!", 400, 10, 18.0f, true);
            }
        } else {
            needleThreadSec_ = 0.0f;
        }

        // 5. High-G Canyon Carve
        if (carveCooldown_ <= 0.0f && std::fabs(player_.roll) > 0.78f && horizSpeed > 11.5f && juice_.aglMeters < 3.8f) {
            carveCooldown_ = 2.8f;
            awardStunt("CANYON CARVE!", 220, 6, 10.0f, false);
        }

        // 6. Bank-or-Bail Settle Timer (0.9s level recovery banks pending score/copper)
        if (stunts_.pendingScore > 0 || stunts_.pendingCopper > 0) {
            if (droneUp.y > 0.84f && Vector3Length(player_.angularVel) < 2.3f && !juice_.isSkimming) {
                stunts_.settleSec += simDt;
                if (stunts_.settleSec >= 0.90f) {
                    bankPendingStunts(true);
                }
            } else {
                stunts_.settleSec = 0.0f;
            }
        }
    } else {
        stunts_.accumRollRad = 0.0f;
        stunts_.accumPitchRad = 0.0f;
        stunts_.invertedSec = 0.0f;
        needleThreadSec_ = 0.0f;
        // Soft touchdown safely banks pending tricks
        if (player_.grounded && player_.impactImpulse < 2.5f && (stunts_.pendingScore > 0 || stunts_.pendingCopper > 0)) {
            bankPendingStunts(true);
        }
    }
}

void GameWorld::updateWorldEncounters(float simDt) {
    juice_.nearbyPadId = -1;

    const float antennaMult = 1.0f + 0.12f * static_cast<float>(profile_.upgrades.longAntenna);
    const int odMult = (juice_.overdriveTimer > 0.0f) ? 2 : 1;
    const float horizSpeed = std::hypot(player_.velocity.x, player_.velocity.z);

    for (WorldEncounter& enc : encounters_) {
        if (!enc.active || enc.completed) {
            continue;
        }

        if (enc.kind == EncounterKind::RIVAL_INTERCEPT) {
            enc.position.x += enc.velocity.x * simDt;
            enc.position.z += enc.velocity.z * simDt;
            const float cMinX = static_cast<float>(enc.chunkX) * WorldStreamer::kChunkSize + 8.0f;
            const float cMaxX = cMinX + WorldStreamer::kChunkSize - 16.0f;
            const float cMinZ = static_cast<float>(enc.chunkZ) * WorldStreamer::kChunkSize + 8.0f;
            const float cMaxZ = cMinZ + WorldStreamer::kChunkSize - 16.0f;
            if (enc.position.x < cMinX || enc.position.x > cMaxX) {
                enc.position.x = std::clamp(enc.position.x, cMinX, cMaxX);
                enc.velocity.x = -enc.velocity.x;
            }
            if (enc.position.z < cMinZ || enc.position.z > cMaxZ) {
                enc.position.z = std::clamp(enc.position.z, cMinZ, cMaxZ);
                enc.velocity.z = -enc.velocity.z;
            }
            const float rGround = std::max(WorldStreamer::kSeaLevel, streamer_.sampleHeight(enc.position.x, enc.position.z));
            enc.position.y = rGround + 7.5f + 1.2f * std::sin(simTimeSec_ * 2.1f + static_cast<float>(enc.id));
        }

        const float dist = Vector3Distance(player_.position, enc.position);

        switch (enc.kind) {
            case EncounterKind::RF_RELAY_HACK: {
                const float effRad = enc.radius * antennaMult;
                if (dist <= effRad) {
                    const float rate = 0.34f + 0.06f * static_cast<float>(profile_.upgrades.longAntenna);
                    enc.progress = std::min(1.0f, enc.progress + rate * simDt);
                    audio_.playRelayTick(enc.progress);
                    if (enc.progress >= 1.0f) {
                        enc.completed = true;
                        enc.active = false;
                        combo_ = std::min(8, combo_ + 1);
                        comboTimer_ = 7.5f;
                        const int cu = 35 * odMult;
                        score_ += 600 * combo_ * odMult;
                        profile_.unbankedCopper += cu;
                        ++profile_.totalEncountersCleared;
                        addFever(28.0f);
                        audio_.playGatePass(combo_);
                        render_.spawnBurstParticles(enc.position, Color{ 217, 119, 54, 255 }, 30, 7.2f, 0.10f, 0.65f);
                        comm_.publish(CommTopic::PICKUP_COLLECTED, "RF_Relay", "Relay uplink cracked", static_cast<float>(cu));
                        setStatusBanner(TextFormat("RF RELAY HACKED! +%d Cu (x%d)", cu, combo_), 2.6f);
                    }
                } else if (enc.progress > 0.0f) {
                    enc.progress = std::max(0.0f, enc.progress - 0.10f * simDt);
                }
                break;
            }

            case EncounterKind::CARGO_PICKUP: {
                if (dist <= enc.radius && !juice_.carryingCargo) {
                    enc.completed = true;
                    enc.active = false;
                    juice_.carryingCargo = true;
                    juice_.activeCargoPadId = -1;
                    float bestPadDist = 1e9f;
                    for (const WorldEncounter& cand : encounters_) {
                        if (cand.active && cand.kind == EncounterKind::CARGO_DELIVER_PAD) {
                            const float pd = Vector3Distance(enc.position, cand.position);
                            if (pd < bestPadDist) {
                                bestPadDist = pd;
                                juice_.activeCargoPadId = cand.id;
                            }
                        }
                    }
                    audio_.playPickup(PickupKind::DATA_ORB);
                    render_.spawnBurstParticles(enc.position, Color{ 234, 179, 8, 255 }, 24, 5.8f, 0.09f, 0.55f);
                    setStatusBanner("CARGO HOOKED // DELIVER TO GREEN WORKBENCH PAD!", 3.2f);
                }
                break;
            }

            case EncounterKind::CARGO_DELIVER_PAD: {
                const float horizDist = std::hypot(player_.position.x - enc.position.x,
                                                   player_.position.z - enc.position.z);
                const float vertDist  = std::fabs(player_.position.y - enc.position.y);
                if (horizDist <= enc.radius + 1.8f && vertDist <= 5.5f) {
                    juice_.nearbyPadId = enc.id;

                    if (juice_.carryingCargo && horizDist <= enc.radius && vertDist <= 3.6f) {
                        juice_.carryingCargo = false;
                        juice_.activeCargoPadId = -1;
                        combo_ = std::min(8, combo_ + 1);
                        comboTimer_ = 7.5f;
                        const int cu = 55 * odMult;
                        score_ += 900 * combo_ * odMult;
                        profile_.unbankedCopper += cu;
                        ++profile_.totalEncountersCleared;
                        addFever(32.0f);
                        audio_.playMissionClear();
                        render_.spawnBurstParticles(enc.position, Color{ 107, 172, 82, 255 }, 34, 7.0f, 0.10f, 0.65f);
                        setStatusBanner(TextFormat("CARGO DELIVERED! +%d Cu", cu), 2.8f);
                    }

                    // Slow low hover or landing on pad auto-repairs, recharges, and banks Copper
                    if ((horizSpeed < 2.6f && vertDist < 2.2f) || player_.grounded) {
                        player_.batteryPct = std::min(100.0f, player_.batteryPct + 24.0f * simDt);
                        player_.hullPct    = std::min(100.0f, player_.hullPct + 16.0f * simDt);
                        juice_.boostCapacitorPct = std::min(100.0f, juice_.boostCapacitorPct + 45.0f * simDt);
                        bankPendingStunts(false);
                        if (profile_.unbankedCopper > 0) {
                            bankCopperAtPad(enc.id);
                        }
                    }
                }
                break;
            }

            case EncounterKind::RECON_SCAN: {
                const float effRad = enc.radius * antennaMult;
                if (dist <= effRad) {
                    const float rate = 0.45f + 0.07f * static_cast<float>(profile_.upgrades.longAntenna);
                    enc.progress = std::min(1.0f, enc.progress + rate * simDt);
                    audio_.playRelayTick(enc.progress);
                    if (enc.progress >= 1.0f) {
                        enc.completed = true;
                        enc.active = false;
                        combo_ = std::min(8, combo_ + 1);
                        comboTimer_ = 7.0f;
                        const int cu = 28 * odMult;
                        score_ += 500 * combo_ * odMult;
                        profile_.unbankedCopper += cu;
                        ++profile_.totalEncountersCleared;
                        addFever(22.0f);
                        audio_.playPickup(PickupKind::DATA_ORB);
                        render_.spawnBurstParticles(enc.position, Color{ 239, 230, 213, 255 }, 26, 6.4f, 0.09f, 0.60f);
                        setStatusBanner(TextFormat("RECON SCAN COMPLETE! +%d Cu", cu), 2.4f);
                    }
                } else if (enc.progress > 0.0f) {
                    enc.progress = std::max(0.0f, enc.progress - 0.12f * simDt);
                }
                break;
            }

            case EncounterKind::CORNICE_SPRINT_GATE: {
                if (dist <= enc.radius) {
                    enc.completed = true;
                    enc.active = false;
                    combo_ = std::min(8, combo_ + 1);
                    comboTimer_ = 7.0f;
                    const int cu = 25 * odMult;
                    score_ += 450 * combo_ * odMult;
                    profile_.unbankedCopper += cu;
                    ++profile_.totalEncountersCleared;
                    addFever(22.0f);
                    propAnimator_.triggerGateCleared();
                    audio_.playGatePass(combo_);
                    render_.spawnBurstParticles(enc.position, Color{ 217, 119, 54, 255 }, 28, 7.4f, 0.10f, 0.60f);
                    setStatusBanner(TextFormat("CORNICE ARCH CLEARED! +%d Cu (x%d)", cu, combo_), 2.0f);
                }
                break;
            }

            case EncounterKind::RIVAL_INTERCEPT: {
                const float empRadius = enc.radius * 0.45f + 0.45f * static_cast<float>(profile_.upgrades.carbonArmor);
                if (dist <= empRadius) {
                    enc.completed = true;
                    enc.active = false;
                    combo_ = std::min(8, combo_ + 1);
                    comboTimer_ = 7.5f;
                    const int cu = 40 * odMult;
                    score_ += 750 * combo_ * odMult;
                    profile_.unbankedCopper += cu;
                    ++profile_.totalEncountersCleared;
                    addFever(30.0f);
                    audio_.playGatePass(combo_);
                    render_.addScreenShake(0.24f);
                    render_.spawnBurstParticles(enc.position, Color{ 200, 75, 49, 255 }, 34, 8.2f, 0.11f, 0.70f);
                    comm_.publish(CommTopic::COLLISION_EVENT, "EMP", "Smuggler drone neutralized", static_cast<float>(cu));
                    setStatusBanner(TextFormat("SMUGGLER INTERCEPTED! +%d Cu", cu), 2.5f);
                }
                break;
            }
        }
    }

    if (score_ > profile_.highScore) {
        profile_.highScore = score_;
    }
}

void GameWorld::checkGateAndPickupTriggers(float dt) {
    if (comboTimer_ > 0.0f) {
        comboTimer_ -= dt;
        if (comboTimer_ <= 0.0f) {
            combo_ = 1;
        }
    }

    const int odMult = (juice_.overdriveTimer > 0.0f) ? 2 : 1;

    // Check pickups (orbs + battery cells)
    for (PickupItem& item : pickups_) {
        if (!item.active) {
            if (item.kind == PickupKind::BATTERY_CELL || gameMode_ == GameModeType::FREE_FLIGHT) {
                item.respawnTimer -= dt;
                if (item.respawnTimer <= 0.0f) {
                    item.active = true;
                }
            }
            continue;
        }

        if (Vector3Distance(player_.position, item.position) <= item.radius + playerSpec_.collisionRadius * 0.5f) {
            item.active = false;
            item.respawnTimer = 16.0f;
            audio_.playPickup(item.kind);

            if (item.kind == PickupKind::BATTERY_CELL) {
                player_.batteryPct = std::min(100.0f, player_.batteryPct + 30.0f);
                player_.hullPct = std::min(100.0f, player_.hullPct + 12.0f);
                juice_.boostCapacitorPct = std::min(100.0f, juice_.boostCapacitorPct + 25.0f);
                score_ += 100 * combo_ * odMult;
                addFever(10.0f);
                render_.spawnBurstParticles(item.position, Color{ 107, 172, 82, 255 }, 22, 5.5f, 0.09f, 0.55f);
                comm_.publish(CommTopic::PICKUP_COLLECTED, "Battery", "+30% Charge", 30.0f);
                setStatusBanner("BATTERY +30%  |  HULL +12%", 1.8f);
            } else {
                ++orbsCollected_;
                const int cu = 12 * odMult;
                score_ += 250 * combo_ * odMult;
                profile_.unbankedCopper += cu;
                combo_ = std::min(8, combo_ + 1);
                comboTimer_ = 6.5f;
                addFever(16.0f);
                render_.spawnBurstParticles(item.position, Color{ 234, 179, 8, 255 }, 26, 6.2f, 0.09f, 0.60f);
                comm_.publish(CommTopic::PICKUP_COLLECTED, "Orb", "Data orb secured", static_cast<float>(score_));
                setStatusBanner(TextFormat("ORB SECURED +%d Cu (COMBO x%d)", cu, combo_), 1.8f);
            }
        }
    }

    // Check race gates
    if (!gates_.empty()) {
        RaceGate& targetGate = gates_[static_cast<size_t>(activeGateIdx_)];
        if (Vector3Distance(player_.position, targetGate.position) <= targetGate.passRadius) {
            targetGate.passed = true;
            ++gatesCleared_;
            const int cu = 15 * odMult;
            score_ += 300 * combo_ * odMult;
            profile_.unbankedCopper += cu;
            combo_ = std::min(8, combo_ + 1);
            comboTimer_ = 7.0f;
            addFever(16.0f);
            propAnimator_.triggerGateCleared();
            audio_.playGatePass(combo_);
            render_.spawnBurstParticles(targetGate.position, Color{ 217, 119, 54, 255 }, 30, 7.0f, 0.10f, 0.65f);
            comm_.publish(CommTopic::CHECKPOINT_PASSED, "RaceGate", "Gate cleared", static_cast<float>(activeGateIdx_ + 1));

            activeGateIdx_ = (activeGateIdx_ + 1) % static_cast<int>(gates_.size());
            if (activeGateIdx_ == 0) {
                if (gameMode_ == GameModeType::TIME_TRIAL) {
                    if (profile_.bestLapTime <= 0.0f || currentLapTimer_ < profile_.bestLapTime) {
                        profile_.bestLapTime = currentLapTimer_;
                    }
                    if (currentLap_ >= totalLaps_) {
                        score_ += 1500;
                        bankPendingStunts(false);
                        profile_.copperCredits += profile_.unbankedCopper + 80;
                        profile_.unbankedCopper = 0;
                        if (score_ > profile_.highScore) profile_.highScore = score_;
                        saveProgress();
                        audio_.playMissionClear();
                        screen_ = GameScreen::MISSION_COMPLETE;
                        setStatusBanner("RACE COMPLETE!", 4.0f);
                        return;
                    }
                    ++currentLap_;
                    currentLapTimer_ = 0.0f;
                    for (RaceGate& g : gates_) g.passed = false;
                    setStatusBanner(TextFormat("LAP %d / %d!", currentLap_, totalLaps_), 2.2f);
                } else {
                    for (RaceGate& g : gates_) g.passed = false;
                    setStatusBanner("CIRCUIT LAP CLEARED!", 2.0f);
                }
            } else {
                setStatusBanner(TextFormat("GATE %d CLEARED! +%d Cu (x%d)", gatesCleared_, cu, combo_), 1.5f);
            }
        }
    }

    // Check AI drone interception
    const float empRadius = 2.35f + 0.45f * static_cast<float>(profile_.upgrades.carbonArmor);
    for (AiDrone& ai : aiDrones_) {
        if (ai.tagged) {
            continue;
        }
        if (Vector3Distance(player_.position, ai.state.position) <= empRadius) {
            ai.tagged = true;
            ai.respawnTimer = 14.0f;
            ++rivalsTagged_;
            const int cu = 30 * odMult;
            score_ += 500 * combo_ * odMult;
            profile_.unbankedCopper += cu;
            ++profile_.totalEncountersCleared;
            combo_ = std::min(8, combo_ + 1);
            comboTimer_ = 7.0f;
            addFever(24.0f);
            audio_.playGatePass(combo_);
            render_.addScreenShake(0.25f);
            render_.spawnBurstParticles(ai.state.position, Color{ 200, 75, 49, 255 }, 35, 8.0f, 0.11f, 0.70f);
            comm_.publish(CommTopic::COLLISION_EVENT, "Intercept", "Rival drone tagged", static_cast<float>(rivalsTagged_));
            setStatusBanner(TextFormat("RIVAL INTERCEPTED #%d! +%d Cu", ai.id, cu), 2.0f);
        }
    }

    // Mission completion for Orb Hunt & Swarm Intercept
    if (gameMode_ == GameModeType::ORB_HUNT && totalOrbs_ > 0 && orbsCollected_ >= totalOrbs_) {
        score_ += static_cast<int>(player_.batteryPct * 15.0f);
        bankPendingStunts(false);
        profile_.copperCredits += profile_.unbankedCopper + 65;
        profile_.unbankedCopper = 0;
        if (score_ > profile_.highScore) profile_.highScore = score_;
        saveProgress();
        audio_.playMissionClear();
        screen_ = GameScreen::MISSION_COMPLETE;
        setStatusBanner("ALL DATA ORBS RECOVERED!", 4.0f);
    } else if (gameMode_ == GameModeType::SWARM_INTERCEPT && !aiDrones_.empty() &&
               rivalsTagged_ >= static_cast<int>(aiDrones_.size())) {
        score_ += static_cast<int>(player_.hullPct * 20.0f);
        bankPendingStunts(false);
        profile_.copperCredits += profile_.unbankedCopper + 75;
        profile_.unbankedCopper = 0;
        if (score_ > profile_.highScore) profile_.highScore = score_;
        saveProgress();
        audio_.playMissionClear();
        screen_ = GameScreen::MISSION_COMPLETE;
        setStatusBanner("SWARM INTERCEPT COMPLETE!", 4.0f);
    }

    if (score_ > profile_.highScore) {
        profile_.highScore = score_;
    }
}

void GameWorld::pushTelemetrySample(float dt) {
    lastTelemetry_ = comm_.buildAndBroadcastTelemetry(player_, getLaunchPosition(), dt);

    scopeSampleAccum_ += dt;
    if (scopeSampleAccum_ >= 0.05f) {
        scopeSampleAccum_ = 0.0f;
        pushHistory(altHist_, juice_.aglMeters);
        pushHistory(speedHist_, Vector3Length(player_.velocity));
        pushHistory(motorHist_, player_.motors.averageDuty);
    }
}

void GameWorld::updatePlaying(float dt) {
    // Hit-stop kinetic freeze-frame pulse on big ignitions/impacts
    float simDt = dt;
    if (juice_.hitStopTimer > 0.0f) {
        juice_.hitStopTimer = std::max(0.0f, juice_.hitStopTimer - dt);
        simDt = dt * 0.08f;
    }

    if (juice_.overdriveTimer > 0.0f) {
        juice_.overdriveTimer = std::max(0.0f, juice_.overdriveTimer - dt);
        if (juice_.overdriveTimer <= 0.0f) {
            setStatusBanner("SOLAR OVERDRIVE COOLED", 1.5f);
        }
    } else if (juice_.feverPct >= 100.0f) {
        juice_.feverPct = 0.0f;
        juice_.overdriveTimer = kOverdriveDurationSec;
        juice_.boostCapacitorPct = 100.0f;
        juice_.hitStopTimer = 0.055f;
        audio_.playOverdriveIgnite();
        render_.addScreenShake(0.35f);
        render_.spawnBurstParticles(player_.position, Color{ 234, 179, 8, 255 }, 40, 9.5f, 0.11f, 0.78f);
        setStatusBanner("SOLAR OVERDRIVE IGNITED // 2X COPPER + FREE BOOST!", 2.8f);
    }

    missionTimer_ += simDt;
    currentLapTimer_ += simDt;

    streamer_.update(player_.position, encounters_, getProtectedEncounterId());
    streamer_.gatherActiveWinds(activeWinds_);

    ControlInput input = gatherPlayerInput();
    ControlInput remoteInput{};
    bool hasRemoteOverride = false;
    comm_.pollRemoteCommand(remoteInput, hasRemoteOverride);
    if (hasRemoteOverride) {
        input = remoteInput;
    }

    // Auto-arm if pilot presses climb on ground with battery remaining
    if (!player_.armed && input.throttle > 0.1f && player_.batteryPct > 1.0f) {
        player_.armed = true;
        if (player_.mode == FlightMode::DISARMED) {
            player_.mode = FlightMode::STABILIZE_HOVER;
            player_.ctrl.targetAltitude = player_.position.y;
        }
        setStatusBanner("MOTORS ARMED", 1.5f);
    }

    const bool overdriving = (juice_.overdriveTimer > 0.0f);
    const bool wantsBoost = input.boost && player_.armed && !player_.grounded;
    const bool effectiveBoost = overdriving || (wantsBoost && juice_.boostCapacitorPct > 1.0f);
    wasBoosting_ = effectiveBoost;

    ControlInput ctrlInput = input;
    ctrlInput.boost = effectiveBoost;

    DroneSpec activeSpec = playerSpec_;
    if (overdriving) {
        activeSpec.maxThrustRatio *= 1.25f;
        activeSpec.maxSpeedMps    *= 1.25f;
        activeSpec.batteryDrainPerSec = 0.0f;
        player_.batteryPct = std::min(100.0f, player_.batteryPct + 2.5f * simDt);
    } else if (effectiveBoost) {
        activeSpec.maxThrustRatio *= 1.18f;
        activeSpec.maxSpeedMps    *= 1.22f;
    }

    const MotorMix mix = control_.updatePlayerControl(player_, activeSpec, ctrlInput, simDt);

    streamer_.gatherNearbyColliders(player_.position, 26.0f, nearbyColliders_);
    const float groundY = streamer_.sampleHeight(player_.position.x, player_.position.z);
    lastLocalWind_ = (renderSettings_.skyTheme == SkyTheme::INDOOR_HANGAR)
        ? Vector3Zero()
        : streamer_.sampleWindAt(player_.position, simTimeSec_);
    const float damageMult = std::max(0.25f, 1.0f - 0.14f * static_cast<float>(profile_.upgrades.carbonArmor));

    physics_.stepDrone(player_, activeSpec, mix, nearbyColliders_, simDt, groundY, lastLocalWind_, damageMult);

    // Sanity altitude/NaN guard for boundless coastal world
    if (!std::isfinite(player_.position.x) || !std::isfinite(player_.position.y) || !std::isfinite(player_.position.z)) {
        player_.position = getLaunchPosition();
        player_.velocity = Vector3Zero();
        player_.orientation = QuaternionIdentity();
    } else if (player_.position.y > 420.0f) {
        player_.position.y = 420.0f;
        player_.velocity.y = std::min(0.0f, player_.velocity.y);
    }

    // Impact audio, shake & Bank-or-Bail check
    if (player_.impactImpulse > 0.5f) {
        audio_.playCollision(player_.impactImpulse);
        render_.addScreenShake(std::min(0.85f, player_.impactImpulse * 0.06f));
        render_.spawnBurstParticles(player_.position, Color{ 255, 165, 55, 255 }, 16, 5.5f, 0.07f, 0.45f);
        comm_.publish(CommTopic::COLLISION_EVENT, "Physics", "Surface impact", player_.impactImpulse);

        if (player_.impactImpulse > 4.5f && (stunts_.pendingScore > 0 || stunts_.pendingCopper > 0)) {
            stunts_.pendingScore = 0;
            stunts_.pendingCopper = 0;
            stunts_.settleSec = 0.0f;
            combo_ = 1;
            stunts_.lastTrickLabel = "BAIL! PENDING TRICKS LOST";
            stunts_.trickBannerTimer = 1.8f;
        }
    }

    if (player_.batteryPct < 20.0f && player_.batteryPct > 0.0f) {
        lowBattWarnCooldown_ -= simDt;
        if (lowBattWarnCooldown_ <= 0.0f) {
            lowBattWarnCooldown_ = 5.0f;
            comm_.publish(CommTopic::BATTERY_ALERT, "Power", "Low battery warning", player_.batteryPct);
        }
    }

    // Animate player drone active clip (fixes hardcoded clip 0 bug)
    if (playerHasAnim_ && playerAnim_.activeAnimIndex >= 0) {
        R3D_SetAnimationSpeed(&playerAnim_, playerAnim_.activeAnimIndex, mix.animSpeedMultiplier);
        R3D_UpdateAnimationPlayer(&playerAnim_, simDt);
    }

    updateKineticAndStunts(simDt, input, effectiveBoost);
    updateWorldEncounters(simDt);
    updateAiDrones(simDt);
    checkGateAndPickupTriggers(simDt);
    propAnimator_.update(simDt,
                         Vector3Length(lastLocalWind_),
                         renderSettings_.skyTheme,
                         juice_.carryingCargo,
                         encounters_,
                         loader_);

    const bool skimmingOrRazor = juice_.isSkimming || juice_.isRazorSkim;
    render_.updateParticles(simDt, player_.position, player_.velocity, player_.armed,
                            player_.rotorRpmFactor, effectiveBoost, skimmingOrRazor);
    audio_.updateDroneAudio(player_.armed, player_.rotorRpmFactor, effectiveBoost,
                            player_.batteryPct, simDt, skimmingOrRazor, overdriving);
    pushTelemetrySample(simDt);

    // Failure checks
    if (player_.hullPct <= 0.0f) {
        player_.armed = false;
        player_.mode = FlightMode::DISARMED;
        stunts_.pendingScore = 0;
        stunts_.pendingCopper = 0;
        profile_.unbankedCopper = 0;
        juice_.carryingCargo = false;
        saveProgress();
        screen_ = GameScreen::GAME_OVER;
        setStatusBanner("HULL CRITICAL // CRASH LANDING", 4.0f);
    } else if (player_.batteryPct <= 0.0f && player_.grounded) {
        player_.armed = false;
        player_.mode = FlightMode::DISARMED;
        stunts_.pendingScore = 0;
        stunts_.pendingCopper = 0;
        profile_.unbankedCopper = 0;
        juice_.carryingCargo = false;
        saveProgress();
        screen_ = GameScreen::GAME_OVER;
        setStatusBanner("BATTERY DEPLETED", 4.0f);
    }
}

bool GameWorld::tick(float rawDt) {
    const float dt = std::clamp(rawDt, 0.0001f, 0.05f);
    simTimeSec_ += dt;

    const float instMs = std::max(0.1f, rawDt * 1000.0f);
    const float instFps = (rawDt > 0.0001f) ? (1.0f / rawDt) : 60.0f;
    lastFrameMs_ += (instMs - lastFrameMs_) * 0.12f;
    smoothFps_   += (instFps - smoothFps_) * 0.12f;

    if (statusBannerTimer_ > 0.0f) {
        statusBannerTimer_ = std::max(0.0f, statusBannerTimer_ - dt);
    }

    handleHotkeys();

    if (screen_ == GameScreen::TITLE_MENU || screen_ == GameScreen::HANGAR_SELECT) {
        if (playerHasAnim_ && playerAnim_.activeAnimIndex >= 0) {
            R3D_SetAnimationSpeed(&playerAnim_, playerAnim_.activeAnimIndex, 3.2f);
            R3D_UpdateAnimationPlayer(&playerAnim_, dt);
        }
        updateAiDrones(dt);
        const float showcaseWind = (renderSettings_.skyTheme == SkyTheme::INDOOR_HANGAR) ? 0.0f : 3.2f;
        propAnimator_.update(dt, showcaseWind, renderSettings_.skyTheme, false, encounters_, loader_);
        pushTelemetrySample(dt);
        render_.updateParticles(dt, player_.position, Vector3Zero(), false, 0.25f, false, false);
        audio_.updateDroneAudio(false, 0.0f, false, 100.0f, dt, false, false);
    } else if (screen_ == GameScreen::PLAYING) {
        updatePlaying(dt);
    } else {
        audio_.updateDroneAudio(false, 0.0f, false, player_.batteryPct, dt, false, false);
    }

    const bool allowOrbit = (screen_ == GameScreen::PLAYING && !ui_.isTunerOpen()) ||
                            (screen_ == GameScreen::TITLE_MENU || screen_ == GameScreen::HANGAR_SELECT);
    const CameraViewMode effectiveCam =
        (screen_ == GameScreen::TITLE_MENU || screen_ == GameScreen::HANGAR_SELECT)
            ? CameraViewMode::SHOWCASE
            : camMode_;
    const float camBoostFactor = (screen_ == GameScreen::PLAYING && (wasBoosting_ || juice_.overdriveTimer > 0.0f))
        ? 1.0f
        : 0.0f;
    render_.updateCamera(effectiveCam, player_, dt, allowOrbit, camBoostFactor);

    // 3D Render Pass
    BeginDrawing();
    ClearBackground(Color{ 20, 24, 30, 255 });

    render_.beginScene(player_);
        render_.drawWorldAndProps(streamer_.getActiveChunks(), loader_, simTimeSec_, &propAnimator_);
        render_.drawEncountersAndWinds(encounters_, activeWinds_, loader_, simTimeSec_, &propAnimator_);
        if (!gates_.empty()) {
            render_.drawRaceGates(gates_, activeGateIdx_, loader_.findById("race_gate"), simTimeSec_, &propAnimator_);
        }
        if (!pickups_.empty()) {
            render_.drawPickups(pickups_, loader_.findById("data_orb"), loader_.findById("battery_cell"), simTimeSec_);
        }

        const LoadedModelAsset* rivalAsset = loader_.findById("rival_drone");
        for (AiDrone& ai : aiDrones_) {
            if (!ai.tagged) {
                render_.drawAnimatedDrone(rivalAsset ? rivalAsset : playerAsset_,
                                          ai.hasAnim ? &ai.animPlayer : nullptr,
                                          ai.state,
                                          ai.spec.visualScale);
            }
        }
        render_.drawAnimatedDrone(playerAsset_,
                                  playerHasAnim_ ? &playerAnim_ : nullptr,
                                  player_,
                                  playerSpec_.visualScale);
        render_.drawParticles();
    render_.endScene();

    // Custom Almeria Avionics 2D UI Pass
    const GameHudSnapshot snap = buildHudSnapshot();
    const UIAction action = ui_.drawAndHandleInput(snap, player_.ctrl, dt);
    applyUiAction(action);

    EndDrawing();

    if (smokeFramesRemaining_ > 0) {
        --smokeFramesRemaining_;
        if (smokeFramesRemaining_ == 0) {
            quitRequested_ = true;
        }
    }

    return !quitRequested_ && !WindowShouldClose();
}

GameHudSnapshot GameWorld::buildHudSnapshot() const {
    GameHudSnapshot s;
    s.screen = screen_;
    s.gameMode = gameMode_;
    s.camMode = camMode_;
    s.skyTheme = renderSettings_.skyTheme;
    s.selectedDroneIndex = selectedDroneIndex_;

    for (const LoadedModelAsset* d : loader_.getDrones()) {
        if (d) {
            s.availableDrones.push_back(computeEffectiveSpec(d->droneSpec, profile_.upgrades));
        }
    }
    s.allLoadedAssetSummary = loader_.getAssetSummaries();

    s.player = player_;
    s.juice = juice_;
    s.stunts = stunts_;
    s.profile = profile_;

    s.streamStats = streamer_.getStats(smoothFps_, lastFrameMs_);
    s.streamStats.visibleProps = render_.getLastVisibleProps();
    s.streamStats.culledProps = render_.getLastCulledProps();
    s.streamStats.instancedDrawBatches = render_.getLastInstancedBatches();
    s.streamStats.estimatedRamKb += loader_.getEstimatedMemoryKb();

    s.telemetry = lastTelemetry_;
    s.recentCommLog = comm_.getRecentMessages(10);
    s.altHistory.assign(altHist_.begin(), altHist_.end());
    s.speedHistory.assign(speedHist_.begin(), speedHist_.end());
    s.motorHistory.assign(motorHist_.begin(), motorHist_.end());

    s.score = score_;
    s.combo = combo_;
    s.comboTimer = comboTimer_;
    s.gatesCleared = gatesCleared_;
    s.totalGates = static_cast<int>(gates_.size());
    s.currentLap = currentLap_;
    s.totalLaps = totalLaps_;
    s.orbsCollected = orbsCollected_;
    s.totalOrbs = totalOrbs_;
    s.rivalsTagged = rivalsTagged_;
    s.totalRivals = static_cast<int>(aiDrones_.size());
    s.missionTimer = missionTimer_;
    s.bestLapTime = profile_.bestLapTime;
    s.highScore = profile_.highScore;

    if (!gates_.empty() && activeGateIdx_ >= 0 && activeGateIdx_ < static_cast<int>(gates_.size())) {
        s.activeGatePos = gates_[static_cast<size_t>(activeGateIdx_)].position;
        s.hasActiveGate = true;
    }
    for (const PickupItem& p : pickups_) {
        if (!p.active) continue;
        if (p.kind == PickupKind::DATA_ORB) {
            s.radarOrbs.push_back(p.position);
        } else {
            s.radarBatteries.push_back(p.position);
        }
    }
    for (const AiDrone& ai : aiDrones_) {
        if (!ai.tagged) {
            s.radarRivals.push_back(ai.state.position);
        }
    }

    s.activeEncounters = encounters_;
    s.activeWinds = activeWinds_;
    s.activeCamera = render_.getCamera();

    s.muted = audio_.isMuted();
    s.udpActive = comm_.isUdpActive();
    s.udpPortTx = 14550;
    s.udpPortRx = 14551;
    s.windSpeedMps = Vector3Length(lastLocalWind_);
    s.statusBanner = statusBanner_;
    s.statusBannerTimer = statusBannerTimer_;
    s.renderSettings = renderSettings_;
    return s;
}

void GameWorld::loadSaveData() {
    std::ifstream in(savePath_);
    if (!in.is_open()) return;
    std::string line;
    while (std::getline(in, line)) {
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = line.substr(0, eq);
        const std::string v = line.substr(eq + 1);
        if (k == "high_score") profile_.highScore = std::max(0, std::atoi(v.c_str()));
        else if (k == "best_lap") profile_.bestLapTime = std::max(0.0f, static_cast<float>(std::atof(v.c_str())));
        else if (k == "copper_credits") profile_.copperCredits = std::max(0, std::atoi(v.c_str()));
        else if (k == "encounters_cleared") profile_.totalEncountersCleared = std::max(0, std::atoi(v.c_str()));
        else if (k == "upg_motor_kv") profile_.upgrades.motorKv = std::clamp(std::atoi(v.c_str()), 0, 5);
        else if (k == "upg_lipo_c") profile_.upgrades.lipoCRating = std::clamp(std::atoi(v.c_str()), 0, 5);
        else if (k == "upg_prop_pitch") profile_.upgrades.propPitch = std::clamp(std::atoi(v.c_str()), 0, 5);
        else if (k == "upg_carbon_armor") profile_.upgrades.carbonArmor = std::clamp(std::atoi(v.c_str()), 0, 5);
        else if (k == "upg_long_antenna") profile_.upgrades.longAntenna = std::clamp(std::atoi(v.c_str()), 0, 5);
    }
}

void GameWorld::saveProgress() const {
    std::ofstream out(savePath_);
    if (!out.is_open()) return;
    out << "high_score=" << profile_.highScore << "\n";
    out << "best_lap=" << profile_.bestLapTime << "\n";
    out << "copper_credits=" << profile_.copperCredits << "\n";
    out << "encounters_cleared=" << profile_.totalEncountersCleared << "\n";
    out << "upg_motor_kv=" << profile_.upgrades.motorKv << "\n";
    out << "upg_lipo_c=" << profile_.upgrades.lipoCRating << "\n";
    out << "upg_prop_pitch=" << profile_.upgrades.propPitch << "\n";
    out << "upg_carbon_armor=" << profile_.upgrades.carbonArmor << "\n";
    out << "upg_long_antenna=" << profile_.upgrades.longAntenna << "\n";
}

} // namespace quad

#pragma once

#include <raylib.h>
#include <r3d/r3d.h>
#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>
#include <array>

namespace quad {

// =========================================================
// Quality & World Streaming Types
// =========================================================
enum class QualityPreset {
    PI_3A_TURBO = 0, // Forward-lite / ultra-low RAM (<64MB) & max FPS for Pi 3A+ / iGPUs
    BALANCED,        // 0.75x scale R3D PBR + throttled 1024px shadows + instancing + frustum cull
    HIGH_PBR         // 1.0x scale R3D PBR + SSAO + Bloom + 1024px shadows
};

enum class ChunkBiome {
    COVE_SEA = 0,
    VILLAGE,
    VOLCANIC_CLIFF,
    RAMBLA_CANYON
};

enum class WindVolumeKind {
    THERMAL_COLUMN = 0,
    RIDGE_LIFT,
    CANYON_VENTURI
};

struct WindVolume {
    WindVolumeKind kind = WindVolumeKind::THERMAL_COLUMN;
    Vector3 origin = { 0, 0, 0 };
    Vector3 dir = { 0, 1, 0 };
    float radius = 9.0f;
    float height = 42.0f;
    float peakSpeedMps = 8.5f;
};

enum class EncounterKind {
    RF_RELAY_HACK = 0,
    CARGO_PICKUP,
    CARGO_DELIVER_PAD,
    RECON_SCAN,
    RIVAL_INTERCEPT,
    CORNICE_SPRINT_GATE
};

struct WorldEncounter {
    int id = 0;
    EncounterKind kind = EncounterKind::RF_RELAY_HACK;
    Vector3 position = { 0, 0, 0 };
    float radius = 6.5f;
    float progress = 0.0f;       // 0..1 for RF hack / Recon scan
    float timeRemaining = 0.0f;
    bool active = true;
    bool completed = false;
    int linkedEntityId = -1;
    Vector3 velocity = { 0, 0, 0 };
    int chunkX = 0;
    int chunkZ = 0;
};

struct StuntTracker {
    float accumRollRad = 0.0f;
    float accumPitchRad = 0.0f;
    float invertedSec = 0.0f;
    float skimSec = 0.0f;
    float settleSec = 0.0f;
    int pendingScore = 0;
    int pendingCopper = 0;
    std::string lastTrickLabel;
    float trickBannerTimer = 0.0f;
};

struct FlightJuiceState {
    float boostCapacitorPct = 100.0f;
    float feverPct = 0.0f;
    float overdriveTimer = 0.0f;
    float hitStopTimer = 0.0f;
    float aglMeters = 0.0f;
    float nearestObstacleDist = 999.0f;
    bool isSkimming = false;
    bool isRazorSkim = false;
    bool carryingCargo = false;
    int activeCargoPadId = -1;
    int nearbyPadId = -1;
};

struct UpgradeLevels {
    int motorKv = 0;       // 0..5: +thrust & +top speed
    int lipoCRating = 0;   // 0..5: -battery drain & +skim charge
    int propPitch = 0;     // 0..5: +agility & rotational snap
    int carbonArmor = 0;   // 0..5: -collision damage & +EMP tag radius
    int longAntenna = 0;   // 0..5: +RF hack radius/speed & +radar range
};

struct PlayerProfile {
    int copperCredits = 0;
    int unbankedCopper = 0;
    int totalEncountersCleared = 0;
    int highScore = 0;
    float bestLapTime = 0.0f;
    UpgradeLevels upgrades{};
};

struct StreamingStats {
    int activeChunks = 0;
    int evictedChunksTotal = 0;
    int activeColliders = 0;
    int visibleProps = 0;
    int culledProps = 0;
    int instancedDrawBatches = 0;
    size_t estimatedRamKb = 0;
    float fps = 0.0f;
    float frameMs = 0.0f;
};

// =========================================================
// Flight & Control Types
// =========================================================
enum class FlightMode {
    DISARMED = 0,
    STABILIZE_HOVER,
    SPORT_ANGLE,
    ACRO_RATE,
    AI_PATROL
};

enum class CameraViewMode {
    CHASE = 0,
    FPV_COCKPIT,
    FREE_ORBIT,
    SHOWCASE
};

enum class GameScreen {
    TITLE_MENU = 0,
    HANGAR_SELECT,
    WORKBENCH_UPGRADES,
    PLAYING,
    PAUSED,
    MISSION_COMPLETE,
    GAME_OVER
};

enum class GameModeType {
    FREE_FLIGHT = 0,  // Open-world streaming Las Negras expedition + dynamic contracts
    TIME_TRIAL,       // Canyon & coast circuit sprint
    ORB_HUNT,         // Recon & data salvage run
    SWARM_INTERCEPT   // Smuggler drone & coastal patrol intercept
};

enum class SkyTheme {
    DAYLIGHT_SKY = 0,
    OUTDOOR_GOLDEN,
    INDOOR_HANGAR
};

struct PidGains {
    float kp = 6.5f;
    float ki = 0.8f;
    float kd = 1.4f;
    float maxIntegral = 2.0f;
};

struct DroneSpec {
    std::string id;
    std::string displayName;
    std::string description;
    std::string modelPath;
    float massKg = 0.085f;
    float maxThrustRatio = 2.6f;
    float maxSpeedMps = 18.0f;
    float agility = 1.0f;
    float dragCoeff = 0.48f;
    float batteryDrainPerSec = 0.65f;
    float visualScale = 10.0f;
    float collisionRadius = 0.85f;
    Color accentColor = Color{ 217, 119, 54, 255 };
};

struct ControlInput {
    float throttle = 0.0f;
    float pitch    = 0.0f;
    float roll     = 0.0f;
    float yaw      = 0.0f;
    bool boost     = false;
    bool brake     = false;
};

struct MotorMix {
    std::array<float, 4> duty = { 0.0f, 0.0f, 0.0f, 0.0f };
    float averageDuty = 0.0f;
    float animSpeedMultiplier = 0.0f;
};

struct PidAxisState {
    float integral = 0.0f;
    float prevError = 0.0f;
};

struct ControllerState {
    PidGains rollPid{ 7.5f, 0.6f, 1.8f, 1.5f };
    PidGains pitchPid{ 7.5f, 0.6f, 1.8f, 1.5f };
    PidGains yawPid{ 5.5f, 0.4f, 0.9f, 1.2f };
    PidGains altPid{ 3.8f, 0.7f, 2.2f, 2.5f };

    PidAxisState rollState;
    PidAxisState pitchState;
    PidAxisState yawState;
    PidAxisState altState;

    float targetRollRad = 0.0f;
    float targetPitchRad = 0.0f;
    float targetAltitude = 0.05f;
    float targetYawRate = 0.0f;
};

struct DroneState {
    Vector3 position = { 0.0f, 0.05f, 0.0f };
    Vector3 velocity = { 0.0f, 0.0f, 0.0f };
    Vector3 angularVel = { 0.0f, 0.0f, 0.0f };
    float yaw = 0.0f;
    float pitch = 0.0f;
    float roll = 0.0f;
    Quaternion orientation = { 0.0f, 0.0f, 0.0f, 1.0f };

    FlightMode mode = FlightMode::DISARMED;
    bool armed = false;
    bool grounded = true;
    bool spotlightOn = false;

    float batteryPct = 100.0f;
    float hullPct = 100.0f;
    float rotorRpmFactor = 0.0f;
    float thrustNewtons = 0.0f;
    float gForce = 1.0f;
    float impactImpulse = 0.0f;

    MotorMix motors;
    ControllerState ctrl;
};

// =========================================================
// World Colliders, Pickups, Checkpoints & AI Drones
// =========================================================
enum class ColliderShape {
    BOX = 0,
    CYLINDER,
    SPHERE
};

struct ArenaCollider {
    std::string tag;
    ColliderShape shape = ColliderShape::BOX;
    Vector3 center = { 0, 0, 0 };
    Vector3 halfExtents = { 1, 1, 1 };
    bool solid = true;
};

struct PropInstance {
    std::string modelId;
    Vector3 position = { 0, 0, 0 };
    Quaternion rotation = { 0, 0, 0, 1 };
    Vector3 scale = { 1, 1, 1 };
    float boundingRadius = 2.0f;
    bool castsShadow = true;
};

enum class PickupKind {
    DATA_ORB = 0,
    BATTERY_CELL
};

struct PickupItem {
    int id = 0;
    PickupKind kind = PickupKind::DATA_ORB;
    Vector3 position = { 0, 1, 0 };
    float radius = 1.15f;
    bool active = true;
    float respawnTimer = 0.0f;
    float bobPhase = 0.0f;
};

struct RaceGate {
    int index = 0;
    Vector3 position = { 0, 2, 0 };
    float yawDeg = 0.0f;
    float passRadius = 1.85f;
    bool passed = false;
    Color baseColor = Color{ 217, 119, 54, 255 };
};

struct AiDrone {
    int id = 0;
    std::string modelId;
    DroneSpec spec;
    DroneState state;
    std::vector<Vector3> waypoints;
    int currentWaypoint = 0;
    float phaseOffset = 0.0f;
    R3D_AnimationPlayer animPlayer = {0};
    bool hasAnim = false;
    bool tagged = false;
    float respawnTimer = 0.0f;
};

// =========================================================
// Dynamic Model Loader Types
// =========================================================
enum class AssetCategory {
    DRONE = 0,
    PROP,
    PICKUP,
    GATE
};

struct LoadedModelAsset {
    std::string id;
    std::string name;
    std::string filePath;
    AssetCategory category = AssetCategory::PROP;

    R3D_Model model = {0};
    R3D_AnimationLib animLib = {0};
    bool valid = false;
    bool hasSkeleton = false;
    bool hasAnimations = false;
    int meshCount = 0;
    int materialCount = 0;
    int boneCount = 0;
    BoundingBox localAabb = {};
    float recommendedScale = 1.0f;

    DroneSpec droneSpec;
};

// =========================================================
// Communication Engine Types
// =========================================================
enum class CommTopic {
    TELEMETRY_FRAME = 0,
    FLIGHT_COMMAND,
    MODE_CHANGED,
    COLLISION_EVENT,
    CHECKPOINT_PASSED,
    PICKUP_COLLECTED,
    BATTERY_ALERT,
    MODEL_LOADED,
    UDP_REMOTE_CMD
};

struct TelemetryPacket {
    uint64_t timestampMs = 0;
    uint32_t seq = 0;
    Vector3 position = { 0, 0, 0 };
    Vector3 velocity = { 0, 0, 0 };
    float pitchDeg = 0.0f;
    float rollDeg = 0.0f;
    float yawDeg = 0.0f;
    float altitudeM = 0.0f;
    float speedMps = 0.0f;
    float batteryPct = 100.0f;
    float hullPct = 100.0f;
    std::array<float, 4> motorDuty = { 0, 0, 0, 0 };
    float rssiDbm = -42.0f;
    float linkQualityPct = 100.0f;
    float packetLossPct = 0.0f;
    FlightMode flightMode = FlightMode::DISARMED;
    bool armed = false;
};

struct CommMessage {
    CommTopic topic = CommTopic::TELEMETRY_FRAME;
    uint64_t timestampMs = 0;
    std::string source;
    std::string payload;
    float value = 0.0f;
};

// =========================================================
// Particle & Render Frame State
// =========================================================
struct Particle {
    Vector3 pos = { 0, 0, 0 };
    Vector3 vel = { 0, 0, 0 };
    Color color = WHITE;
    float size = 0.08f;
    float life = 0.0f;
    float maxLife = 1.0f;
};

struct RenderSettings {
    QualityPreset qualityPreset = QualityPreset::BALANCED;
    SkyTheme skyTheme = SkyTheme::OUTDOOR_GOLDEN;
    bool enableBloom = false;
    bool enableSsao = false;
    bool enableShadows = true;
    bool forwardLowSpec = false;
    float renderScale = 0.75f;
    int shadowCadence = 2;
    float drawDistance = 220.0f;
    float bloomIntensity = 0.10f;
    float exposure = 1.0f;
};

// =========================================================
// UI & Game Snapshot for UI Engine
// =========================================================
enum class UIActionType {
    NONE = 0,
    START_GAME,
    OPEN_HANGAR,
    OPEN_WORKBENCH,
    CLOSE_WORKBENCH,
    BACK_TO_TITLE,
    RESUME_GAME,
    RESTART_MISSION,
    SELECT_DRONE,
    RESCAN_MODELS,
    SET_GAME_MODE,
    SET_FLIGHT_MODE,
    SET_SKY_THEME,
    SET_CAMERA_MODE,
    SET_QUALITY_PRESET,
    TOGGLE_SPOTLIGHT,
    TOGGLE_MUTE,
    TOGGLE_BLOOM,
    TOGGLE_SSAO,
    UPDATE_PID,
    APPLY_PRESET_PID,
    BUY_UPGRADE,
    BANK_COPPER,
    QUIT_GAME
};

struct UIAction {
    UIActionType type = UIActionType::NONE;
    int intParam = 0;
    float floatParam = 0.0f;
    std::string strParam;
};

struct GameHudSnapshot {
    GameScreen screen = GameScreen::TITLE_MENU;
    GameModeType gameMode = GameModeType::FREE_FLIGHT;
    CameraViewMode camMode = CameraViewMode::CHASE;
    SkyTheme skyTheme = SkyTheme::OUTDOOR_GOLDEN;

    int selectedDroneIndex = 0;
    std::vector<DroneSpec> availableDrones;
    std::vector<std::string> allLoadedAssetSummary;

    DroneState player;
    FlightJuiceState juice;
    StuntTracker stunts;
    PlayerProfile profile;
    StreamingStats streamStats;
    TelemetryPacket telemetry;
    std::vector<CommMessage> recentCommLog;
    std::vector<float> altHistory;
    std::vector<float> speedHistory;
    std::vector<float> motorHistory;

    int score = 0;
    int combo = 1;
    float comboTimer = 0.0f;
    int gatesCleared = 0;
    int totalGates = 0;
    int currentLap = 1;
    int totalLaps = 2;
    int orbsCollected = 0;
    int totalOrbs = 0;
    int rivalsTagged = 0;
    int totalRivals = 0;
    float missionTimer = 0.0f;
    float bestLapTime = 0.0f;
    int highScore = 0;

    Vector3 activeGatePos = { 0, 0, 0 };
    bool hasActiveGate = false;
    std::vector<Vector3> radarOrbs;
    std::vector<Vector3> radarBatteries;
    std::vector<Vector3> radarRivals;
    std::vector<WorldEncounter> activeEncounters;
    std::vector<WindVolume> activeWinds;
    Camera3D activeCamera = {};

    bool muted = false;
    bool udpActive = false;
    int udpPortTx = 14550;
    int udpPortRx = 14551;
    float windSpeedMps = 0.0f;
    std::string statusBanner;
    float statusBannerTimer = 0.0f;
    RenderSettings renderSettings;
};

} // namespace quad

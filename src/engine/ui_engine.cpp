#include "engine/ui_engine.hpp"

#include <raymath.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>

namespace quad {

namespace {

// =========================================================
// Warm Sun-Bleached Almeria Avionics Palette
// =========================================================
constexpr Color COL_ESPRESSO_VOID   = { 23, 20, 18, 224 };     // #171412
constexpr Color COL_ESPRESSO_MODAL  = { 23, 20, 18, 240 };
constexpr Color COL_WARM_SLATE      = { 34, 29, 26, 232 };     // #221D1A
constexpr Color COL_SLATE_RECESSED  = { 28, 24, 21, 238 };
constexpr Color COL_BLEACHED_SAND   = { 239, 230, 213, 255 };  // #EFE6D5
constexpr Color COL_MUTED_SAND      = { 184, 173, 155, 255 };
constexpr Color COL_DUSTY_UMBER     = { 124, 113, 99, 255 };
constexpr Color COL_COPPER_OXIDE    = { 217, 119, 54, 255 };   // #D97736
constexpr Color COL_TERRACOTTA      = { 200, 75, 49, 255 };    // #C84B31
constexpr Color COL_OLIVE_PCB       = { 75, 127, 82, 255 };    // #4B7F52
constexpr Color COL_SUN_GOLD        = { 234, 179, 8, 255 };    // #EAB308
constexpr Color COL_BRASS_RIVET     = { 184, 139, 74, 255 };   // #B88B4A
constexpr Color COL_WARM_BORDER     = { 126, 100, 68, 175 };

constexpr int kUpgradeCosts[5] = { 120, 250, 450, 800, 1400 };

// =========================================================
// Small Math & Formatting Helpers
// =========================================================
inline float clampf(float v, float lo, float hi) {
    return std::max(lo, std::min(hi, v));
}

inline float lerpf(float a, float b, float t) {
    return a + (b - a) * clampf(t, 0.0f, 1.0f);
}

inline float wrapAngle360(float deg) {
    float r = std::fmod(deg, 360.0f);
    if (r < 0.0f) r += 360.0f;
    return r;
}

inline float wrapAngle180(float deg) {
    float r = std::fmod(deg + 180.0f, 360.0f);
    if (r < 0.0f) r += 360.0f;
    return r - 180.0f;
}

inline void drawTriangleCCW(Vector2 v1, Vector2 v2, Vector2 v3, Color col) {
    // Raylib 2D uses screen-space +Y down, so visually CCW triangles have negative 2D cross product.
    const float cross = (v2.x - v1.x) * (v3.y - v1.y) - (v2.y - v1.y) * (v3.x - v1.x);
    if (cross > 0.0f) {
        std::swap(v2, v3);
    }
    DrawTriangle(v1, v2, v3, col);
}

std::string formatTimer(float seconds) {
    const float s = std::max(0.0f, seconds);
    const int mins = static_cast<int>(s) / 60;
    const float rem = s - static_cast<float>(mins * 60);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%02d:%04.1f", mins, rem);
    return std::string(buf);
}

std::string extractFileName(const std::string& path) {
    if (path.empty()) return "procedural_quad";
    const size_t pos = path.find_last_of("/\\");
    return (pos == std::string::npos) ? path : path.substr(pos + 1);
}

std::string toLowerCopy(const std::string& s) {
    std::string out = s;
    for (char& ch : out) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return out;
}

std::string extractMeshBoneSummary(const DroneSpec& spec, const std::vector<std::string>& assetSummary) {
    const std::string idLow = toLowerCopy(spec.id);
    const std::string fileLow = toLowerCopy(extractFileName(spec.modelPath));
    const size_t dot = fileLow.find_last_of('.');
    const std::string stemLow = (dot == std::string::npos) ? fileLow : fileLow.substr(0, dot);

    for (const std::string& line : assetSummary) {
        const std::string low = toLowerCopy(line);
        const bool matchId = !idLow.empty() && low.find(idLow) != std::string::npos;
        const bool matchFile = !stemLow.empty() && low.find(stemLow) != std::string::npos;
        if (!matchId && !matchFile) continue;

        auto extractIntNear = [&low](std::initializer_list<const char*> afterKeys,
                                     std::initializer_list<const char*> beforeKeys) -> int {
            for (const char* key : afterKeys) {
                size_t p = low.find(key);
                if (p != std::string::npos) {
                    const char* start = low.c_str() + p + std::strlen(key);
                    while (*start == ' ' || *start == '\t') ++start;
                    if (std::isdigit(static_cast<unsigned char>(*start))) {
                        return std::atoi(start);
                    }
                }
            }
            for (const char* key : beforeKeys) {
                size_t p = low.find(key);
                if (p != std::string::npos && p > 0) {
                    size_t end = p;
                    while (end > 0 && low[end - 1] == ' ') --end;
                    size_t start = end;
                    while (start > 0 && std::isdigit(static_cast<unsigned char>(low[start - 1]))) --start;
                    if (start < end) {
                        return std::atoi(low.c_str() + start);
                    }
                }
            }
            return -1;
        };

        const int meshes = extractIntNear({ "meshes:", "mesh:", "meshes=", "mesh=" }, { "meshes", "mesh" });
        const int bones  = extractIntNear({ "bones:", "bone:", "bones=", "bone=" }, { "bones", "bone" });
        if (meshes >= 0 || bones >= 0) {
            char buf[64];
            if (meshes >= 0 && bones >= 0) {
                std::snprintf(buf, sizeof(buf), "MESH %d | BONE %d", meshes, bones);
            } else if (meshes >= 0) {
                std::snprintf(buf, sizeof(buf), "MESH %d", meshes);
            } else {
                std::snprintf(buf, sizeof(buf), "BONE %d", bones);
            }
            return std::string(buf);
        }
        return line;
    }
    return "";
}

const char* flightModeLabel(FlightMode mode) {
    switch (mode) {
        case FlightMode::DISARMED:        return "DISARMED";
        case FlightMode::STABILIZE_HOVER: return "HOVER";
        case FlightMode::SPORT_ANGLE:     return "SPORT";
        case FlightMode::ACRO_RATE:       return "ACRO";
        case FlightMode::AI_PATROL:       return "PATROL";
    }
    return "UNKNOWN";
}

Color flightModeColor(FlightMode mode) {
    switch (mode) {
        case FlightMode::DISARMED:        return COL_SUN_GOLD;
        case FlightMode::STABILIZE_HOVER: return COL_OLIVE_PCB;
        case FlightMode::SPORT_ANGLE:     return COL_COPPER_OXIDE;
        case FlightMode::ACRO_RATE:       return COL_TERRACOTTA;
        case FlightMode::AI_PATROL:       return COL_BRASS_RIVET;
    }
    return COL_COPPER_OXIDE;
}

const char* gameModeLabel(GameModeType mode) {
    switch (mode) {
        case GameModeType::FREE_FLIGHT:     return "FREE FLIGHT";
        case GameModeType::TIME_TRIAL:      return "TIME TRIAL";
        case GameModeType::ORB_HUNT:        return "ORB HUNT";
        case GameModeType::SWARM_INTERCEPT: return "SWARM INTERCEPT";
    }
    return "FREE FLIGHT";
}

const char* gameModeSubLabel(GameModeType mode) {
    switch (mode) {
        case GameModeType::FREE_FLIGHT:     return "Expedition // Las Negras";
        case GameModeType::TIME_TRIAL:      return "Canyon Sprint // 2 Laps";
        case GameModeType::ORB_HUNT:        return "Recon Salvage // Combo";
        case GameModeType::SWARM_INTERCEPT: return "Smuggler Intercept";
    }
    return "";
}

const char* cameraModeLabel(CameraViewMode cam) {
    switch (cam) {
        case CameraViewMode::CHASE:       return "CHASE";
        case CameraViewMode::FPV_COCKPIT: return "FPV";
        case CameraViewMode::FREE_ORBIT:  return "ORBIT";
        case CameraViewMode::SHOWCASE:    return "SHOW";
    }
    return "CHASE";
}

const char* skyThemeLabel(SkyTheme theme) {
    switch (theme) {
        case SkyTheme::DAYLIGHT_SKY:   return "DAYLIGHT";
        case SkyTheme::OUTDOOR_GOLDEN: return "GOLDEN";
        case SkyTheme::INDOOR_HANGAR:  return "HANGAR";
    }
    return "GOLDEN";
}

const char* qualityPresetLabel(QualityPreset qp) {
    switch (qp) {
        case QualityPreset::PI_3A_TURBO: return "PI 3A+ TURBO";
        case QualityPreset::BALANCED:    return "BALANCED";
        case QualityPreset::HIGH_PBR:    return "HIGH PBR";
    }
    return "BALANCED";
}

const char* commTopicTag(CommTopic topic) {
    switch (topic) {
        case CommTopic::TELEMETRY_FRAME:   return "TLM";
        case CommTopic::FLIGHT_COMMAND:    return "CMD";
        case CommTopic::MODE_CHANGED:      return "MOD";
        case CommTopic::COLLISION_EVENT:   return "COL";
        case CommTopic::CHECKPOINT_PASSED: return "CHK";
        case CommTopic::PICKUP_COLLECTED:  return "PKP";
        case CommTopic::BATTERY_ALERT:     return "BAT";
        case CommTopic::MODEL_LOADED:      return "MDL";
        case CommTopic::UDP_REMOTE_CMD:    return "UDP";
    }
    return "SYS";
}

Color commTopicColor(CommTopic topic) {
    switch (topic) {
        case CommTopic::TELEMETRY_FRAME:   return COL_COPPER_OXIDE;
        case CommTopic::FLIGHT_COMMAND:    return COL_MUTED_SAND;
        case CommTopic::MODE_CHANGED:      return COL_BRASS_RIVET;
        case CommTopic::COLLISION_EVENT:   return COL_TERRACOTTA;
        case CommTopic::CHECKPOINT_PASSED: return COL_OLIVE_PCB;
        case CommTopic::PICKUP_COLLECTED:  return COL_SUN_GOLD;
        case CommTopic::BATTERY_ALERT:     return COL_TERRACOTTA;
        case CommTopic::MODEL_LOADED:      return COL_BRASS_RIVET;
        case CommTopic::UDP_REMOTE_CMD:    return COL_OLIVE_PCB;
    }
    return COL_MUTED_SAND;
}

const char* encounterShortTag(EncounterKind kind) {
    switch (kind) {
        case EncounterKind::RF_RELAY_HACK:      return "RF";
        case EncounterKind::CARGO_PICKUP:       return "CRG";
        case EncounterKind::CARGO_DELIVER_PAD:  return "PAD";
        case EncounterKind::RECON_SCAN:         return "RCN";
        case EncounterKind::RIVAL_INTERCEPT:    return "RVL";
        case EncounterKind::CORNICE_SPRINT_GATE:return "GAT";
    }
    return "ENC";
}

const char* encounterFullLabel(EncounterKind kind, bool carryingCargo) {
    switch (kind) {
        case EncounterKind::RF_RELAY_HACK:      return "RF RELAY";
        case EncounterKind::CARGO_PICKUP:       return "CARGO DROP";
        case EncounterKind::CARGO_DELIVER_PAD:  return carryingCargo ? "DELIVER CARGO" : "WORKBENCH PAD";
        case EncounterKind::RECON_SCAN:         return "RECON SCAN";
        case EncounterKind::RIVAL_INTERCEPT:    return "SMUGGLER";
        case EncounterKind::CORNICE_SPRINT_GATE:return "CORNICE GATE";
    }
    return "ENCOUNTER";
}

Color encounterAccent(EncounterKind kind) {
    switch (kind) {
        case EncounterKind::RF_RELAY_HACK:      return COL_COPPER_OXIDE;
        case EncounterKind::CARGO_PICKUP:       return COL_SUN_GOLD;
        case EncounterKind::CARGO_DELIVER_PAD:  return COL_OLIVE_PCB;
        case EncounterKind::RECON_SCAN:         return COL_BLEACHED_SAND;
        case EncounterKind::RIVAL_INTERCEPT:    return COL_TERRACOTTA;
        case EncounterKind::CORNICE_SPRINT_GATE:return COL_BRASS_RIVET;
    }
    return COL_COPPER_OXIDE;
}

void applyPidPreset(int presetIdx, ControllerState& ctrl) {
    if (presetIdx == 0) {
        ctrl.rollPid  = PidGains{ 7.5f, 0.6f, 1.8f, 1.5f };
        ctrl.pitchPid = PidGains{ 7.5f, 0.6f, 1.8f, 1.5f };
        ctrl.yawPid   = PidGains{ 5.5f, 0.4f, 0.9f, 1.2f };
        ctrl.altPid   = PidGains{ 3.8f, 0.7f, 2.2f, 2.5f };
    } else if (presetIdx == 1) {
        ctrl.rollPid  = PidGains{ 10.6f, 0.85f, 2.35f, 1.8f };
        ctrl.pitchPid = PidGains{ 10.6f, 0.85f, 2.35f, 1.8f };
        ctrl.yawPid   = PidGains{  7.8f, 0.55f, 1.25f, 1.4f };
        ctrl.altPid   = PidGains{  5.2f, 0.90f, 2.65f, 2.8f };
    } else {
        ctrl.rollPid  = PidGains{ 5.2f, 0.40f, 1.45f, 1.2f };
        ctrl.pitchPid = PidGains{ 5.2f, 0.40f, 1.45f, 1.2f };
        ctrl.yawPid   = PidGains{ 3.8f, 0.30f, 0.75f, 1.0f };
        ctrl.altPid   = PidGains{ 2.8f, 0.50f, 1.85f, 2.0f };
    }
}

DroneSpec makeFallbackDroneSpec() {
    DroneSpec spec;
    spec.id = "default_quad";
    spec.displayName = "ALMERIA MK.II";
    spec.description = "Field-rigged perfboard desert micro-quad";
    spec.modelPath = "quadcopter.glb";
    spec.massKg = 0.085f;
    spec.maxThrustRatio = 2.6f;
    spec.maxSpeedMps = 18.0f;
    spec.agility = 1.0f;
    spec.batteryDrainPerSec = 0.65f;
    spec.accentColor = COL_COPPER_OXIDE;
    return spec;
}

void drawScopedGrid(Rectangle box, int cols, int rows, Color lineCol) {
    for (int i = 1; i < cols; ++i) {
        const float x = box.x + (box.width * static_cast<float>(i)) / static_cast<float>(cols);
        DrawLineEx(Vector2{ x, box.y }, Vector2{ x, box.y + box.height }, 1.0f, lineCol);
    }
    for (int j = 1; j < rows; ++j) {
        const float y = box.y + (box.height * static_cast<float>(j)) / static_cast<float>(rows);
        DrawLineEx(Vector2{ box.x, y }, Vector2{ box.x + box.width, y }, 1.0f, lineCol);
    }
}

void drawCopperTraceAccent(Vector2 origin, float dirX, float dirY, Color col) {
    const Vector2 p1 = { origin.x + dirX * 22.0f, origin.y };
    const Vector2 p2 = { p1.x + dirX * 5.0f, p1.y + dirY * 5.0f };
    const Vector2 p3 = { p2.x + dirX * 14.0f, p2.y };
    DrawLineEx(origin, p1, 1.2f, col);
    DrawLineEx(p1, p2, 1.2f, col);
    DrawLineEx(p2, p3, 1.2f, col);
    DrawCircleV(p3, 2.2f, col);
    DrawCircleV(p3, 0.9f, COL_ESPRESSO_VOID);
}

} // namespace

// =========================================================
// Lifecycle & Custom Font Engine
// =========================================================
UIEngine::~UIEngine() {
    shutdown();
}

void UIEngine::init(const std::string& assetsDir) {
    if (initialized_) {
        shutdown();
    }

    std::string base = assetsDir.empty() ? "assets" : assetsDir;
    while (!base.empty() && (base.back() == '/' || base.back() == '\\')) {
        base.pop_back();
    }

    auto resolveFontPath = [&base](const char* rel) -> std::string {
        const std::string primary = base + "/" + rel;
        if (FileExists(primary.c_str())) return primary;
        const std::string cwdRel = std::string("assets/") + rel;
        if (FileExists(cwdRel.c_str())) return cwdRel;
        const std::string parentRel = std::string("../assets/") + rel;
        if (FileExists(parentRel.c_str())) return parentRel;
        const std::string absFallback = std::string("D:/3d moddeling/assets/") + rel;
        if (FileExists(absFallback.c_str())) return absFallback;
        return primary;
    };

    const std::string dispPath = resolveFontPath("fonts/space_grotesk_bold.ttf");
    if (FileExists(dispPath.c_str())) {
        fontDisplay_ = LoadFontEx(dispPath.c_str(), 48, nullptr, 0);
        if (IsFontValid(fontDisplay_)) {
            SetTextureFilter(fontDisplay_.texture, TEXTURE_FILTER_BILINEAR);
            ownsDisplayFont_ = true;
        }
    }
    if (!ownsDisplayFont_) {
        fontDisplay_ = GetFontDefault();
    }

    const std::string monoPath = resolveFontPath("fonts/jetbrains_mono_med.ttf");
    if (FileExists(monoPath.c_str())) {
        fontMono_ = LoadFontEx(monoPath.c_str(), 24, nullptr, 0);
        if (IsFontValid(fontMono_)) {
            SetTextureFilter(fontMono_.texture, TEXTURE_FILTER_BILINEAR);
            ownsMonoFont_ = true;
        }
    }
    if (!ownsMonoFont_) {
        fontMono_ = GetFontDefault();
    }

    initialized_ = true;
    tunerOpen_ = false;
    tunerSlide_ = 0.0f;
    timeSec_ = 0.0f;
    frameDt_ = 0.016f;
    bannerAlpha_ = 0.0f;
    trickAlpha_ = 0.0f;
    lastScreen_ = GameScreen::TITLE_MENU;
    activeWidgetId_.clear();
    hangarDroneScroll_ = 0.0f;
    hangarAssetScroll_ = 0.0f;
    tunerScroll_ = 0.0f;
    activePidPreset_ = 0;
    hoverAnims_.clear();
    toggleAnims_.clear();
}

void UIEngine::shutdown() {
    if (IsWindowReady()) {
        if (ownsDisplayFont_ && IsFontValid(fontDisplay_)) {
            UnloadFont(fontDisplay_);
        }
        if (ownsMonoFont_ && IsFontValid(fontMono_)) {
            UnloadFont(fontMono_);
        }
    }
    fontDisplay_ = Font{};
    fontMono_ = Font{};
    ownsDisplayFont_ = false;
    ownsMonoFont_ = false;
    initialized_ = false;
}

bool UIEngine::isTunerOpen() const {
    return tunerOpen_;
}

void UIEngine::toggleTuner() {
    tunerOpen_ = !tunerOpen_;
}

// =========================================================
// Custom TTF Typography Helpers (DrawTextEx / MeasureTextEx ONLY)
// =========================================================
void UIEngine::drawDisplayText(const char* text, float x, float y, float size, Color color,
                               float spacing) const {
    if (!text || text[0] == '\0') return;
    DrawTextEx(fontDisplay_, text, Vector2{ std::round(x), std::round(y) }, size, spacing, color);
}

void UIEngine::drawMonoText(const char* text, float x, float y, float size, Color color,
                            float spacing) const {
    if (!text || text[0] == '\0') return;
    DrawTextEx(fontMono_, text, Vector2{ std::round(x), std::round(y) }, size, spacing, color);
}

float UIEngine::measureDisplay(const char* text, float size, float spacing) const {
    if (!text || text[0] == '\0') return 0.0f;
    return MeasureTextEx(fontDisplay_, text, size, spacing).x;
}

float UIEngine::measureMono(const char* text, float size, float spacing) const {
    if (!text || text[0] == '\0') return 0.0f;
    return MeasureTextEx(fontMono_, text, size, spacing).x;
}

std::string UIEngine::fitDisplayText(const std::string& text, float size, float maxWidth,
                                     float spacing) const {
    if (maxWidth <= 12.0f || text.empty()) return "";
    if (measureDisplay(text.c_str(), size, spacing) <= maxWidth) return text;
    std::string out = text;
    while (out.size() > 3) {
        out.pop_back();
        std::string cand = out + "...";
        if (measureDisplay(cand.c_str(), size, spacing) <= maxWidth) return cand;
    }
    return "...";
}

std::string UIEngine::fitMonoText(const std::string& text, float size, float maxWidth,
                                  float spacing) const {
    if (maxWidth <= 12.0f || text.empty()) return "";
    if (measureMono(text.c_str(), size, spacing) <= maxWidth) return text;
    std::string out = text;
    while (out.size() > 3) {
        out.pop_back();
        std::string cand = out + "...";
        if (measureMono(cand.c_str(), size, spacing) <= maxWidth) return cand;
    }
    return "...";
}

// =========================================================
// Main Draw & Input Loop
// =========================================================
UIAction UIEngine::drawAndHandleInput(const GameHudSnapshot& snap, ControllerState& mutableCtrl, float dt) {
    if (!initialized_) {
        init("assets");
    }

    frameDt_ = clampf(dt, 0.001f, 0.1f);
    timeSec_ += frameDt_;

    if (snap.screen != lastScreen_) {
        activeWidgetId_.clear();
        if (snap.screen != GameScreen::PLAYING && snap.screen != GameScreen::PAUSED) {
            tunerOpen_ = false;
            tunerSlide_ = 0.0f;
        }
        lastScreen_ = snap.screen;
    }

    mousePos_ = GetMousePosition();
    mousePressedThisFrame_ = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    mouseDown_ = IsMouseButtonDown(MOUSE_BUTTON_LEFT);
    mouseReleasedThisFrame_ = IsMouseButtonReleased(MOUSE_BUTTON_LEFT);

    const float targetSlide = (tunerOpen_ && snap.screen == GameScreen::PLAYING) ? 1.0f : 0.0f;
    tunerSlide_ = lerpf(tunerSlide_, targetSlide, std::min(1.0f, frameDt_ * 12.0f));
    if (std::fabs(tunerSlide_ - targetSlide) < 0.002f) {
        tunerSlide_ = targetSlide;
    }

    const float targetBanner = (!snap.statusBanner.empty() && snap.statusBannerTimer > 0.0f)
        ? clampf(snap.statusBannerTimer * 2.5f, 0.0f, 1.0f)
        : 0.0f;
    bannerAlpha_ = lerpf(bannerAlpha_, targetBanner, std::min(1.0f, frameDt_ * 14.0f));

    const float targetTrick = (!snap.stunts.lastTrickLabel.empty() && snap.stunts.trickBannerTimer > 0.0f)
        ? clampf(snap.stunts.trickBannerTimer * 3.0f, 0.0f, 1.0f)
        : 0.0f;
    trickAlpha_ = lerpf(trickAlpha_, targetTrick, std::min(1.0f, frameDt_ * 15.0f));

    UIAction action;

    switch (snap.screen) {
        case GameScreen::TITLE_MENU:
            drawTitleMenu(snap, action);
            break;
        case GameScreen::HANGAR_SELECT:
            drawHangarSelect(snap, action);
            break;
        case GameScreen::WORKBENCH_UPGRADES:
            drawWorkbenchModal(snap, action);
            break;
        case GameScreen::PLAYING:
            drawPlayingHud(snap, mutableCtrl, action);
            break;
        case GameScreen::PAUSED:
        case GameScreen::MISSION_COMPLETE:
        case GameScreen::GAME_OVER: {
            const Vector2 savedMouse = mousePos_;
            const bool savedPressed = mousePressedThisFrame_;
            const bool savedDown = mouseDown_;
            const bool savedReleased = mouseReleasedThisFrame_;
            mousePos_ = Vector2{ -10000.0f, -10000.0f };
            mousePressedThisFrame_ = false;
            mouseDown_ = false;
            mouseReleasedThisFrame_ = false;
            drawPlayingHud(snap, mutableCtrl, action);
            mousePos_ = savedMouse;
            mousePressedThisFrame_ = savedPressed;
            mouseDown_ = savedDown;
            mouseReleasedThisFrame_ = savedReleased;
            action = UIAction{};
            drawModalOverlay(snap, action);
            break;
        }
    }

    if (mouseReleasedThisFrame_ || !mouseDown_) {
        activeWidgetId_.clear();
    }

    return action;
}

// =========================================================
// Custom Almeria Avionics Vector Primitives
// =========================================================
float UIEngine::updateHoverAnim(const char* id, bool hovered) {
    float& anim = hoverAnims_[id];
    const float target = hovered ? 1.0f : 0.0f;
    anim = lerpf(anim, target, std::min(1.0f, frameDt_ * 14.0f));
    return anim;
}

float UIEngine::updateToggleAnim(const char* id, bool state) {
    auto it = toggleAnims_.find(id);
    if (it == toggleAnims_.end()) {
        toggleAnims_[id] = state ? 1.0f : 0.0f;
        return toggleAnims_[id];
    }
    it->second = lerpf(it->second, state ? 1.0f : 0.0f, std::min(1.0f, frameDt_ * 15.0f));
    return it->second;
}

void UIEngine::drawAvionicsPanel(Rectangle r, Color fill, Color border, bool brassRivets) const {
    const float b = clampf(std::min(r.width, r.height) * 0.14f, 5.0f, 10.0f);
    const float x = r.x;
    const float y = r.y;
    const float w = r.width;
    const float h = r.height;

    const Vector2 v[8] = {
        { x + b,     y },
        { x + w - b, y },
        { x + w,     y + b },
        { x + w,     y + h - b },
        { x + w - b, y + h },
        { x + b,     y + h },
        { x,         y + h - b },
        { x,         y + b }
    };

    const Vector2 center = { x + w * 0.5f, y + h * 0.5f };

    // Warm drop shadow
    const Vector2 sCenter = { center.x, center.y + 4.0f };
    for (int i = 0; i < 8; ++i) {
        Vector2 sa = { v[i].x, v[i].y + 4.0f };
        Vector2 sb = { v[(i + 1) % 8].x, v[(i + 1) % 8].y + 4.0f };
        drawTriangleCCW(sCenter, sa, sb, Color{ 8, 6, 5, 110 });
    }

    // Beveled panel body
    for (int i = 0; i < 8; ++i) {
        drawTriangleCCW(center, v[i], v[(i + 1) % 8], fill);
    }

    // Sun-washed upper sheen strip
    if (w > b * 2.5f && h > 24.0f) {
        DrawRectangleRec(Rectangle{ x + b + 2.0f, y + 1.5f, w - b * 2.0f - 4.0f, 10.0f },
                         Color{ 239, 230, 213, 12 });
    }

    // Beveled border perimeter
    for (int i = 0; i < 8; ++i) {
        DrawLineEx(v[i], v[(i + 1) % 8], 1.35f, border);
    }

    // PCB copper-trace line accents
    if (w >= 96.0f && h >= 52.0f) {
        const Color traceCol = ColorAlpha(COL_COPPER_OXIDE, 0.34f);
        drawCopperTraceAccent(Vector2{ x + b + 14.0f, y + 4.0f }, 1.0f, 1.0f, traceCol);
        drawCopperTraceAccent(Vector2{ x + w - b - 14.0f, y + h - 4.0f }, -1.0f, -1.0f, traceCol);
    }

    // Brass rivets at corners
    if (brassRivets && w >= 64.0f && h >= 44.0f) {
        const float inset = b + 4.0f;
        const Vector2 rivets[4] = {
            { x + inset,     y + 8.5f },
            { x + w - inset, y + 8.5f },
            { x + inset,     y + h - 8.5f },
            { x + w - inset, y + h - 8.5f }
        };
        for (int i = 0; i < 4; ++i) {
            DrawCircleV(rivets[i], 2.5f, COL_BRASS_RIVET);
            DrawCircleV(Vector2{ rivets[i].x - 0.6f, rivets[i].y - 0.6f }, 0.9f,
                        ColorAlpha(COL_BLEACHED_SAND, 0.6f));
        }
    }
}

void UIEngine::drawAnalogDial(Vector2 center, float radius, float normVal, float innerArcFrac,
                              const char* valueTxt, const char* unitTxt, Color accent) const {
    const float clampedNorm = clampf(normVal, 0.0f, 1.0f);
    const float clampedInner = clampf(innerArcFrac, 0.0f, 1.0f);

    constexpr float kStartDeg = 135.0f;
    constexpr float kSpanDeg  = 270.0f;
    constexpr float kEndDeg   = kStartDeg + kSpanDeg;

    // Dial housing & brass bezel
    DrawCircleV(center, radius + 2.0f, Color{ 16, 14, 12, 240 });
    DrawCircleV(center, radius, COL_WARM_SLATE);
    DrawCircleLinesV(center, radius, COL_BRASS_RIVET);
    DrawCircleLinesV(center, radius - 2.0f, ColorAlpha(COL_COPPER_OXIDE, 0.35f));

    // Background arc tracks
    DrawRing(center, radius - 8.0f, radius - 4.0f, kStartDeg, kEndDeg, 36, Color{ 44, 38, 34, 220 });
    if (clampedNorm > 0.005f) {
        DrawRing(center, radius - 8.0f, radius - 4.0f, kStartDeg,
                 kStartDeg + kSpanDeg * clampedNorm, 36, accent);
    }

    // Inner Boost Capacitor arc
    const Color capCol = (clampedInner > 0.25f) ? COL_SUN_GOLD : COL_TERRACOTTA;
    DrawRing(center, radius - 14.0f, radius - 10.5f, kStartDeg, kEndDeg, 32, Color{ 38, 33, 29, 200 });
    if (clampedInner > 0.005f) {
        DrawRing(center, radius - 14.0f, radius - 10.5f, kStartDeg,
                 kStartDeg + kSpanDeg * clampedInner, 32, capCol);
    }

    // Brass & bleached-sand graduation ticks
    for (int i = 0; i <= 12; ++i) {
        const float deg = kStartDeg + (kSpanDeg * static_cast<float>(i)) / 12.0f;
        const float rad = deg * DEG2RAD;
        const bool major = (i % 3 == 0);
        const float rOuter = radius - 3.0f;
        const float rInner = major ? (radius - 11.5f) : (radius - 7.5f);
        DrawLineEx(
            Vector2{ center.x + std::cos(rad) * rInner, center.y + std::sin(rad) * rInner },
            Vector2{ center.x + std::cos(rad) * rOuter, center.y + std::sin(rad) * rOuter },
            major ? 1.6f : 1.0f,
            major ? COL_BLEACHED_SAND : COL_BRASS_RIVET
        );
    }

    // Sweeping needle
    const float needleRad = (kStartDeg + kSpanDeg * clampedNorm) * DEG2RAD;
    const Vector2 tip = {
        center.x + std::cos(needleRad) * (radius - 7.0f),
        center.y + std::sin(needleRad) * (radius - 7.0f)
    };
    const Vector2 tail = {
        center.x - std::cos(needleRad) * 9.0f,
        center.y - std::sin(needleRad) * 9.0f
    };
    const Vector2 perp = { -std::sin(needleRad) * 2.4f, std::cos(needleRad) * 2.4f };
    drawTriangleCCW(tip, Vector2{ center.x + perp.x, center.y + perp.y },
                    Vector2{ center.x - perp.x, center.y - perp.y }, COL_TERRACOTTA);
    DrawLineEx(tail, tip, 1.5f, COL_BLEACHED_SAND);
    DrawCircleV(center, 4.5f, COL_BRASS_RIVET);
    DrawCircleV(center, 2.0f, COL_ESPRESSO_VOID);

    // Center value + unit readouts
    if (valueTxt) {
        const float vw = measureDisplay(valueTxt, 17.0f);
        drawDisplayText(valueTxt, center.x - vw * 0.5f, center.y + 8.0f, 17.0f, COL_BLEACHED_SAND);
    }
    if (unitTxt) {
        const float uw = measureMono(unitTxt, 10.0f);
        drawMonoText(unitTxt, center.x - uw * 0.5f, center.y + 25.0f, 10.0f, COL_MUTED_SAND);
    }
}

bool UIEngine::drawButton(const char* id, Rectangle r, const char* label, const char* sublabel,
                          bool primary, bool selected, Color accent) {
    const bool hovered = CheckCollisionPointRec(mousePos_, r) &&
                         (activeWidgetId_.empty() || activeWidgetId_ == id);
    if (hovered && mousePressedThisFrame_ && activeWidgetId_.empty()) {
        activeWidgetId_ = id;
    }
    const bool isPressed = (activeWidgetId_ == id && mouseDown_ && hovered);
    const bool clicked = (activeWidgetId_ == id && mouseReleasedThisFrame_ && hovered);

    const float hoverAnim = updateHoverAnim(id, hovered);
    const float roundness = (r.height <= 32.0f) ? 0.18f : 0.10f;

    Color baseFill = primary
        ? ColorAlpha(accent, 0.28f)
        : (selected ? ColorAlpha(accent, 0.18f) : COL_WARM_SLATE);
    Color hoverFill = primary
        ? ColorAlpha(accent, 0.45f)
        : ColorAlpha(accent, 0.26f);
    Color fill = ColorLerp(baseFill, hoverFill, hoverAnim);
    if (isPressed) {
        fill = ColorBrightness(fill, -0.22f);
    }

    Color border = ColorLerp(
        (primary || selected) ? ColorAlpha(accent, 0.90f) : COL_WARM_BORDER,
        accent,
        hoverAnim
    );

    DrawRectangleRounded(r, roundness, 4, fill);
    DrawRectangleRoundedLinesEx(r, roundness, 4, (selected || primary) ? 1.6f : 1.15f, border);

    // Left copper/brass indicator stripe
    if (primary || selected || hoverAnim > 0.05f) {
        const float barAlpha = (primary || selected) ? 0.95f : hoverAnim * 0.85f;
        const float barH = r.height - 10.0f;
        if (barH > 4.0f) {
            DrawRectangleRec(Rectangle{ r.x + 3.0f, r.y + 5.0f, 3.0f, barH },
                             ColorAlpha(accent, barAlpha));
        }
    }

    const float mainSize = (r.height >= 44.0f) ? 16.0f : ((r.height >= 34.0f) ? 13.0f : 11.5f);
    const bool hasSub = (sublabel != nullptr && sublabel[0] != '\0');
    const float maxTextW = r.width - 20.0f;
    const Color labelCol = (primary || selected || hoverAnim > 0.45f) ? COL_BLEACHED_SAND : Color{ 218, 206, 188, 255 };

    if (hasSub) {
        const std::string fittedMain = fitDisplayText(label ? label : "", mainSize, maxTextW);
        const std::string fittedSub = fitMonoText(sublabel, 10.5f, maxTextW);
        const float textX = r.x + 13.0f;
        const float totalH = mainSize + 15.0f;
        const float startY = r.y + (r.height - totalH) * 0.5f;
        drawDisplayText(fittedMain.c_str(), textX, startY, mainSize, labelCol);
        drawMonoText(fittedSub.c_str(), textX, startY + mainSize + 3.0f, 10.5f, COL_MUTED_SAND);
    } else {
        const std::string fittedMain = fitMonoText(label ? label : "", mainSize, maxTextW);
        const float mainW = measureMono(fittedMain.c_str(), mainSize);
        const float textX = r.x + (r.width - mainW) * 0.5f;
        const float textY = r.y + (r.height - mainSize) * 0.5f;
        drawMonoText(fittedMain.c_str(), textX, textY, mainSize, labelCol);
    }

    return clicked;
}

bool UIEngine::drawPillToggle(const char* id, Rectangle r, const char* label, bool value, Color accent) {
    const bool hovered = CheckCollisionPointRec(mousePos_, r) &&
                         (activeWidgetId_.empty() || activeWidgetId_ == id);
    if (hovered && mousePressedThisFrame_ && activeWidgetId_.empty()) {
        activeWidgetId_ = id;
    }
    const bool clicked = (activeWidgetId_ == id && mouseReleasedThisFrame_ && hovered);

    const float hoverAnim = updateHoverAnim(id, hovered);
    const float toggleAnim = updateToggleAnim(id, value);

    Color bg = ColorLerp(COL_WARM_SLATE, Color{ 44, 37, 32, 238 }, hoverAnim);
    Color border = ColorLerp(value ? ColorAlpha(accent, 0.78f) : COL_WARM_BORDER, accent, hoverAnim);
    DrawRectangleRounded(r, 0.18f, 4, bg);
    DrawRectangleRoundedLinesEx(r, 0.18f, 4, 1.15f, border);

    drawMonoText(label, r.x + 10.0f, r.y + (r.height - 12.0f) * 0.5f, 12.0f,
                 value ? COL_BLEACHED_SAND : COL_MUTED_SAND);

    const float swW = 36.0f;
    const float swH = 17.0f;
    const float swX = r.x + r.width - swW - 9.0f;
    const float swY = r.y + (r.height - swH) * 0.5f;
    Rectangle track = { swX, swY, swW, swH };

    Color trackCol = ColorLerp(Color{ 46, 40, 35, 255 }, ColorAlpha(accent, 0.45f), toggleAnim);
    DrawRectangleRounded(track, 0.45f, 6, trackCol);
    DrawRectangleRoundedLinesEx(track, 0.45f, 6, 1.0f,
                                ColorLerp(COL_WARM_BORDER, accent, toggleAnim));

    const float knobR = 6.2f;
    const float knobX = lerpf(swX + 9.0f, swX + swW - 9.0f, toggleAnim);
    const float knobY = swY + swH * 0.5f;
    DrawCircleV(Vector2{ knobX, knobY }, knobR, ColorLerp(COL_MUTED_SAND, accent, toggleAnim));

    return clicked;
}

bool UIEngine::drawSlider(const char* id, Rectangle r, const char* label, float& value,
                          float minVal, float maxVal, const char* fmt, Color accent) {
    const bool hovered = CheckCollisionPointRec(mousePos_, r) &&
                         (activeWidgetId_.empty() || activeWidgetId_ == id);
    if (hovered && mousePressedThisFrame_ && activeWidgetId_.empty()) {
        activeWidgetId_ = id;
    }

    const bool dragging = (activeWidgetId_ == id && mouseDown_);
    const float hoverAnim = updateHoverAnim(id, hovered || dragging);

    const float trackX = r.x + 4.0f;
    const float trackW = std::max(40.0f, r.width - 8.0f);
    const float trackY = r.y + r.height - 9.0f;
    const float trackH = 5.0f;

    bool changed = false;
    if (dragging && maxVal > minVal) {
        const float norm = clampf((mousePos_.x - trackX) / trackW, 0.0f, 1.0f);
        const float nextVal = minVal + norm * (maxVal - minVal);
        if (std::fabs(nextVal - value) > 0.0001f) {
            value = nextVal;
            changed = true;
        }
    }

    const float norm = (maxVal > minVal) ? clampf((value - minVal) / (maxVal - minVal), 0.0f, 1.0f) : 0.0f;

    drawMonoText(label, r.x + 2.0f, r.y + 1.0f, 11.0f,
                 dragging ? COL_BLEACHED_SAND : COL_MUTED_SAND);

    char valBuf[32];
    std::snprintf(valBuf, sizeof(valBuf), fmt, value);
    const float valW = measureMono(valBuf, 11.0f);
    drawMonoText(valBuf, r.x + r.width - valW - 2.0f, r.y + 1.0f, 11.0f,
                 (dragging || hovered) ? accent : COL_BLEACHED_SAND);

    Rectangle trackRec = { trackX, trackY, trackW, trackH };
    DrawRectangleRounded(trackRec, 0.45f, 4, Color{ 44, 38, 33, 235 });

    if (norm > 0.005f) {
        Rectangle fillRec = { trackX, trackY, std::max(4.0f, trackW * norm), trackH };
        DrawRectangleRounded(fillRec, 0.45f, 4, ColorAlpha(accent, 0.88f));
    }

    const float thumbX = trackX + trackW * norm;
    const float thumbY = trackY + trackH * 0.5f;
    const float thumbR = dragging ? 6.5f : (5.0f + hoverAnim * 1.1f);
    DrawCircleV(Vector2{ thumbX, thumbY }, thumbR + 2.0f, ColorAlpha(accent, 0.22f * (0.4f + hoverAnim)));
    DrawCircleV(Vector2{ thumbX, thumbY }, thumbR, dragging ? COL_BLEACHED_SAND : accent);
    DrawCircleLinesV(Vector2{ thumbX, thumbY }, thumbR, COL_ESPRESSO_VOID);

    return changed;
}

void UIEngine::drawProgressBar(Rectangle r, float fraction, Color fillColor, Color trackColor, int segments) const {
    const float f = clampf(fraction, 0.0f, 1.0f);
    DrawRectangleRounded(r, 0.25f, 4, trackColor);

    if (segments > 1) {
        const float gap = 2.0f;
        const float segW = (r.width - gap * static_cast<float>(segments - 1)) / static_cast<float>(segments);
        const int litSegs = static_cast<int>(std::round(f * static_cast<float>(segments)));
        for (int i = 0; i < segments; ++i) {
            Rectangle sr = { r.x + static_cast<float>(i) * (segW + gap), r.y + 1.0f, segW, r.height - 2.0f };
            Color col = (i < litSegs) ? fillColor : Color{ 44, 38, 34, 195 };
            DrawRectangleRounded(sr, 0.2f, 3, col);
        }
    } else if (f > 0.005f) {
        Rectangle fillRec = { r.x + 1.0f, r.y + 1.0f, std::max(3.0f, (r.width - 2.0f) * f), r.height - 2.0f };
        DrawRectangleRounded(fillRec, 0.25f, 4, fillColor);
    }
    DrawRectangleRoundedLinesEx(r, 0.25f, 4, 1.0f, ColorAlpha(COL_WARM_BORDER, 0.75f));
}

void UIEngine::drawBadge(float x, float y, const char* text, Color accent, float fontSize) const {
    const float tw = measureMono(text, fontSize);
    Rectangle r = { x, y, tw + 14.0f, fontSize + 7.0f };
    DrawRectangleRounded(r, 0.25f, 4, ColorAlpha(accent, 0.18f));
    DrawRectangleRoundedLinesEx(r, 0.25f, 4, 1.0f, ColorAlpha(accent, 0.78f));
    drawMonoText(text, x + 7.0f, y + 3.5f, fontSize, accent);
}

// =========================================================
// Screen 1: TITLE_MENU (Sun-Bleached Almeria Expedition Console)
// =========================================================
void UIEngine::drawTitleMenu(const GameHudSnapshot& snap, UIAction& action) {
    const float sw = static_cast<float>(GetScreenWidth());
    const float sh = static_cast<float>(GetScreenHeight());

    const float panelW = clampf(sw * 0.365f, 420.0f, 492.0f);
    const float margin = 22.0f;
    Rectangle consoleRec = { margin, margin, panelW, std::max(580.0f, sh - margin * 2.0f) };
    drawAvionicsPanel(consoleRec, COL_ESPRESSO_VOID, ColorAlpha(COL_BRASS_RIVET, 0.75f), true);

    const float x = consoleRec.x + 20.0f;
    const float innerW = consoleRec.width - 40.0f;
    float y = consoleRec.y + 18.0f;

    // Header telemetry bar
    const float pulse = 0.55f + 0.45f * std::sin(timeSec_ * 3.5f);
    DrawCircleV(Vector2{ x + 5.0f, y + 6.5f }, 4.0f, ColorAlpha(COL_OLIVE_PCB, pulse));
    drawMonoText("ALMERIA TELEMETRY // LINK READY", x + 16.0f, y, 11.0f, COL_OLIVE_PCB);
    drawBadge(x + innerW - 94.0f, y - 3.0f, "RAGE // V2", COL_BRASS_RIVET, 10.5f);
    y += 22.0f;

    // Expedition Title
    drawDisplayText("COSTA DE COBRE // LAS NEGRAS", x + 1.0f, y + 1.0f, 23.0f, ColorAlpha(COL_COPPER_OXIDE, 0.35f));
    drawDisplayText("COSTA DE COBRE // LAS NEGRAS", x, y, 23.0f, COL_BLEACHED_SAND);
    y += 27.0f;
    drawMonoText("SUN-BLEACHED FIELD AVIONICS & STREAMING QUAD ARENA", x, y, 10.5f, COL_MUTED_SAND);
    y += 17.0f;

    DrawLineEx(Vector2{ x, y }, Vector2{ x + innerW, y }, 1.2f, ColorAlpha(COL_COPPER_OXIDE, 0.45f));
    y += 10.0f;

    // Section 1: Game Mode 2x2 Cards
    drawMonoText("SORTIE PROFILE", x, y, 11.5f, COL_COPPER_OXIDE);
    y += 17.0f;

    const float modeGap = 8.0f;
    const float modeW = (innerW - modeGap) * 0.5f;
    const float modeH = 52.0f;
    const GameModeType modes[4] = {
        GameModeType::FREE_FLIGHT,
        GameModeType::TIME_TRIAL,
        GameModeType::ORB_HUNT,
        GameModeType::SWARM_INTERCEPT
    };
    const Color modeCols[4] = { COL_COPPER_OXIDE, COL_SUN_GOLD, COL_OLIVE_PCB, COL_TERRACOTTA };

    for (int i = 0; i < 4; ++i) {
        const int col = i % 2;
        const int row = i / 2;
        Rectangle mr = {
            x + static_cast<float>(col) * (modeW + modeGap),
            y + static_cast<float>(row) * (modeH + modeGap),
            modeW,
            modeH
        };
        char btnId[32];
        std::snprintf(btnId, sizeof(btnId), "title_mode_%d", i);
        if (drawButton(btnId, mr, gameModeLabel(modes[i]), gameModeSubLabel(modes[i]),
                       false, snap.gameMode == modes[i], modeCols[i])) {
            action.type = UIActionType::SET_GAME_MODE;
            action.intParam = static_cast<int>(modes[i]);
            action.strParam = gameModeLabel(modes[i]);
        }
    }
    y += modeH * 2.0f + modeGap + 12.0f;

    // Section 2: Active Airframe Preview + Prev/Next Selector
    drawMonoText("ACTIVE AIRFRAME", x, y, 11.5f, COL_COPPER_OXIDE);
    const int droneCount = static_cast<int>(snap.availableDrones.size());
    char countBuf[32];
    std::snprintf(countBuf, sizeof(countBuf), "%d READY", std::max(1, droneCount));
    drawMonoText(countBuf, x + innerW - measureMono(countBuf, 10.5f), y, 10.5f, COL_DUSTY_UMBER);
    y += 17.0f;

    const float arrowW = 34.0f;
    const float droneCardH = 84.0f;
    Rectangle prevRec = { x, y, arrowW, droneCardH };
    Rectangle cardRec = { x + arrowW + 6.0f, y, innerW - (arrowW + 6.0f) * 2.0f, droneCardH };
    Rectangle nextRec = { x + innerW - arrowW, y, arrowW, droneCardH };

    if (drawButton("title_drone_prev", prevRec, "<", nullptr, false, false, COL_BRASS_RIVET) && droneCount > 1) {
        const int cur = std::clamp(snap.selectedDroneIndex, 0, droneCount - 1);
        const int nextIdx = (cur - 1 + droneCount) % droneCount;
        action.type = UIActionType::SELECT_DRONE;
        action.intParam = nextIdx;
        action.strParam = snap.availableDrones[nextIdx].id;
    }

    DroneSpec activeDrone = makeFallbackDroneSpec();
    if (droneCount > 0) {
        const int idx = std::clamp(snap.selectedDroneIndex, 0, droneCount - 1);
        activeDrone = snap.availableDrones[idx];
    }

    drawAvionicsPanel(cardRec, COL_WARM_SLATE, ColorAlpha(COL_BRASS_RIVET, 0.72f), false);
    DrawRectangleRec(Rectangle{ cardRec.x + 5.0f, cardRec.y + 8.0f, 4.0f, cardRec.height - 16.0f },
                     COL_COPPER_OXIDE);

    const float dx = cardRec.x + 16.0f;
    const float dw = cardRec.width - 26.0f;
    drawDisplayText(fitDisplayText(activeDrone.displayName, 15.0f, dw).c_str(),
                    dx, cardRec.y + 8.0f, 15.0f, COL_BLEACHED_SAND);
    drawMonoText(fitMonoText(extractFileName(activeDrone.modelPath), 10.5f, dw).c_str(),
                 dx, cardRec.y + 27.0f, 10.5f, COL_COPPER_OXIDE);
    drawMonoText(fitMonoText(activeDrone.description, 10.5f, dw).c_str(),
                 dx, cardRec.y + 42.0f, 10.5f, COL_MUTED_SAND);

    char spBuf[64];
    std::snprintf(spBuf, sizeof(spBuf), "SPD %.0fm/s  |  TWR %.1fx  |  AGL %.1fx",
                  activeDrone.maxSpeedMps, activeDrone.maxThrustRatio, activeDrone.agility);
    drawMonoText(fitMonoText(spBuf, 10.5f, dw).c_str(), dx, cardRec.y + 62.0f, 10.5f, COL_SUN_GOLD);

    if (drawButton("title_drone_next", nextRec, ">", nullptr, false, false, COL_BRASS_RIVET) && droneCount > 1) {
        const int cur = std::clamp(snap.selectedDroneIndex, 0, droneCount - 1);
        const int nextIdx = (cur + 1) % droneCount;
        action.type = UIActionType::SELECT_DRONE;
        action.intParam = nextIdx;
        action.strParam = snap.availableDrones[nextIdx].id;
    }

    y += droneCardH + 12.0f;

    // Section 3: Quality Preset Pills
    drawMonoText("RAGE QUALITY PRESET", x, y, 11.5f, COL_COPPER_OXIDE);
    y += 17.0f;

    const float qGap = 7.0f;
    const float qW = (innerW - qGap * 2.0f) / 3.0f;
    const float qH = 30.0f;
    const QualityPreset qPresets[3] = {
        QualityPreset::PI_3A_TURBO,
        QualityPreset::BALANCED,
        QualityPreset::HIGH_PBR
    };
    const Color qCols[3] = { COL_OLIVE_PCB, COL_COPPER_OXIDE, COL_SUN_GOLD };
    for (int i = 0; i < 3; ++i) {
        char qId[32];
        std::snprintf(qId, sizeof(qId), "title_qual_%d", i);
        if (drawButton(qId, Rectangle{ x + static_cast<float>(i) * (qW + qGap), y, qW, qH },
                       qualityPresetLabel(qPresets[i]), nullptr, false,
                       snap.renderSettings.qualityPreset == qPresets[i], qCols[i])) {
            action.type = UIActionType::SET_QUALITY_PRESET;
            action.intParam = static_cast<int>(qPresets[i]);
            action.strParam = qualityPresetLabel(qPresets[i]);
        }
    }
    y += qH + 10.0f;

    // Section 4: Sky Theme Pills
    drawMonoText("ATMOSPHERE", x, y, 11.5f, COL_COPPER_OXIDE);
    y += 17.0f;

    const float skyH = 28.0f;
    const SkyTheme themes[3] = {
        SkyTheme::DAYLIGHT_SKY,
        SkyTheme::OUTDOOR_GOLDEN,
        SkyTheme::INDOOR_HANGAR
    };
    const Color themeCols[3] = { COL_BLEACHED_SAND, COL_SUN_GOLD, COL_BRASS_RIVET };
    for (int i = 0; i < 3; ++i) {
        char tId[32];
        std::snprintf(tId, sizeof(tId), "title_sky_%d", i);
        if (drawButton(tId, Rectangle{ x + static_cast<float>(i) * (qW + qGap), y, qW, skyH },
                       skyThemeLabel(themes[i]), nullptr, false,
                       snap.skyTheme == themes[i], themeCols[i])) {
            action.type = UIActionType::SET_SKY_THEME;
            action.intParam = static_cast<int>(themes[i]);
            action.strParam = skyThemeLabel(themes[i]);
        }
    }
    y += skyH + 14.0f;

    // Section 5: Primary Action Buttons
    const float launchH = 46.0f;
    if (drawButton("title_launch", Rectangle{ x, y, innerW, launchH },
                   "LAUNCH EXPEDITION", "ENTER COSTA DE COBRE ARENA",
                   true, false, COL_COPPER_OXIDE)) {
        action.type = UIActionType::START_GAME;
        action.intParam = snap.selectedDroneIndex;
        action.strParam = activeDrone.id;
    }
    y += launchH + 8.0f;

    const float secH = 36.0f;
    const float halfW = (innerW - 8.0f) * 0.5f;
    if (drawButton("title_hangar", Rectangle{ x, y, halfW, secH },
                   "HANGAR", nullptr, false, false, COL_BRASS_RIVET)) {
        action.type = UIActionType::OPEN_HANGAR;
    }
    if (drawButton("title_bench", Rectangle{ x + halfW + 8.0f, y, halfW, secH },
                   "WORKBENCH [U]", nullptr, false, false, COL_OLIVE_PCB)) {
        action.type = UIActionType::OPEN_WORKBENCH;
    }
    y += secH + 8.0f;

    if (drawButton("title_exit", Rectangle{ x, y, innerW, 32.0f },
                   "EXIT", nullptr, false, false, COL_TERRACOTTA)) {
        action.type = UIActionType::QUIT_GAME;
    }

    // Bottom footer hint inside console
    const float footY = consoleRec.y + consoleRec.height - 22.0f;
    drawMonoText("WASD+SPACE Flight | SHIFT Boost | T Diag | U Bench | C Cam",
                 x, footY, 10.0f, COL_DUSTY_UMBER);

    // Top-right Showcase & Profile Copper Badge
    const float infoW = 292.0f;
    const float infoH = 92.0f;
    Rectangle infoRec = { sw - infoW - 22.0f, 22.0f, infoW, infoH };
    drawAvionicsPanel(infoRec, COL_ESPRESSO_VOID, COL_WARM_BORDER, true);

    drawMonoText("3D SHOWCASE // LAS NEGRAS", infoRec.x + 14.0f, infoRec.y + 10.0f, 11.0f, COL_BRASS_RIVET);
    Rectangle muteRec = { infoRec.x + infoRec.width - 82.0f, infoRec.y + 7.0f, 68.0f, 22.0f };
    if (drawButton("title_mute", muteRec, snap.muted ? "MUTED" : "SFX ON", nullptr,
                   false, !snap.muted, snap.muted ? COL_TERRACOTTA : COL_OLIVE_PCB)) {
        action.type = UIActionType::TOGGLE_MUTE;
    }

    char copperBuf[48];
    std::snprintf(copperBuf, sizeof(copperBuf), "COPPER CREDITS: %d Cu", snap.profile.copperCredits);
    drawMonoText(copperBuf, infoRec.x + 14.0f, infoRec.y + 36.0f, 12.0f, COL_SUN_GOLD);

    char recBuf[64];
    if (snap.bestLapTime > 0.0f) {
        std::snprintf(recBuf, sizeof(recBuf), "HI-SCORE %d  |  LAP %s",
                      snap.highScore, formatTimer(snap.bestLapTime).c_str());
    } else {
        std::snprintf(recBuf, sizeof(recBuf), "HI-SCORE %d  |  CLEARED %d",
                      snap.highScore, snap.profile.totalEncountersCleared);
    }
    drawMonoText(recBuf, infoRec.x + 14.0f, infoRec.y + 58.0f, 10.5f, COL_MUTED_SAND);
}

// =========================================================
// Screen 2: HANGAR_SELECT (Airframes & Live Asset Library)
// =========================================================
void UIEngine::drawHangarSelect(const GameHudSnapshot& snap, UIAction& action) {
    const float sw = static_cast<float>(GetScreenWidth());
    const float sh = static_cast<float>(GetScreenHeight());
    const float margin = 20.0f;

    DrawRectangle(0, 0, static_cast<int>(sw), static_cast<int>(sh), Color{ 14, 11, 9, 138 });

    // Top Header Bar
    Rectangle headerRec = { margin, margin, sw - margin * 2.0f, 64.0f };
    drawAvionicsPanel(headerRec, COL_ESPRESSO_MODAL, ColorAlpha(COL_BRASS_RIVET, 0.85f), true);

    drawDisplayText("HANGAR // AIRFRAME & ASSET REGISTRY",
                    headerRec.x + 18.0f, headerRec.y + 11.0f, 19.0f, COL_BLEACHED_SAND);
    char subBuf[96];
    std::snprintf(subBuf, sizeof(subBuf), "%zu FLYABLE AIRFRAMES  |  %zu LOADED 3D ASSETS  |  %d COPPER",
                  snap.availableDrones.size(), snap.allLoadedAssetSummary.size(), snap.profile.copperCredits);
    drawMonoText(subBuf, headerRec.x + 18.0f, headerRec.y + 38.0f, 11.0f, COL_MUTED_SAND);

    const float btnY = headerRec.y + 13.0f;
    const float btnH = 38.0f;
    Rectangle flyRec    = { headerRec.x + headerRec.width - 174.0f, btnY, 160.0f, btnH };
    Rectangle backRec   = { flyRec.x - 102.0f, btnY, 94.0f, btnH };
    Rectangle benchRec  = { backRec.x - 134.0f, btnY, 126.0f, btnH };
    Rectangle rescanRec = { benchRec.x - 152.0f, btnY, 144.0f, btnH };

    if (drawButton("hangar_rescan", rescanRec, "RESCAN MODELS", nullptr, false, false, COL_SUN_GOLD)) {
        action.type = UIActionType::RESCAN_MODELS;
    }
    if (drawButton("hangar_bench", benchRec, "WORKBENCH", nullptr, false, false, COL_OLIVE_PCB)) {
        action.type = UIActionType::OPEN_WORKBENCH;
    }
    if (drawButton("hangar_back", backRec, "BACK", nullptr, false, false, COL_MUTED_SAND)) {
        action.type = UIActionType::BACK_TO_TITLE;
    }
    if (drawButton("hangar_fly", flyRec, "LAUNCH DRONE", nullptr, true, false, COL_COPPER_OXIDE)) {
        action.type = UIActionType::START_GAME;
        action.intParam = snap.selectedDroneIndex;
        if (snap.selectedDroneIndex >= 0 &&
            snap.selectedDroneIndex < static_cast<int>(snap.availableDrones.size())) {
            action.strParam = snap.availableDrones[snap.selectedDroneIndex].id;
        }
    }

    const float contentY = headerRec.y + headerRec.height + 14.0f;
    const float contentH = std::max(260.0f, sh - contentY - margin);
    const float leftW = std::floor((sw - margin * 2.0f - 14.0f) * 0.63f);
    const float rightX = margin + leftW + 14.0f;
    const float rightW = (sw - margin * 2.0f - 14.0f) - leftW;

    // Left Panel: Airframe Cards Grid
    Rectangle fleetPanel = { margin, contentY, leftW, contentH };
    drawAvionicsPanel(fleetPanel, COL_ESPRESSO_VOID, COL_WARM_BORDER, true);

    drawMonoText("AVAILABLE AIRFRAMES", fleetPanel.x + 16.0f, fleetPanel.y + 12.0f, 12.5f, COL_COPPER_OXIDE);
    drawMonoText("CLICK TO EQUIP | WHEEL TO SCROLL",
                 fleetPanel.x + fleetPanel.width - 238.0f, fleetPanel.y + 13.0f, 10.5f, COL_DUSTY_UMBER);

    Rectangle listViewport = {
        fleetPanel.x + 12.0f,
        fleetPanel.y + 36.0f,
        fleetPanel.width - 24.0f,
        fleetPanel.height - 48.0f
    };

    const int numDrones = static_cast<int>(snap.availableDrones.size());
    const int cols = (listViewport.width >= 630.0f) ? 2 : 1;
    const float gap = 12.0f;
    const float cardW = (listViewport.width - 10.0f - gap * static_cast<float>(cols - 1)) / static_cast<float>(cols);
    const float cardH = 228.0f;
    const int rows = (numDrones + cols - 1) / cols;
    const float totalGridH = rows > 0 ? (static_cast<float>(rows) * cardH + static_cast<float>(rows - 1) * gap) : 0.0f;
    const float maxDroneScroll = std::max(0.0f, totalGridH - listViewport.height);

    if (CheckCollisionPointRec(mousePos_, listViewport)) {
        hangarDroneScroll_ -= GetMouseWheelMove() * 38.0f;
    }
    hangarDroneScroll_ = clampf(hangarDroneScroll_, 0.0f, maxDroneScroll);

    const int scX = static_cast<int>(std::round(listViewport.x));
    const int scY = static_cast<int>(std::round(listViewport.y));
    const int scW = static_cast<int>(std::round(listViewport.width));
    const int scH = static_cast<int>(std::round(listViewport.height));

    if (scW > 1 && scH > 1) {
        BeginScissorMode(scX, scY, scW, scH);

        if (numDrones == 0) {
            drawMonoText("No airframes loaded. Click RESCAN MODELS to index assets.",
                         listViewport.x + 14.0f, listViewport.y + 20.0f, 12.5f, COL_MUTED_SAND);
        } else {
            for (int i = 0; i < numDrones; ++i) {
                const DroneSpec& d = snap.availableDrones[i];
                const int col = i % cols;
                const int row = i / cols;
                Rectangle cr = {
                    listViewport.x + static_cast<float>(col) * (cardW + gap),
                    listViewport.y + static_cast<float>(row) * (cardH + gap) - hangarDroneScroll_,
                    cardW,
                    cardH
                };
                if (cr.y + cr.height < listViewport.y - 4.0f || cr.y > listViewport.y + listViewport.height + 4.0f) {
                    continue;
                }

                const bool selected = (i == snap.selectedDroneIndex);
                const bool cardHover = CheckCollisionPointRec(mousePos_, listViewport) &&
                                       CheckCollisionPointRec(mousePos_, cr);
                char cardId[48];
                std::snprintf(cardId, sizeof(cardId), "hangar_drone_%d", i);
                if (cardHover && mousePressedThisFrame_ && activeWidgetId_.empty()) {
                    activeWidgetId_ = cardId;
                }
                const bool clicked = (activeWidgetId_ == cardId && mouseReleasedThisFrame_ && cardHover);
                const float hAnim = updateHoverAnim(cardId, cardHover);

                if (clicked) {
                    action.type = UIActionType::SELECT_DRONE;
                    action.intParam = i;
                    action.strParam = d.id;
                }

                Color cardFill = ColorLerp(
                    selected ? ColorAlpha(COL_COPPER_OXIDE, 0.16f) : COL_WARM_SLATE,
                    ColorAlpha(COL_COPPER_OXIDE, 0.24f),
                    hAnim
                );
                Color cardBorder = selected
                    ? COL_COPPER_OXIDE
                    : ColorLerp(COL_WARM_BORDER, COL_BRASS_RIVET, hAnim);

                DrawRectangleRounded(cr, 0.04f, 4, cardFill);
                DrawRectangleRoundedLinesEx(cr, 0.04f, 4, selected ? 2.0f : 1.15f, cardBorder);
                DrawRectangleRec(Rectangle{ cr.x + 5.0f, cr.y + 10.0f, 4.0f, cr.height - 20.0f },
                                 selected ? COL_COPPER_OXIDE : COL_BRASS_RIVET);

                const float cx = cr.x + 15.0f;
                const float cw = cr.width - 25.0f;
                float cy = cr.y + 10.0f;

                const float titleMaxW = selected ? (cw - 78.0f) : cw;
                drawDisplayText(fitDisplayText(d.displayName, 14.5f, titleMaxW).c_str(),
                                cx, cy, 14.5f, COL_BLEACHED_SAND);
                if (selected) {
                    drawBadge(cr.x + cr.width - 74.0f, cy - 2.0f, "ACTIVE", COL_COPPER_OXIDE, 10.0f);
                }
                cy += 20.0f;

                std::string meshBone = extractMeshBoneSummary(d, snap.allLoadedAssetSummary);
                std::string metaStr = extractFileName(d.modelPath);
                if (!meshBone.empty()) {
                    metaStr += "  |  " + meshBone;
                }
                drawMonoText(fitMonoText(metaStr, 10.5f, cw).c_str(), cx, cy, 10.5f, COL_BRASS_RIVET);
                cy += 15.0f;

                drawMonoText(fitMonoText(d.description, 10.5f, cw).c_str(), cx, cy, 10.5f, COL_MUTED_SAND);
                cy += 18.0f;

                const float speedNorm  = clampf(d.maxSpeedMps / 30.0f, 0.06f, 1.0f);
                const float thrustNorm = clampf(d.maxThrustRatio / 4.5f, 0.06f, 1.0f);
                const float agilNorm   = clampf(d.agility / 2.2f, 0.06f, 1.0f);
                const float endurNorm  = clampf(1.0f - (d.batteryDrainPerSec - 0.30f) / 1.25f, 0.08f, 1.0f);

                struct StatRow {
                    const char* name;
                    float frac;
                    Color col;
                    char val[24];
                };
                StatRow stats[4] = {
                    { "SPEED",     speedNorm,  COL_COPPER_OXIDE, "" },
                    { "THRUST",    thrustNorm, COL_SUN_GOLD,     "" },
                    { "AGILITY",   agilNorm,   COL_BRASS_RIVET,  "" },
                    { "ENDURANCE", endurNorm,  COL_OLIVE_PCB,    "" }
                };
                std::snprintf(stats[0].val, sizeof(stats[0].val), "%.1f m/s", d.maxSpeedMps);
                std::snprintf(stats[1].val, sizeof(stats[1].val), "%.2fx TWR", d.maxThrustRatio);
                std::snprintf(stats[2].val, sizeof(stats[2].val), "%.2fx", d.agility);
                const float estFlightSec = 100.0f / std::max(0.15f, d.batteryDrainPerSec);
                std::snprintf(stats[3].val, sizeof(stats[3].val), "~%.0fs", estFlightSec);

                for (int s = 0; s < 4; ++s) {
                    drawMonoText(stats[s].name, cx, cy, 10.0f, COL_DUSTY_UMBER);
                    const float vw = measureMono(stats[s].val, 10.5f);
                    drawMonoText(stats[s].val, cx + cw - vw, cy, 10.5f, COL_BLEACHED_SAND);
                    drawProgressBar(Rectangle{ cx, cy + 12.0f, cw, 7.0f }, stats[s].frac,
                                    stats[s].col, Color{ 24, 20, 18, 225 }, 12);
                    cy += 27.0f;
                }

                char footBuf[72];
                std::snprintf(footBuf, sizeof(footBuf), "MASS %.0fg  |  SCALE %.1fx  |  RAD %.2fm",
                              d.massKg * 1000.0f, d.visualScale, d.collisionRadius);
                drawMonoText(fitMonoText(footBuf, 10.0f, cw).c_str(), cx, cr.y + cr.height - 19.0f, 10.0f, COL_DUSTY_UMBER);
            }
        }

        EndScissorMode();
    }

    if (maxDroneScroll > 1.0f) {
        const float sbX = listViewport.x + listViewport.width - 5.0f;
        const float thumbH = std::max(28.0f, listViewport.height * (listViewport.height / totalGridH));
        const float thumbY = listViewport.y + (listViewport.height - thumbH) * (hangarDroneScroll_ / maxDroneScroll);
        DrawRectangleRec(Rectangle{ sbX, listViewport.y, 4.0f, listViewport.height }, Color{ 38, 32, 28, 170 });
        DrawRectangleRec(Rectangle{ sbX, thumbY, 4.0f, thumbH }, ColorAlpha(COL_COPPER_OXIDE, 0.85f));
    }

    // Right Column Top: Selected Airframe Spec + Sky Preview
    const float specH = std::min(212.0f, contentH * 0.42f);
    Rectangle specPanel = { rightX, contentY, rightW, specH };
    drawAvionicsPanel(specPanel, COL_ESPRESSO_VOID, COL_WARM_BORDER, true);

    DroneSpec sel = makeFallbackDroneSpec();
    if (numDrones > 0) {
        sel = snap.availableDrones[std::clamp(snap.selectedDroneIndex, 0, numDrones - 1)];
    }

    const float rx = specPanel.x + 14.0f;
    const float rw = specPanel.width - 28.0f;
    float ry = specPanel.y + 12.0f;

    drawMonoText("SELECTED AIRFRAME SPEC", rx, ry, 11.5f, COL_BRASS_RIVET);
    ry += 17.0f;
    drawDisplayText(fitDisplayText(sel.displayName, 16.0f, rw).c_str(), rx, ry, 16.0f, COL_BLEACHED_SAND);
    ry += 21.0f;
    drawMonoText(fitMonoText("PATH: " + sel.modelPath, 10.5f, rw).c_str(), rx, ry, 10.5f, COL_COPPER_OXIDE);
    ry += 17.0f;

    char pLine1[80], pLine2[80];
    std::snprintf(pLine1, sizeof(pLine1), "Mass: %.3f kg  |  Drag: %.2f  |  TWR: %.2fx",
                  sel.massKg, sel.dragCoeff, sel.maxThrustRatio);
    std::snprintf(pLine2, sizeof(pLine2), "Max Speed: %.1f m/s  |  Drain: %.2f%%/s",
                  sel.maxSpeedMps, sel.batteryDrainPerSec);
    drawMonoText(fitMonoText(pLine1, 10.5f, rw).c_str(), rx, ry, 10.5f, COL_MUTED_SAND);
    ry += 15.0f;
    drawMonoText(fitMonoText(pLine2, 10.5f, rw).c_str(), rx, ry, 10.5f, COL_MUTED_SAND);

    const float skyY = specPanel.y + specPanel.height - 42.0f;
    const float skyGap = 6.0f;
    const float skyW = (rw - skyGap * 2.0f) / 3.0f;
    const SkyTheme themes[3] = { SkyTheme::DAYLIGHT_SKY, SkyTheme::OUTDOOR_GOLDEN, SkyTheme::INDOOR_HANGAR };
    for (int i = 0; i < 3; ++i) {
        char id[32];
        std::snprintf(id, sizeof(id), "hangar_sky_%d", i);
        if (drawButton(id, Rectangle{ rx + static_cast<float>(i) * (skyW + skyGap), skyY, skyW, 28.0f },
                       skyThemeLabel(themes[i]), nullptr, false, snap.skyTheme == themes[i], COL_COPPER_OXIDE)) {
            action.type = UIActionType::SET_SKY_THEME;
            action.intParam = static_cast<int>(themes[i]);
        }
    }

    // Right Column Bottom: Live Asset Library Browser
    const float invY = specPanel.y + specPanel.height + 12.0f;
    const float invH = std::max(120.0f, contentY + contentH - invY);
    Rectangle invPanel = { rightX, invY, rightW, invH };
    drawAvionicsPanel(invPanel, COL_ESPRESSO_VOID, COL_WARM_BORDER, true);

    char invTitle[64];
    std::snprintf(invTitle, sizeof(invTitle), "LIVE ASSET LIBRARY (%zu)", snap.allLoadedAssetSummary.size());
    drawMonoText(invTitle, invPanel.x + 14.0f, invPanel.y + 12.0f, 11.5f, COL_COPPER_OXIDE);

    Rectangle invView = {
        invPanel.x + 12.0f,
        invPanel.y + 34.0f,
        invPanel.width - 24.0f,
        invPanel.height - 46.0f
    };

    const float rowH = 26.0f;
    const float totalInvH = static_cast<float>(snap.allLoadedAssetSummary.size()) * (rowH + 4.0f);
    const float maxInvScroll = std::max(0.0f, totalInvH - invView.height);
    if (CheckCollisionPointRec(mousePos_, invView)) {
        hangarAssetScroll_ -= GetMouseWheelMove() * 32.0f;
    }
    hangarAssetScroll_ = clampf(hangarAssetScroll_, 0.0f, maxInvScroll);

    const int ix = static_cast<int>(std::round(invView.x));
    const int iy = static_cast<int>(std::round(invView.y));
    const int iw = static_cast<int>(std::round(invView.width));
    const int ih = static_cast<int>(std::round(invView.height));

    if (iw > 1 && ih > 1) {
        BeginScissorMode(ix, iy, iw, ih);

        if (snap.allLoadedAssetSummary.empty()) {
            drawMonoText("No loaded model assets reported.", invView.x + 6.0f, invView.y + 10.0f, 11.0f, COL_DUSTY_UMBER);
        } else {
            for (size_t i = 0; i < snap.allLoadedAssetSummary.size(); ++i) {
                const float itemY = invView.y + static_cast<float>(i) * (rowH + 4.0f) - hangarAssetScroll_;
                if (itemY + rowH < invView.y || itemY > invView.y + invView.height) continue;

                Rectangle itemRec = { invView.x, itemY, invView.width - 6.0f, rowH };
                const std::string& entry = snap.allLoadedAssetSummary[i];
                const std::string low = toLowerCopy(entry);

                Color rowTagCol = COL_MUTED_SAND;
                if (low.find("drone") != std::string::npos) rowTagCol = COL_COPPER_OXIDE;
                else if (low.find("gate") != std::string::npos) rowTagCol = COL_SUN_GOLD;
                else if (low.find("pickup") != std::string::npos || low.find("orb") != std::string::npos) rowTagCol = COL_OLIVE_PCB;
                else if (low.find("prop") != std::string::npos) rowTagCol = COL_BRASS_RIVET;

                DrawRectangleRounded(itemRec, 0.14f, 4, (i % 2 == 0) ? COL_WARM_SLATE : COL_SLATE_RECESSED);
                DrawRectangle(static_cast<int>(itemRec.x), static_cast<int>(itemRec.y + 4), 3,
                              static_cast<int>(itemRec.height - 8), rowTagCol);
                drawMonoText(fitMonoText(entry, 10.5f, itemRec.width - 14.0f).c_str(),
                             itemRec.x + 9.0f, itemRec.y + 7.0f, 10.5f, COL_BLEACHED_SAND);
            }
        }

        EndScissorMode();
    }

    if (maxInvScroll > 1.0f) {
        const float sbX = invView.x + invView.width - 4.0f;
        const float thumbH = std::max(22.0f, invView.height * (invView.height / totalInvH));
        const float thumbY = invView.y + (invView.height - thumbH) * (hangarAssetScroll_ / maxInvScroll);
        DrawRectangleRec(Rectangle{ sbX, invView.y, 3.0f, invView.height }, Color{ 38, 32, 28, 160 });
        DrawRectangleRec(Rectangle{ sbX, thumbY, 3.0f, thumbH }, ColorAlpha(COL_COPPER_OXIDE, 0.8f));
    }
}

// =========================================================
// Screen 3: WORKBENCH_UPGRADES (Copper Field Upgrade Shop)
// =========================================================
void UIEngine::drawWorkbenchModal(const GameHudSnapshot& snap, UIAction& action) {
    const float sw = static_cast<float>(GetScreenWidth());
    const float sh = static_cast<float>(GetScreenHeight());

    DrawRectangle(0, 0, static_cast<int>(sw), static_cast<int>(sh), Color{ 14, 11, 9, 195 });

    const float modalW = std::min(720.0f, sw - 40.0f);
    const float modalH = std::min(568.0f, sh - 32.0f);
    Rectangle modal = { (sw - modalW) * 0.5f, (sh - modalH) * 0.5f, modalW, modalH };
    drawAvionicsPanel(modal, COL_ESPRESSO_MODAL, ColorAlpha(COL_BRASS_RIVET, 0.90f), true);

    const float x = modal.x + 24.0f;
    const float w = modal.width - 48.0f;
    float y = modal.y + 18.0f;

    // Header
    drawDisplayText("FIELD WORKBENCH // COSTA DE COBRE", x, y, 21.0f, COL_BLEACHED_SAND);
    y += 26.0f;
    drawMonoText("SPEND BANKED COPPER CREDITS ON PERMANENT AIRFRAME AVIONICS", x, y, 10.5f, COL_MUTED_SAND);

    // Copper Balances on top right
    char bankBuf[32], unbankBuf[32];
    std::snprintf(bankBuf, sizeof(bankBuf), "BANKED: %d Cu", snap.profile.copperCredits);
    std::snprintf(unbankBuf, sizeof(unbankBuf), "UNBANKED: +%d Cu", snap.profile.unbankedCopper);
    const float bw = measureMono(bankBuf, 12.0f) + 16.0f;
    drawBadge(x + w - bw, modal.y + 16.0f, bankBuf, COL_SUN_GOLD, 12.0f);
    if (snap.profile.unbankedCopper > 0) {
        const float uw = measureMono(unbankBuf, 10.5f) + 14.0f;
        drawBadge(x + w - uw, modal.y + 44.0f, unbankBuf, COL_COPPER_OXIDE, 10.5f);
    }

    y += 22.0f;
    DrawLineEx(Vector2{ x, y }, Vector2{ x + w, y }, 1.2f, ColorAlpha(COL_COPPER_OXIDE, 0.5f));
    y += 10.0f;

    // Bank Copper Banner / Button
    const bool canBankHere = (snap.juice.nearbyPadId >= 0 && snap.profile.unbankedCopper > 0);
    if (canBankHere) {
        char bLabel[64];
        std::snprintf(bLabel, sizeof(bLabel), "BANK +%d UNBANKED COPPER AT PAD #%d",
                      snap.profile.unbankedCopper, snap.juice.nearbyPadId);
        if (drawButton("wb_bank_copper", Rectangle{ x, y, w, 36.0f },
                       bLabel, nullptr, true, false, COL_OLIVE_PCB)) {
            action.type = UIActionType::BANK_COPPER;
            action.intParam = snap.juice.nearbyPadId;
        }
    } else {
        Rectangle noteBox = { x, y, w, 34.0f };
        DrawRectangleRounded(noteBox, 0.14f, 4, COL_WARM_SLATE);
        DrawRectangleRoundedLinesEx(noteBox, 0.14f, 4, 1.0f, COL_WARM_BORDER);
        if (snap.profile.unbankedCopper > 0) {
            char msg[80];
            std::snprintf(msg, sizeof(msg),
                          "CARRYING +%d UNBANKED COPPER — LAND AT A DELIVERY PAD TO BANK",
                          snap.profile.unbankedCopper);
            drawMonoText(msg, noteBox.x + 12.0f, noteBox.y + 10.0f, 11.0f, COL_COPPER_OXIDE);
        } else {
            drawMonoText("COMPLETE ENCOUNTERS, STUNTS & GROUND SKIMS TO EARN COPPER",
                         noteBox.x + 12.0f, noteBox.y + 10.0f, 11.0f, COL_MUTED_SAND);
        }
    }
    y += 44.0f;

    // 5 Upgrade Rows
    struct UpgradeMeta {
        int index;
        const char* name;
        const char* desc;
        int level;
        Color accent;
    };
    const UpgradeMeta rows[5] = {
        { 0, "MOTOR KV",     "+Peak Thrust & +Top Speed per tier",           snap.profile.upgrades.motorKv,     COL_COPPER_OXIDE },
        { 1, "LIPO C-RATE",  "-Battery Drain & +Skim Capacitor Charge",      snap.profile.upgrades.lipoCRating, COL_SUN_GOLD },
        { 2, "PROP PITCH",   "+Agility & Roll/Pitch Rotational Snap",        snap.profile.upgrades.propPitch,   COL_BRASS_RIVET },
        { 3, "CARBON ARMOR", "-Collision Hull Loss & +EMP Intercept Radius", snap.profile.upgrades.carbonArmor, COL_TERRACOTTA },
        { 4, "LONG ANTENNA", "+RF Hack Radius/Speed & +Coastal Radar Range", snap.profile.upgrades.longAntenna, COL_OLIVE_PCB }
    };

    const float rowH = 64.0f;
    const float rowGap = 8.0f;

    for (int i = 0; i < 5; ++i) {
        const UpgradeMeta& u = rows[i];
        const int tier = std::clamp(u.level, 0, 5);
        Rectangle rr = { x, y, w, rowH };

        DrawRectangleRounded(rr, 0.08f, 4, COL_WARM_SLATE);
        DrawRectangleRoundedLinesEx(rr, 0.08f, 4, 1.15f, ColorAlpha(u.accent, 0.55f));
        DrawRectangleRec(Rectangle{ rr.x + 4.0f, rr.y + 8.0f, 4.0f, rr.height - 16.0f }, u.accent);

        // Name & Effect description
        const float tx = rr.x + 16.0f;
        drawDisplayText(u.name, tx, rr.y + 11.0f, 15.5f, COL_BLEACHED_SAND);
        drawMonoText(fitMonoText(u.desc, 10.5f, 276.0f).c_str(), tx, rr.y + 34.0f, 10.5f, COL_MUTED_SAND);

        // Tier Pips 0/5 .. 5/5
        const float pipX0 = rr.x + 306.0f;
        const float pipY = rr.y + 24.0f;
        const float pipW = 24.0f;
        const float pipH = 12.0f;
        const float pipGap = 5.0f;
        char tierBuf[16];
        std::snprintf(tierBuf, sizeof(tierBuf), "TIER %d/5", tier);
        drawMonoText(tierBuf, pipX0, rr.y + 9.0f, 10.5f, (tier >= 5) ? COL_OLIVE_PCB : COL_BLEACHED_SAND);

        for (int p = 0; p < 5; ++p) {
            Rectangle pr = { pipX0 + static_cast<float>(p) * (pipW + pipGap), pipY, pipW, pipH };
            const bool lit = (p < tier);
            DrawRectangleRounded(pr, 0.25f, 3, lit ? u.accent : Color{ 22, 19, 17, 230 });
            DrawRectangleRoundedLinesEx(pr, 0.25f, 3, 1.0f, lit ? COL_BLEACHED_SAND : COL_WARM_BORDER);
        }

        // Cost / Upgrade Button
        Rectangle btnRec = { rr.x + rr.width - 156.0f, rr.y + 12.0f, 144.0f, 40.0f };
        if (tier >= 5) {
            DrawRectangleRounded(btnRec, 0.14f, 4, ColorAlpha(COL_OLIVE_PCB, 0.20f));
            DrawRectangleRoundedLinesEx(btnRec, 0.14f, 4, 1.2f, COL_OLIVE_PCB);
            const char* maxTxt = "MAXED [5/5]";
            drawMonoText(maxTxt, btnRec.x + (btnRec.width - measureMono(maxTxt, 12.0f)) * 0.5f,
                         btnRec.y + 14.0f, 12.0f, COL_OLIVE_PCB);
        } else {
            const int cost = kUpgradeCosts[tier];
            const bool canAfford = (snap.profile.copperCredits >= cost);
            char bId[32], cLbl[32], cSub[32];
            std::snprintf(bId, sizeof(bId), "wb_buy_%d", u.index);
            if (canAfford) {
                std::snprintf(cLbl, sizeof(cLbl), "UPGRADE");
                std::snprintf(cSub, sizeof(cSub), "COST %d Cu", cost);
                if (drawButton(bId, btnRec, cLbl, cSub, true, false, u.accent)) {
                    action.type = UIActionType::BUY_UPGRADE;
                    action.intParam = u.index;
                    action.floatParam = static_cast<float>(cost);
                    action.strParam = u.name;
                }
            } else {
                DrawRectangleRounded(btnRec, 0.14f, 4, Color{ 24, 20, 18, 220 });
                DrawRectangleRoundedLinesEx(btnRec, 0.14f, 4, 1.0f, ColorAlpha(COL_TERRACOTTA, 0.5f));
                std::snprintf(cLbl, sizeof(cLbl), "NEED %d Cu", cost);
                drawMonoText(cLbl, btnRec.x + (btnRec.width - measureMono(cLbl, 11.5f)) * 0.5f,
                             btnRec.y + 14.0f, 11.5f, COL_TERRACOTTA);
            }
        }

        y += rowH + rowGap;
    }

    y += 4.0f;

    // Footer Close / Title buttons
    const float closeW = w * 0.65f - 4.0f;
    const float titleW = w - closeW - 8.0f;
    if (drawButton("wb_close", Rectangle{ x, y, closeW, 40.0f },
                   "CLOSE WORKBENCH", nullptr, true, false, COL_COPPER_OXIDE)) {
        action.type = UIActionType::CLOSE_WORKBENCH;
    }
    if (drawButton("wb_title", Rectangle{ x + closeW + 8.0f, y, titleW, 40.0f },
                   "TITLE MENU", nullptr, false, false, COL_BRASS_RIVET)) {
        action.type = UIActionType::BACK_TO_TITLE;
    }
}

// =========================================================
// Screen 4: PLAYING HUD (Diegetic Almeria Avionics)
// =========================================================
void UIEngine::drawPlayingHud(const GameHudSnapshot& snap, ControllerState& mutableCtrl, UIAction& action) {
    const float sw = static_cast<float>(GetScreenWidth());

    // 1. Edge Skim / Solar Overdrive Speedlines along margins
    drawEdgeSkimEffects(snap);

    // 2. Diegetic World-Space Encounter & Delivery Pad Pins
    drawWorldEncounterPins(snap);

    // 3. Clipped Mechanical Attitude Drum (behind avionics panels)
    drawAttitudeDrum(snap);

    // 4. Top-Center Compass Ribbon + Copper Target Pin
    drawCompassRibbon(snap, sw * 0.5f, 14.0f);

    // 5. Top-Left Analog Telemetry Dial + Battery / Hull / Armed Strip
    drawTelemetryCluster(snap, action);

    // 6. Top-Right Kinetic Loop Card (Score, Combo, Overdrive, Copper, Stunt Banner, Bench/Diag Pills)
    drawKineticLoopCard(snap, action);

    // 7. Bottom-Right Compact Coastal Radar (<= 136px diameter) + Key Legend
    drawCoastalRadarAndLegend(snap);

    // 8. Fold-Away [T] Diagnostics & RAGE Engine Tuner Drawer (left margin below telemetry dial)
    if (tunerSlide_ > 0.01f) {
        drawTunerDrawer(snap, mutableCtrl, action);
    }
}

void UIEngine::drawEdgeSkimEffects(const GameHudSnapshot& snap) const {
    const bool activeSkim = snap.juice.isSkimming || snap.juice.isRazorSkim;
    const bool overdrive = (snap.juice.overdriveTimer > 0.0f);
    if (!activeSkim && !overdrive) return;

    const float sw = static_cast<float>(GetScreenWidth());
    const float sh = static_cast<float>(GetScreenHeight());

    Color streakCol = COL_COPPER_OXIDE;
    float intensity = 0.38f;
    if (overdrive) {
        streakCol = COL_SUN_GOLD;
        intensity = 0.62f;
    } else if (snap.juice.isRazorSkim) {
        streakCol = COL_TERRACOTTA;
        intensity = 0.56f;
    }

    // Warm edge glow strips
    DrawRectangleGradientH(0, 0, 42, static_cast<int>(sh),
                           ColorAlpha(streakCol, intensity * 0.28f), Color{ 0, 0, 0, 0 });
    DrawRectangleGradientH(static_cast<int>(sw - 42), 0, 42, static_cast<int>(sh),
                           Color{ 0, 0, 0, 0 }, ColorAlpha(streakCol, intensity * 0.28f));

    // Animated speedlines rushing along margins
    const int lineCount = overdrive ? 14 : 9;
    const float speedScale = overdrive ? 9.5f : (snap.juice.isRazorSkim ? 7.5f : 5.5f);
    for (int i = 0; i < lineCount; ++i) {
        const float phase = std::fmod(timeSec_ * speedScale + static_cast<float>(i) * 0.37f, 1.0f);
        const float yFrac = (static_cast<float>(i) + 0.5f) / static_cast<float>(lineCount);
        const float yPos = 60.0f + yFrac * (sh - 120.0f);
        const float len = 26.0f + 42.0f * phase;
        const float alpha = intensity * (1.0f - std::fabs(phase - 0.5f) * 1.6f);
        if (alpha <= 0.04f) continue;

        const float yTilt = (yPos - sh * 0.5f) * 0.04f;
        // Left margin streak
        DrawLineEx(Vector2{ 4.0f + phase * 18.0f, yPos },
                   Vector2{ 4.0f + phase * 18.0f + len, yPos + yTilt },
                   1.6f, ColorAlpha(streakCol, alpha));
        // Right margin streak
        DrawLineEx(Vector2{ sw - 4.0f - phase * 18.0f, yPos },
                   Vector2{ sw - 4.0f - phase * 18.0f - len, yPos + yTilt },
                   1.6f, ColorAlpha(streakCol, alpha));
    }
}

void UIEngine::drawWorldEncounterPins(const GameHudSnapshot& snap) const {
    if (snap.activeEncounters.empty() || snap.activeCamera.fovy <= 1.0f) return;

    const float sw = static_cast<float>(GetScreenWidth());
    const float sh = static_cast<float>(GetScreenHeight());

    const Vector3 camPos = snap.activeCamera.position;
    Vector3 camFwd = Vector3Subtract(snap.activeCamera.target, camPos);
    if (Vector3LengthSqr(camFwd) < 1e-5f) return;
    camFwd = Vector3Normalize(camFwd);

    Vector3 camUpHint = (Vector3LengthSqr(snap.activeCamera.up) > 1e-5f)
        ? Vector3Normalize(snap.activeCamera.up)
        : Vector3{ 0.0f, 1.0f, 0.0f };
    Vector3 camRight = Vector3CrossProduct(camFwd, camUpHint);
    if (Vector3LengthSqr(camRight) < 1e-5f) {
        camRight = Vector3{ 1.0f, 0.0f, 0.0f };
    } else {
        camRight = Vector3Normalize(camRight);
    }
    const Vector3 camUp = Vector3CrossProduct(camRight, camFwd);

    for (const WorldEncounter& enc : snap.activeEncounters) {
        if (!enc.active || enc.completed) continue;

        const Vector3 toEnc = Vector3Subtract(enc.position, camPos);
        const float distM = Vector3Length(toEnc);
        const float forwardDot = Vector3DotProduct(toEnc, camFwd);

        const Color col = encounterAccent(enc.kind);
        const char* tag = encounterShortTag(enc.kind);

        bool onScreen = false;
        Vector2 screenPt = { 0.0f, 0.0f };
        if (forwardDot > 0.35f) {
            screenPt = GetWorldToScreen(enc.position, snap.activeCamera);
            if (screenPt.x >= 56.0f && screenPt.x <= sw - 56.0f &&
                screenPt.y >= 62.0f && screenPt.y <= sh - 62.0f) {
                onScreen = true;
            }
        }

        if (onScreen) {
            // Diegetic diamond reticle on world position
            const float r = (enc.kind == EncounterKind::CARGO_DELIVER_PAD) ? 14.0f : 11.0f;
            DrawPolyLinesEx(screenPt, 4, r, 0.0f, 1.8f, col);
            DrawCircleV(screenPt, 2.5f, col);

            // Radial progress ring for RF Relay Hack or Recon Scan
            if ((enc.kind == EncounterKind::RF_RELAY_HACK || enc.kind == EncounterKind::RECON_SCAN) &&
                enc.progress > 0.005f) {
                const float prog = clampf(enc.progress, 0.0f, 1.0f);
                DrawRing(screenPt, r + 4.0f, r + 8.0f, -90.0f, -90.0f + 360.0f * prog, 28, COL_SUN_GOLD);
                char pctBuf[16];
                std::snprintf(pctBuf, sizeof(pctBuf), "%.0f%%", prog * 100.0f);
                drawMonoText(pctBuf, screenPt.x + r + 11.0f, screenPt.y - 6.0f, 11.0f, COL_SUN_GOLD);
            }

            // Green Workbench / Delivery badge for CARGO_DELIVER_PAD
            if (enc.kind == EncounterKind::CARGO_DELIVER_PAD) {
                const char* padLbl = snap.juice.carryingCargo ? "DELIVER CARGO" : "WORKBENCH PAD";
                const float pw = measureMono(padLbl, 10.5f) + 14.0f;
                drawBadge(screenPt.x - pw * 0.5f, screenPt.y - r - 24.0f, padLbl, COL_OLIVE_PCB, 10.5f);
            } else {
                const char* fullLbl = encounterFullLabel(enc.kind, snap.juice.carryingCargo);
                const float lw = measureMono(fullLbl, 10.0f);
                drawMonoText(fullLbl, screenPt.x - lw * 0.5f, screenPt.y - r - 15.0f, 10.0f, col);
            }

            char distBuf[24];
            std::snprintf(distBuf, sizeof(distBuf), "%.0fm", distM);
            drawMonoText(distBuf, screenPt.x - measureMono(distBuf, 10.0f) * 0.5f,
                         screenPt.y + r + 4.0f, 10.0f, COL_BLEACHED_SAND);
        } else {
            // Edge-clamped directional chevron arrow
            float dx = 0.0f;
            float dy = 0.0f;
            if (forwardDot > 0.35f) {
                dx = screenPt.x - sw * 0.5f;
                dy = screenPt.y - sh * 0.5f;
            } else {
                dx = Vector3DotProduct(toEnc, camRight);
                dy = -Vector3DotProduct(toEnc, camUp);
            }
            const float len = std::sqrt(dx * dx + dy * dy);
            if (len < 1e-4f) {
                dx = 0.0f;
                dy = 1.0f;
            } else {
                dx /= len;
                dy /= len;
            }

            const float padX = 36.0f;
            const float padY = 64.0f;
            const float halfW = sw * 0.5f - padX;
            const float halfH = sh * 0.5f - padY;
            const float tx = (std::fabs(dx) > 1e-4f) ? (halfW / std::fabs(dx)) : 1e6f;
            const float ty = (std::fabs(dy) > 1e-4f) ? (halfH / std::fabs(dy)) : 1e6f;
            const float tEdge = std::min(tx, ty);
            const Vector2 edgePos = { sw * 0.5f + dx * tEdge, sh * 0.5f + dy * tEdge };

            const Vector2 tip  = { edgePos.x + dx * 8.0f, edgePos.y + dy * 8.0f };
            const Vector2 perp = { -dy * 6.0f, dx * 6.0f };
            const Vector2 b1   = { edgePos.x - dx * 6.0f + perp.x, edgePos.y - dy * 6.0f + perp.y };
            const Vector2 b2   = { edgePos.x - dx * 6.0f - perp.x, edgePos.y - dy * 6.0f - perp.y };
            drawTriangleCCW(tip, b1, b2, col);

            char edgeLbl[24];
            std::snprintf(edgeLbl, sizeof(edgeLbl), "%s %.0fm", tag, distM);
            const float ew = measureMono(edgeLbl, 10.0f);
            const float txPos = clampf(edgePos.x - ew * 0.5f - dx * 16.0f, 12.0f, sw - ew - 12.0f);
            const float tyPos = clampf(edgePos.y - 5.5f - dy * 14.0f, 54.0f, sh - 24.0f);
            drawMonoText(edgeLbl, txPos, tyPos, 10.0f, col);
        }
    }
}

void UIEngine::drawAttitudeDrum(const GameHudSnapshot& snap) const {
    const float sw = static_cast<float>(GetScreenWidth());
    const float sh = static_cast<float>(GetScreenHeight());
    const float cx = sw * 0.5f;
    const float cy = sh * 0.5f;

    const bool fullFpv = (snap.camMode == CameraViewMode::FPV_COCKPIT);
    const float pitchDeg = snap.telemetry.pitchDeg;
    const float rollRad = snap.telemetry.rollDeg * DEG2RAD;
    const float cosR = std::cos(rollRad);
    const float sinR = std::sin(rollRad);

    auto rotatePt = [cx, cy, cosR, sinR](float lx, float ly) -> Vector2 {
        return Vector2{ cx + lx * cosR - ly * sinR, cy + lx * sinR + ly * cosR };
    };

    const float pxPerDeg = fullFpv ? 3.2f : 2.3f;
    const float pitchShift = pitchDeg * pxPerDeg;

    const float apertureW = fullFpv ? 320.0f : 210.0f;
    const float apertureH = fullFpv ? 240.0f : 160.0f;
    const int sx = static_cast<int>(std::round(cx - apertureW * 0.5f));
    const int sy = static_cast<int>(std::round(cy - apertureH * 0.5f));
    const int iw = static_cast<int>(std::round(apertureW));
    const int ih = static_cast<int>(std::round(apertureH));

    if (iw > 1 && ih > 1) {
        BeginScissorMode(sx, sy, iw, ih);

        const Color horizonCol = fullFpv ? ColorAlpha(COL_COPPER_OXIDE, 0.90f)
                                         : ColorAlpha(COL_BLEACHED_SAND, 0.45f);
        const Color rungCol = fullFpv ? ColorAlpha(COL_BLEACHED_SAND, 0.78f)
                                      : ColorAlpha(COL_MUTED_SAND, 0.34f);

        const float hSpan = fullFpv ? 112.0f : 66.0f;
        const float gap = 22.0f;
        DrawLineEx(rotatePt(-hSpan, pitchShift), rotatePt(-gap, pitchShift), fullFpv ? 1.8f : 1.2f, horizonCol);
        DrawLineEx(rotatePt(gap, pitchShift), rotatePt(hSpan, pitchShift), fullFpv ? 1.8f : 1.2f, horizonCol);

        const int stepDeg = fullFpv ? 10 : 15;
        const int maxDeg = fullFpv ? 30 : 15;
        for (int p = -maxDeg; p <= maxDeg; p += stepDeg) {
            if (p == 0) continue;
            const float ly = pitchShift - static_cast<float>(p) * pxPerDeg;
            const float halfW = fullFpv ? 52.0f : 30.0f;
            const float tickDir = (p > 0) ? 7.0f : -7.0f;

            if (p > 0) {
                DrawLineEx(rotatePt(-halfW, ly), rotatePt(-gap, ly), 1.3f, rungCol);
                DrawLineEx(rotatePt(gap, ly), rotatePt(halfW, ly), 1.3f, rungCol);
            } else {
                DrawLineDashed(rotatePt(-halfW, ly), rotatePt(-gap, ly), 6, 4, rungCol);
                DrawLineDashed(rotatePt(gap, ly), rotatePt(halfW, ly), 6, 4, rungCol);
            }

            DrawLineEx(rotatePt(-halfW, ly), rotatePt(-halfW, ly + tickDir), 1.3f, rungCol);
            DrawLineEx(rotatePt(halfW, ly), rotatePt(halfW, ly + tickDir), 1.3f, rungCol);

            if (fullFpv) {
                char pBuf[8];
                std::snprintf(pBuf, sizeof(pBuf), "%+d", p);
                Vector2 lblL = rotatePt(-halfW - 26.0f, ly - 5.0f);
                Vector2 lblR = rotatePt(halfW + 6.0f, ly - 5.0f);
                drawMonoText(pBuf, lblL.x, lblL.y, 10.0f, rungCol);
                drawMonoText(pBuf, lblR.x, lblR.y, 10.0f, rungCol);
            }
        }

        EndScissorMode();
    }

    // Bank angle arc & chevrons
    const float bankRadius = fullFpv ? 116.0f : 80.0f;
    const float arcAlpha = fullFpv ? 0.78f : 0.38f;
    for (int deg = -45; deg <= 45; deg += 15) {
        const float a = (-90.0f + static_cast<float>(deg)) * DEG2RAD;
        const float rIn = (deg == 0 || std::abs(deg) == 30) ? (bankRadius - 7.0f) : (bankRadius - 4.0f);
        DrawLineEx(
            Vector2{ cx + std::cos(a) * rIn, cy + std::sin(a) * rIn },
            Vector2{ cx + std::cos(a) * bankRadius, cy + std::sin(a) * bankRadius },
            (deg == 0) ? 1.8f : 1.1f,
            ColorAlpha(COL_BRASS_RIVET, arcAlpha)
        );
    }

    const float ptrAng = -90.0f * DEG2RAD + rollRad;
    Vector2 tip = { cx + std::cos(ptrAng) * (bankRadius - 9.0f), cy + std::sin(ptrAng) * (bankRadius - 9.0f) };
    Vector2 b1  = { cx + std::cos(ptrAng - 0.055f) * (bankRadius - 17.0f), cy + std::sin(ptrAng - 0.055f) * (bankRadius - 17.0f) };
    Vector2 b2  = { cx + std::cos(ptrAng + 0.055f) * (bankRadius - 17.0f), cy + std::sin(ptrAng + 0.055f) * (bankRadius - 17.0f) };
    drawTriangleCCW(tip, b1, b2, COL_SUN_GOLD);

    // Center fixed airframe chevron reticle
    const Color retCol = fullFpv ? COL_SUN_GOLD : ColorAlpha(COL_BLEACHED_SAND, 0.78f);
    DrawLineEx(Vector2{ cx - 16.0f, cy }, Vector2{ cx - 6.0f, cy }, 1.8f, retCol);
    DrawLineEx(Vector2{ cx - 6.0f, cy }, Vector2{ cx, cy + 5.0f }, 1.8f, retCol);
    DrawLineEx(Vector2{ cx, cy + 5.0f }, Vector2{ cx + 6.0f, cy }, 1.8f, retCol);
    DrawLineEx(Vector2{ cx + 6.0f, cy }, Vector2{ cx + 16.0f, cy }, 1.8f, retCol);
    DrawCircleV(Vector2{ cx, cy }, 2.0f, retCol);

    if (fullFpv) {
        const float tapeXLeft = cx - 188.0f;
        const float tapeXRight = cx + 140.0f;
        const float tapeTop = cy - 66.0f;
        const float tapeH = 132.0f;

        auto drawVerticalTapeTicks = [this, cy](Rectangle box, float val, float stepVal, float pxPerUnit, bool leftSide) {
            const int sxTape = static_cast<int>(std::round(box.x + 2.0f));
            const int syTape = static_cast<int>(std::round(box.y + 2.0f));
            const int swTape = static_cast<int>(std::round(box.width - 4.0f));
            const int shTape = static_cast<int>(std::round(box.height - 4.0f));
            if (swTape <= 1 || shTape <= 1) return;
            BeginScissorMode(sxTape, syTape, swTape, shTape);
            const float centerUnit = std::floor(val / stepVal) * stepVal;
            for (int k = -8; k <= 8; ++k) {
                const float u = centerUnit + static_cast<float>(k) * stepVal;
                if (u < 0.0f) continue;
                const float ty = cy - (u - val) * pxPerUnit;
                if (ty < box.y - 8.0f || ty > box.y + box.height + 8.0f) continue;
                const bool major = (static_cast<int>(std::round(u / stepVal)) % 2 == 0);
                const float len = major ? 11.0f : 6.0f;
                const float x0 = leftSide ? (box.x + box.width - len) : box.x;
                const float x1 = leftSide ? (box.x + box.width) : (box.x + len);
                DrawLineEx(Vector2{ x0, ty }, Vector2{ x1, ty }, 1.0f,
                           ColorAlpha(COL_BRASS_RIVET, major ? 0.72f : 0.40f));
                if (major) {
                    char tBuf[12];
                    std::snprintf(tBuf, sizeof(tBuf), "%.0f", u);
                    const float lx = leftSide ? (box.x + 4.0f) : (box.x + 14.0f);
                    drawMonoText(tBuf, lx, ty - 5.0f, 10.0f, ColorAlpha(COL_MUTED_SAND, 0.78f));
                }
            }
            EndScissorMode();
        };

        Rectangle spdBox = { tapeXLeft, tapeTop, 48.0f, tapeH };
        DrawRectangleRounded(spdBox, 0.12f, 4, Color{ 23, 20, 18, 175 });
        drawVerticalTapeTicks(spdBox, snap.telemetry.speedMps, 2.0f, 10.0f, true);
        DrawRectangleRoundedLinesEx(spdBox, 0.12f, 4, 1.0f, ColorAlpha(COL_BRASS_RIVET, 0.55f));
        drawMonoText("SPD", spdBox.x + 12.0f, spdBox.y - 14.0f, 10.0f, COL_COPPER_OXIDE);
        char spdRead[16];
        std::snprintf(spdRead, sizeof(spdRead), "%.1f", snap.telemetry.speedMps);
        Rectangle spdCur = { spdBox.x - 4.0f, cy - 11.0f, 56.0f, 22.0f };
        DrawRectangleRec(spdCur, COL_ESPRESSO_MODAL);
        DrawRectangleLinesEx(spdCur, 1.2f, COL_SUN_GOLD);
        drawMonoText(spdRead, spdCur.x + 8.0f, spdCur.y + 4.5f, 12.0f, COL_BLEACHED_SAND);

        Rectangle altBox = { tapeXRight, tapeTop, 48.0f, tapeH };
        DrawRectangleRounded(altBox, 0.12f, 4, Color{ 23, 20, 18, 175 });
        drawVerticalTapeTicks(altBox, snap.juice.aglMeters, 1.0f, 12.0f, false);
        DrawRectangleRoundedLinesEx(altBox, 0.12f, 4, 1.0f, ColorAlpha(COL_BRASS_RIVET, 0.55f));
        drawMonoText("AGL", altBox.x + 12.0f, altBox.y - 14.0f, 10.0f, COL_COPPER_OXIDE);
        char altRead[16];
        std::snprintf(altRead, sizeof(altRead), "%.1f", snap.juice.aglMeters);
        Rectangle altCur = { altBox.x - 4.0f, cy - 11.0f, 56.0f, 22.0f };
        DrawRectangleRec(altCur, COL_ESPRESSO_MODAL);
        DrawRectangleLinesEx(altCur, 1.2f, COL_COPPER_OXIDE);
        drawMonoText(altRead, altCur.x + 8.0f, altCur.y + 4.5f, 12.0f, COL_BLEACHED_SAND);

        char osdFoot[64];
        std::snprintf(osdFoot, sizeof(osdFoot), "FPV DRUM  |  %.2fG  |  P %+.0f  R %+.0f",
                      snap.player.gForce, snap.telemetry.pitchDeg, snap.telemetry.rollDeg);
        drawMonoText(osdFoot, cx - measureMono(osdFoot, 10.5f) * 0.5f, cy + 124.0f, 10.5f,
                     ColorAlpha(COL_BLEACHED_SAND, 0.85f));
    } else {
        char spdBuf[24], altBuf[24];
        std::snprintf(spdBuf, sizeof(spdBuf), "%.1f m/s", snap.telemetry.speedMps);
        std::snprintf(altBuf, sizeof(altBuf), "%.1f m AGL", snap.juice.aglMeters);
        drawMonoText(spdBuf, cx - 114.0f - measureMono(spdBuf, 11.0f), cy - 5.0f, 11.0f,
                     ColorAlpha(COL_BLEACHED_SAND, 0.82f));
        drawMonoText(altBuf, cx + 114.0f, cy - 5.0f, 11.0f, ColorAlpha(COL_BLEACHED_SAND, 0.82f));
    }

    // Ground-skim / Razor-skim warning bar OR Safe / Battery warning
    if (snap.juice.isRazorSkim || snap.juice.isSkimming) {
        const bool razor = snap.juice.isRazorSkim;
        const Color skimCol = razor ? COL_TERRACOTTA : COL_SUN_GOLD;
        char skimBuf[64];
        std::snprintf(skimBuf, sizeof(skimBuf),
                      razor ? "RAZOR SKIM // %.1fm AGL  +CHARGE" : "GROUND SKIM // %.1fm AGL  +CAP",
                      snap.juice.aglMeters);
        const float swBar = measureMono(skimBuf, 11.5f) + 26.0f;
        Rectangle barRec = { cx - swBar * 0.5f, cy + 84.0f, swBar, 24.0f };
        DrawRectangleRounded(barRec, 0.16f, 4, ColorAlpha(COL_ESPRESSO_MODAL, 0.90f));
        DrawRectangleRoundedLinesEx(barRec, 0.16f, 4, 1.3f, skimCol);
        drawMonoText(skimBuf, barRec.x + 13.0f, barRec.y + 5.5f, 11.5f, skimCol);
    } else if (!snap.player.armed) {
        const char* warn = "MOTORS SAFE // PRESS SPACE TO LAUNCH";
        const float ww = measureMono(warn, 11.5f);
        Rectangle wr = { cx - ww * 0.5f - 12.0f, cy + 84.0f, ww + 24.0f, 24.0f };
        DrawRectangleRounded(wr, 0.16f, 4, ColorAlpha(COL_ESPRESSO_MODAL, 0.90f));
        DrawRectangleRoundedLinesEx(wr, 0.16f, 4, 1.2f, COL_SUN_GOLD);
        drawMonoText(warn, wr.x + 12.0f, wr.y + 5.5f, 11.5f, COL_SUN_GOLD);
    } else if (snap.player.batteryPct < 18.0f) {
        const float blink = 0.5f + 0.5f * std::sin(timeSec_ * 10.0f);
        if (blink > 0.35f) {
            const char* warn = "! LOW CELL VOLTAGE !";
            drawMonoText(warn, cx - measureMono(warn, 12.5f) * 0.5f, cy + 86.0f, 12.5f, COL_TERRACOTTA);
        }
    }
}

void UIEngine::drawCompassRibbon(const GameHudSnapshot& snap, float centerX, float topY) const {
    const float tapeW = 334.0f;
    const float tapeH = 34.0f;
    Rectangle tapeRec = { centerX - tapeW * 0.5f, topY, tapeW, tapeH };

    drawAvionicsPanel(tapeRec, COL_ESPRESSO_VOID, COL_WARM_BORDER, false);

    const float headingDeg = wrapAngle360(-snap.telemetry.yawDeg);
    const float pxPerDeg = 2.65f;

    const int sx = static_cast<int>(std::round(tapeRec.x + 4.0f));
    const int sy = static_cast<int>(std::round(tapeRec.y + 2.0f));
    const int sw = static_cast<int>(std::round(tapeRec.width - 8.0f));
    const int sh = static_cast<int>(std::round(tapeRec.height - 4.0f));

    if (sw > 1 && sh > 1) {
        BeginScissorMode(sx, sy, sw, sh);

        for (int deg = -180; deg <= 540; deg += 15) {
            const float diff = wrapAngle180(static_cast<float>(deg) - headingDeg);
            const float tx = centerX + diff * pxPerDeg;
            if (tx < tapeRec.x - 20.0f || tx > tapeRec.x + tapeRec.width + 20.0f) continue;

            const int normDeg = ((deg % 360) + 360) % 360;
            const bool isCardinal = (normDeg % 90 == 0);
            const bool isInter = (normDeg % 45 == 0);
            const float tickH = isCardinal ? 8.0f : (isInter ? 6.0f : 4.0f);

            DrawLineEx(Vector2{ tx, tapeRec.y + tapeRec.height - tickH - 1.0f },
                       Vector2{ tx, tapeRec.y + tapeRec.height - 2.0f },
                       isCardinal ? 1.5f : 1.0f,
                       isCardinal ? COL_COPPER_OXIDE : ColorAlpha(COL_MUTED_SAND, 0.7f));

            const char* lbl = nullptr;
            char numBuf[8];
            if (normDeg == 0) lbl = "N";
            else if (normDeg == 45) lbl = "NE";
            else if (normDeg == 90) lbl = "E";
            else if (normDeg == 135) lbl = "SE";
            else if (normDeg == 180) lbl = "S";
            else if (normDeg == 225) lbl = "SW";
            else if (normDeg == 270) lbl = "W";
            else if (normDeg == 315) lbl = "NW";
            else if (normDeg % 30 == 0) {
                std::snprintf(numBuf, sizeof(numBuf), "%d", normDeg);
                lbl = numBuf;
            }
            if (lbl) {
                const float lw = measureMono(lbl, 10.5f);
                drawMonoText(lbl, tx - lw * 0.5f, tapeRec.y + 4.5f, 10.5f,
                             isCardinal ? COL_SUN_GOLD : COL_MUTED_SAND);
            }
        }

        // Copper pin pointing toward activeGatePos OR nearest active WorldEncounter
        bool hasPin = snap.hasActiveGate;
        Vector3 pinTarget = snap.activeGatePos;
        if (!hasPin && !snap.activeEncounters.empty()) {
            float bestDistSq = 1e12f;
            for (const WorldEncounter& enc : snap.activeEncounters) {
                if (!enc.active || enc.completed) continue;
                const float dSq = Vector3DistanceSqr(snap.player.position, enc.position);
                if (dSq < bestDistSq) {
                    bestDistSq = dSq;
                    pinTarget = enc.position;
                    hasPin = true;
                }
            }
        }
        if (hasPin) {
            const float dx = pinTarget.x - snap.player.position.x;
            const float dz = pinTarget.z - snap.player.position.z;
            const float yawRad = snap.player.yaw;
            const float fwdX = -std::sin(yawRad);
            const float fwdZ = -std::cos(yawRad);
            const float rightX = std::cos(yawRad);
            const float rightZ = -std::sin(yawRad);
            const float localFwd = dx * fwdX + dz * fwdZ;
            const float localRight = dx * rightX + dz * rightZ;
            const float relDeg = std::atan2(localRight, localFwd) * RAD2DEG;
            const float gx = clampf(centerX + relDeg * pxPerDeg, tapeRec.x + 10.0f, tapeRec.x + tapeRec.width - 10.0f);
            const float gy = tapeRec.y + tapeRec.height - 5.0f;
            drawTriangleCCW(Vector2{ gx, gy - 7.0f }, Vector2{ gx - 4.5f, gy }, Vector2{ gx + 4.5f, gy }, COL_COPPER_OXIDE);
        }

        EndScissorMode();
    }

    // Center heading box
    char hdgBuf[16];
    std::snprintf(hdgBuf, sizeof(hdgBuf), "%03.0f", headingDeg);
    Rectangle box = { centerX - 22.0f, tapeRec.y + 4.0f, 44.0f, 18.0f };
    DrawRectangleRec(box, COL_ESPRESSO_MODAL);
    DrawRectangleLinesEx(box, 1.1f, COL_BRASS_RIVET);
    drawMonoText(hdgBuf, centerX - measureMono(hdgBuf, 11.5f) * 0.5f, box.y + 3.0f, 11.5f, COL_BLEACHED_SAND);

    // Center caret
    drawTriangleCCW(
        Vector2{ centerX, tapeRec.y + tapeRec.height - 2.0f },
        Vector2{ centerX - 4.0f, tapeRec.y + tapeRec.height + 5.0f },
        Vector2{ centerX + 4.0f, tapeRec.y + tapeRec.height + 5.0f },
        COL_COPPER_OXIDE
    );

    // Animated Status Banner beneath Compass Ribbon
    if (bannerAlpha_ > 0.02f && !snap.statusBanner.empty()) {
        const float bw = std::min(460.0f, std::max(260.0f, measureMono(snap.statusBanner.c_str(), 13.0f) + 46.0f));
        const float slideY = (1.0f - bannerAlpha_) * -8.0f;
        Rectangle bRec = { centerX - bw * 0.5f, tapeRec.y + tapeRec.height + 10.0f + slideY, bw, 30.0f };
        DrawRectangleRounded(bRec, 0.14f, 4, ColorAlpha(COL_ESPRESSO_MODAL, bannerAlpha_));
        DrawRectangleRoundedLinesEx(bRec, 0.14f, 4, 1.3f, ColorAlpha(COL_COPPER_OXIDE, bannerAlpha_));
        const std::string msg = fitMonoText(snap.statusBanner, 12.5f, bw - 22.0f);
        drawMonoText(msg.c_str(), bRec.x + (bRec.width - measureMono(msg.c_str(), 12.5f)) * 0.5f,
                     bRec.y + 8.0f, 12.5f, ColorAlpha(COL_BLEACHED_SAND, bannerAlpha_));
    }
}

void UIEngine::drawTelemetryCluster(const GameHudSnapshot& snap, UIAction& action) {
    Rectangle card = { 16.0f, 14.0f, 344.0f, 156.0f };
    drawAvionicsPanel(card, COL_ESPRESSO_VOID, COL_WARM_BORDER, true);

    // Left Side: Analog Speed + Boost Capacitor Dial
    const float dialR = 49.0f;
    const Vector2 dialCenter = { card.x + 62.0f, card.y + card.height * 0.5f - 2.0f };
    char spdBuf[16];
    std::snprintf(spdBuf, sizeof(spdBuf), "%.1f", snap.telemetry.speedMps);
    drawAnalogDial(dialCenter, dialR, snap.telemetry.speedMps / 28.0f,
                   snap.juice.boostCapacitorPct / 100.0f, spdBuf, "m/s", COL_COPPER_OXIDE);

    // Label beneath dial
    char capBuf[24];
    std::snprintf(capBuf, sizeof(capBuf), "CAP %.0f%%", clampf(snap.juice.boostCapacitorPct, 0.0f, 100.0f));
    drawMonoText(capBuf, dialCenter.x - measureMono(capBuf, 10.0f) * 0.5f,
                 dialCenter.y + dialR + 6.0f, 10.0f, COL_SUN_GOLD);

    // Right Side: Status Strip (Mode, Armed, AGL, Battery, Hull, Link, Quick Pills)
    const float rx = card.x + 124.0f;
    const float rw = card.x + card.width - rx - 12.0f;
    float ry = card.y + 11.0f;

    // Row 1: Flight Mode pill + Armed/Safe + AGL height
    const FlightMode fm = snap.player.mode;
    if (drawButton("hud_flight_mode", Rectangle{ rx, ry, 84.0f, 22.0f },
                   flightModeLabel(fm), nullptr, false, true, flightModeColor(fm))) {
        FlightMode nextFm = FlightMode::STABILIZE_HOVER;
        if (fm == FlightMode::STABILIZE_HOVER) nextFm = FlightMode::SPORT_ANGLE;
        else if (fm == FlightMode::SPORT_ANGLE) nextFm = FlightMode::ACRO_RATE;
        action.type = UIActionType::SET_FLIGHT_MODE;
        action.intParam = static_cast<int>(nextFm);
    }

    drawBadge(rx + 89.0f, ry + 1.0f, snap.player.armed ? "ARM" : "SAFE",
              snap.player.armed ? COL_OLIVE_PCB : COL_SUN_GOLD, 10.0f);

    char aglBuf[20];
    std::snprintf(aglBuf, sizeof(aglBuf), "AGL %.1fm", snap.juice.aglMeters);
    drawMonoText(aglBuf, rx + rw - measureMono(aglBuf, 10.5f), ry + 4.0f, 10.5f, COL_BLEACHED_SAND);
    ry += 28.0f;

    // Row 2: Battery bar (Olive -> Sun Gold -> Terracotta)
    const float batt = clampf(snap.player.batteryPct, 0.0f, 100.0f);
    Color battCol = COL_OLIVE_PCB;
    if (batt < 18.0f) battCol = COL_TERRACOTTA;
    else if (batt < 38.0f) battCol = COL_SUN_GOLD;

    drawMonoText("BATT", rx, ry, 10.5f, COL_MUTED_SAND);
    char battBuf[16];
    std::snprintf(battBuf, sizeof(battBuf), "%.0f%%", batt);
    drawMonoText(battBuf, rx + rw - measureMono(battBuf, 10.5f), ry, 10.5f, battCol);
    drawProgressBar(Rectangle{ rx, ry + 13.0f, rw, 8.0f }, batt / 100.0f, battCol, COL_WARM_SLATE, 12);
    ry += 26.0f;

    // Row 3: Hull bar
    const float hull = clampf(snap.player.hullPct, 0.0f, 100.0f);
    Color hullCol = (hull > 55.0f) ? COL_BRASS_RIVET : ((hull > 25.0f) ? COL_COPPER_OXIDE : COL_TERRACOTTA);
    drawMonoText("HULL", rx, ry, 10.5f, COL_MUTED_SAND);
    char hullBuf[16];
    std::snprintf(hullBuf, sizeof(hullBuf), "%.0f%%", hull);
    drawMonoText(hullBuf, rx + rw - measureMono(hullBuf, 10.5f), ry, 10.5f, hullCol);
    drawProgressBar(Rectangle{ rx, ry + 13.0f, rw, 8.0f }, hull / 100.0f, hullCol, COL_WARM_SLATE, 12);
    ry += 25.0f;

    // Row 4: Link / RSSI / Wind
    char linkLine[48];
    std::snprintf(linkLine, sizeof(linkLine), "LNK %.0f%% | %.0fdBm | WND %.1f",
                  clampf(snap.telemetry.linkQualityPct, 0.0f, 100.0f),
                  snap.telemetry.rssiDbm, snap.windSpeedMps);
    drawMonoText(fitMonoText(linkLine, 10.0f, rw).c_str(), rx, ry, 10.0f, COL_MUTED_SAND);
    ry += 17.0f;

    // Row 5: Quick interactive utility pills ([C] CAM, [L] SPOT, [M] SFX)
    const float qGap = 5.0f;
    const float qW = (rw - qGap * 2.0f) / 3.0f;
    const float qH = 22.0f;

    char camLbl[16];
    std::snprintf(camLbl, sizeof(camLbl), "C:%s", cameraModeLabel(snap.camMode));
    if (drawButton("hud_btn_cam", Rectangle{ rx, ry, qW, qH }, camLbl, nullptr, false, true, COL_COPPER_OXIDE)) {
        CameraViewMode nextCam = CameraViewMode::CHASE;
        if (snap.camMode == CameraViewMode::CHASE) nextCam = CameraViewMode::FPV_COCKPIT;
        else if (snap.camMode == CameraViewMode::FPV_COCKPIT) nextCam = CameraViewMode::FREE_ORBIT;
        action.type = UIActionType::SET_CAMERA_MODE;
        action.intParam = static_cast<int>(nextCam);
    }
    if (drawButton("hud_btn_spot", Rectangle{ rx + (qW + qGap), ry, qW, qH },
                   snap.player.spotlightOn ? "L:ON" : "L:OFF", nullptr,
                   false, snap.player.spotlightOn, COL_SUN_GOLD)) {
        action.type = UIActionType::TOGGLE_SPOTLIGHT;
    }
    if (drawButton("hud_btn_mute", Rectangle{ rx + (qW + qGap) * 2.0f, ry, qW, qH },
                   snap.muted ? "M:MUTE" : "M:SFX", nullptr,
                   false, !snap.muted, snap.muted ? COL_TERRACOTTA : COL_OLIVE_PCB)) {
        action.type = UIActionType::TOGGLE_MUTE;
    }
}

void UIEngine::drawKineticLoopCard(const GameHudSnapshot& snap, UIAction& action) {
    const float sw = static_cast<float>(GetScreenWidth());
    const float cardW = 316.0f;
    const float cardH = 166.0f;
    Rectangle card = { sw - cardW - 16.0f, 14.0f, cardW, cardH };

    const bool inOverdrive = (snap.juice.overdriveTimer > 0.0f);
    const Color borderCol = inOverdrive ? COL_SUN_GOLD : COL_WARM_BORDER;
    drawAvionicsPanel(card, COL_ESPRESSO_VOID, borderCol, true);

    const float x = card.x + 14.0f;
    const float w = card.width - 28.0f;
    float y = card.y + 10.0f;

    // Row 1: Mode + Timer
    drawMonoText(gameModeLabel(snap.gameMode), x, y, 11.0f, COL_COPPER_OXIDE);
    const std::string tStr = formatTimer(snap.missionTimer);
    drawMonoText(tStr.c_str(), x + w - measureMono(tStr.c_str(), 14.0f), y - 1.0f, 14.0f, COL_BLEACHED_SAND);
    y += 18.0f;

    // Row 2: Score + Combo xN + Objective summary
    char scoreBuf[24];
    std::snprintf(scoreBuf, sizeof(scoreBuf), "%d", snap.score);
    drawDisplayText(scoreBuf, x, y - 2.0f, 20.0f, COL_BLEACHED_SAND);

    char comboBuf[16];
    std::snprintf(comboBuf, sizeof(comboBuf), "x%d", std::max(1, snap.combo));
    drawBadge(x + measureDisplay(scoreBuf, 20.0f) + 10.0f, y, comboBuf,
              (snap.combo > 1) ? COL_SUN_GOLD : COL_DUSTY_UMBER, 11.0f);

    char objBuf[40];
    switch (snap.gameMode) {
        case GameModeType::TIME_TRIAL:
            std::snprintf(objBuf, sizeof(objBuf), "G %d/%d | L%d/%d",
                          snap.gatesCleared, snap.totalGates, snap.currentLap, snap.totalLaps);
            break;
        case GameModeType::ORB_HUNT:
            std::snprintf(objBuf, sizeof(objBuf), "ORB %d/%d", snap.orbsCollected, snap.totalOrbs);
            break;
        case GameModeType::SWARM_INTERCEPT:
            std::snprintf(objBuf, sizeof(objBuf), "TAG %d/%d", snap.rivalsTagged, snap.totalRivals);
            break;
        case GameModeType::FREE_FLIGHT:
            std::snprintf(objBuf, sizeof(objBuf), "CLR %d | HI %d",
                          snap.profile.totalEncountersCleared, snap.highScore);
            break;
    }
    drawMonoText(objBuf, x + w - measureMono(objBuf, 11.0f), y + 4.0f, 11.0f, COL_MUTED_SAND);
    y += 24.0f;

    // Row 3: Solar Overdrive Fever Meter
    if (inOverdrive) {
        const float pulse = 0.65f + 0.35f * std::sin(timeSec_ * 11.0f);
        char odBuf[36];
        std::snprintf(odBuf, sizeof(odBuf), "SOLAR OVERDRIVE // %.1fs", snap.juice.overdriveTimer);
        drawMonoText(odBuf, x, y, 10.5f, ColorAlpha(COL_SUN_GOLD, pulse));
        drawProgressBar(Rectangle{ x, y + 13.0f, w, 9.0f },
                        clampf(snap.juice.overdriveTimer / 8.0f, 0.0f, 1.0f),
                        ColorAlpha(COL_SUN_GOLD, pulse), COL_WARM_SLATE, 14);
    } else {
        const float fever = clampf(snap.juice.feverPct, 0.0f, 100.0f);
        drawMonoText("SOLAR OVERDRIVE", x, y, 10.0f, COL_MUTED_SAND);
        char fvBuf[16];
        std::snprintf(fvBuf, sizeof(fvBuf), "%.0f%%", fever);
        drawMonoText(fvBuf, x + w - measureMono(fvBuf, 10.0f), y, 10.0f,
                     (fever > 75.0f) ? COL_SUN_GOLD : COL_COPPER_OXIDE);
        drawProgressBar(Rectangle{ x, y + 13.0f, w, 8.0f }, fever / 100.0f,
                        (fever > 75.0f) ? COL_SUN_GOLD : COL_COPPER_OXIDE, COL_WARM_SLATE, 14);
    }
    y += 26.0f;

    // Row 4: COPPER: banked (+unbanked) readout
    char cuBuf[48];
    if (snap.profile.unbankedCopper > 0) {
        std::snprintf(cuBuf, sizeof(cuBuf), "COPPER: %d (+%d)",
                      snap.profile.copperCredits, snap.profile.unbankedCopper);
    } else {
        std::snprintf(cuBuf, sizeof(cuBuf), "COPPER: %d Cu", snap.profile.copperCredits);
    }
    drawMonoText(cuBuf, x, y, 11.5f, COL_SUN_GOLD);

    if (snap.juice.carryingCargo) {
        drawBadge(x + w - 74.0f, y - 2.0f, "CARGO", COL_OLIVE_PCB, 10.0f);
    } else if (snap.juice.nearbyPadId >= 0) {
        drawBadge(x + w - 82.0f, y - 2.0f, "PAD READY", COL_OLIVE_PCB, 10.0f);
    }
    y += 20.0f;

    // Row 5: Live Stunt Label + Compact [U] BENCH and [T] DIAG clickable pills
    const float pillW = 76.0f;
    const float pillGap = 5.0f;
    const float stuntMaxW = w - (pillW * 2.0f + pillGap * 2.0f + 6.0f);

    if (trickAlpha_ > 0.05f && !snap.stunts.lastTrickLabel.empty()) {
        drawMonoText(fitMonoText(snap.stunts.lastTrickLabel, 11.0f, stuntMaxW).c_str(),
                     x, y + 4.0f, 11.0f, ColorAlpha(COL_SUN_GOLD, trickAlpha_));
    } else {
        drawMonoText(fitMonoText("SKIM / STUNT READY", 10.0f, stuntMaxW).c_str(),
                     x, y + 5.0f, 10.0f, COL_DUSTY_UMBER);
    }

    const float benchX = x + w - (pillW * 2.0f + pillGap);
    if (drawButton("hud_btn_bench", Rectangle{ benchX, y, pillW, 22.0f },
                   "U:BENCH", nullptr, false, snap.juice.nearbyPadId >= 0, COL_OLIVE_PCB)) {
        action.type = UIActionType::OPEN_WORKBENCH;
    }
    if (drawButton("hud_btn_diag", Rectangle{ benchX + pillW + pillGap, y, pillW, 22.0f },
                   "T:DIAG", nullptr, false, tunerOpen_, COL_COPPER_OXIDE)) {
        toggleTuner();
    }
}

void UIEngine::drawCoastalRadarAndLegend(const GameHudSnapshot& snap) const {
    const float sw = static_cast<float>(GetScreenWidth());
    const float sh = static_cast<float>(GetScreenHeight());

    const float panelW = 296.0f;
    const float legendH = 38.0f;
    const float radarCardH = 148.0f;
    const float baseX = sw - panelW - 16.0f;

    // Compact Coastal Radar Card (diameter 120px <= 136px!)
    Rectangle radarCard = { baseX, sh - legendH - radarCardH - 20.0f, panelW, radarCardH };
    drawAvionicsPanel(radarCard, COL_ESPRESSO_VOID, COL_WARM_BORDER, true);

    const float radius = 58.0f; // 116px diameter <= 136px
    const Vector2 center = { radarCard.x + 74.0f, radarCard.y + radarCard.height * 0.5f };
    const float maxRangeM = 55.0f + static_cast<float>(snap.profile.upgrades.longAntenna) * 12.0f;

    DrawCircleV(center, radius, COL_SLATE_RECESSED);
    DrawCircleLinesV(center, radius, COL_BRASS_RIVET);
    DrawCircleLinesV(center, radius * 0.66f, ColorAlpha(COL_BRASS_RIVET, 0.25f));
    DrawCircleLinesV(center, radius * 0.33f, ColorAlpha(COL_BRASS_RIVET, 0.25f));
    DrawLineEx(Vector2{ center.x - radius, center.y }, Vector2{ center.x + radius, center.y },
               1.0f, ColorAlpha(COL_DUSTY_UMBER, 0.28f));
    DrawLineEx(Vector2{ center.x, center.y - radius }, Vector2{ center.x, center.y + radius },
               1.0f, ColorAlpha(COL_DUSTY_UMBER, 0.28f));

    // Forward FOV sector
    DrawCircleSector(center, radius - 2.0f, -125.0f, -55.0f, 16, ColorAlpha(COL_COPPER_OXIDE, 0.14f));

    // Subtle radar sweep
    const float sweepAng = std::fmod(timeSec_ * 2.0f, 2.0f * PI);
    DrawLineEx(center,
               Vector2{ center.x + std::cos(sweepAng) * (radius - 2.0f),
                        center.y + std::sin(sweepAng) * (radius - 2.0f) },
               1.1f, ColorAlpha(COL_COPPER_OXIDE, 0.32f));

    const float yawRad = snap.player.yaw;
    const float fwdX = -std::sin(yawRad);
    const float fwdZ = -std::cos(yawRad);
    const float rightX = std::cos(yawRad);
    const float rightZ = -std::sin(yawRad);

    auto worldToRadar = [&](const Vector3& wp) -> Vector2 {
        const float dx = wp.x - snap.player.position.x;
        const float dz = wp.z - snap.player.position.z;
        const float lr = dx * rightX + dz * rightZ;
        const float lf = dx * fwdX + dz * fwdZ;
        const float dist = std::sqrt(lr * lr + lf * lf);
        const float clampedDist = std::min(dist, maxRangeM);
        const float scale = (dist > 0.001f) ? (clampedDist / maxRangeM) * (radius - 6.0f) / dist : 0.0f;
        return Vector2{ center.x + lr * scale, center.y - lf * scale };
    };

    // North marker on outer ring
    Vector2 nPos = { center.x + (-rightZ) * (radius + 7.5f), center.y - (-fwdZ) * (radius + 7.5f) };
    drawMonoText("N", nPos.x - 3.0f, nPos.y - 5.5f, 10.0f, COL_SUN_GOLD);

    // Orbs & Batteries
    for (const Vector3& op : snap.radarOrbs) {
        DrawCircleV(worldToRadar(op), 2.8f, COL_SUN_GOLD);
    }
    for (const Vector3& bp : snap.radarBatteries) {
        const Vector2 p = worldToRadar(bp);
        DrawRectangle(static_cast<int>(p.x - 2.5f), static_cast<int>(p.y - 2.5f), 5, 5, COL_OLIVE_PCB);
    }

    // Active Encounters & Delivery Pads
    for (const WorldEncounter& enc : snap.activeEncounters) {
        if (!enc.active || enc.completed) continue;
        const Vector2 p = worldToRadar(enc.position);
        const Color ec = encounterAccent(enc.kind);
        if (enc.kind == EncounterKind::CARGO_DELIVER_PAD) {
            DrawRectangle(static_cast<int>(p.x - 3.5f), static_cast<int>(p.y - 3.5f), 7, 7, COL_OLIVE_PCB);
        } else if (enc.kind == EncounterKind::RIVAL_INTERCEPT) {
            drawTriangleCCW(Vector2{ p.x, p.y - 4.0f }, Vector2{ p.x - 3.5f, p.y + 3.0f },
                            Vector2{ p.x + 3.5f, p.y + 3.0f }, COL_TERRACOTTA);
        } else {
            DrawPoly(p, 4, 4.0f, 0.0f, ec);
        }
    }

    // Rivals
    for (const Vector3& rp : snap.radarRivals) {
        const Vector2 p = worldToRadar(rp);
        drawTriangleCCW(Vector2{ p.x, p.y - 4.0f }, Vector2{ p.x - 3.5f, p.y + 3.0f },
                        Vector2{ p.x + 3.5f, p.y + 3.0f }, COL_TERRACOTTA);
    }

    // Active Gate blip
    if (snap.hasActiveGate) {
        const Vector2 gp = worldToRadar(snap.activeGatePos);
        DrawPoly(gp, 4, 5.0f, 0.0f, COL_COPPER_OXIDE);
        DrawCircleLinesV(gp, 7.0f + 2.0f * std::sin(timeSec_ * 6.0f), ColorAlpha(COL_COPPER_OXIDE, 0.7f));
    }

    // Player heading triangle at center
    drawTriangleCCW(
        Vector2{ center.x, center.y - 5.5f },
        Vector2{ center.x - 4.0f, center.y + 4.5f },
        Vector2{ center.x + 4.0f, center.y + 4.5f },
        COL_BLEACHED_SAND
    );

    // Legend Column on right half of radar card
    const float lx = radarCard.x + 148.0f;
    float ly = radarCard.y + 12.0f;
    char rTitle[24];
    std::snprintf(rTitle, sizeof(rTitle), "COASTAL %.0fm", maxRangeM);
    drawMonoText(rTitle, lx, ly, 10.5f, COL_COPPER_OXIDE);
    ly += 19.0f;

    DrawPoly(Vector2{ lx + 5.0f, ly + 5.0f }, 4, 4.0f, 0.0f, COL_COPPER_OXIDE);
    drawMonoText("ENC / GATE", lx + 14.0f, ly, 10.0f, COL_MUTED_SAND);
    ly += 18.0f;

    DrawRectangle(static_cast<int>(lx + 1.5f), static_cast<int>(ly + 1.5f), 7, 7, COL_OLIVE_PCB);
    drawMonoText("PAD / BATT", lx + 14.0f, ly, 10.0f, COL_MUTED_SAND);
    ly += 18.0f;

    DrawCircleV(Vector2{ lx + 5.0f, ly + 5.0f }, 3.2f, COL_SUN_GOLD);
    drawMonoText("ORB / CARGO", lx + 14.0f, ly, 10.0f, COL_MUTED_SAND);
    ly += 18.0f;

    drawTriangleCCW(Vector2{ lx + 5.0f, ly + 1.0f }, Vector2{ lx + 1.0f, ly + 8.0f },
                    Vector2{ lx + 9.0f, ly + 8.0f }, COL_TERRACOTTA);
    drawMonoText("RIVAL AI", lx + 14.0f, ly, 10.0f, COL_MUTED_SAND);
    ly += 20.0f;

    char posBuf[32];
    std::snprintf(posBuf, sizeof(posBuf), "XYZ %.0f, %.0f, %.0f",
                  snap.player.position.x, snap.player.position.y, snap.player.position.z);
    drawMonoText(posBuf, lx, ly, 9.5f, COL_DUSTY_UMBER);

    // Concise Key Legend Strip
    Rectangle legRec = { baseX, sh - legendH - 14.0f, panelW, legendH };
    drawAvionicsPanel(legRec, COL_ESPRESSO_VOID, COL_WARM_BORDER, false);
    drawMonoText("WASD+SPACE Flight | SHIFT Boost", legRec.x + 12.0f, legRec.y + 6.0f, 10.0f, COL_BLEACHED_SAND);
    drawMonoText("T Diag | U Bench | C Cam | ESC Pause", legRec.x + 12.0f, legRec.y + 20.0f, 10.0f, COL_MUTED_SAND);
}

// =========================================================
// Fold-Away [T] Diagnostics & RAGE Engine Tuner Drawer
// =========================================================
void UIEngine::drawTunerDrawer(const GameHudSnapshot& snap, ControllerState& mutableCtrl, UIAction& action) {
    const float sh = static_cast<float>(GetScreenHeight());

    const float drawerW = 412.0f;
    const float drawerY = 178.0f;
    const float drawerH = std::max(280.0f, sh - drawerY - 14.0f);
    const float drawerX = -drawerW - 16.0f + (drawerW + 32.0f) * tunerSlide_;
    Rectangle drawer = { drawerX, drawerY, drawerW, drawerH };

    drawAvionicsPanel(drawer, COL_ESPRESSO_MODAL, ColorAlpha(COL_COPPER_OXIDE, 0.85f), true);

    const float x = drawer.x + 14.0f;
    const float w = drawer.width - 28.0f;
    float y = drawer.y + 10.0f;

    // Header + Close [X]
    drawDisplayText("DIAGNOSTICS // RAGE TUNER", x, y, 14.5f, COL_BLEACHED_SAND);
    if (drawButton("tuner_close", Rectangle{ x + w - 26.0f, y - 1.0f, 26.0f, 21.0f },
                   "X", nullptr, false, false, COL_TERRACOTTA)) {
        toggleTuner();
    }
    y += 24.0f;

    Rectangle view = { drawer.x + 6.0f, y, drawer.width - 12.0f, drawer.y + drawer.height - y - 10.0f };
    const float contentTotalH = 512.0f;
    const float maxScroll = std::max(0.0f, contentTotalH - view.height);
    if (CheckCollisionPointRec(mousePos_, view) && maxScroll > 0.0f) {
        tunerScroll_ -= GetMouseWheelMove() * 28.0f;
    }
    tunerScroll_ = clampf(tunerScroll_, 0.0f, maxScroll);

    const int sx = static_cast<int>(std::round(view.x));
    const int sy = static_cast<int>(std::round(view.y));
    const int iw = static_cast<int>(std::round(view.width));
    const int ih = static_cast<int>(std::round(view.height));

    if (iw > 1 && ih > 1) {
        BeginScissorMode(sx, sy, iw, ih);

        float cy = view.y + 2.0f - tunerScroll_;

        // ---------------------------------------------------------
        // 1. Live RAGE Streaming Profiler
        // ---------------------------------------------------------
        Rectangle rageBox = { x, cy, w, 62.0f };
        DrawRectangleRounded(rageBox, 0.08f, 4, COL_SLATE_RECESSED);
        DrawRectangleRoundedLinesEx(rageBox, 0.08f, 4, 1.0f, ColorAlpha(COL_BRASS_RIVET, 0.6f));

        char rLine0[64], rLine1[64], rLine2[64];
        std::snprintf(rLine0, sizeof(rLine0), "RAGE STREAMING PROFILER  |  FPS %.0f (%.1f ms)",
                      snap.streamStats.fps, snap.streamStats.frameMs);
        std::snprintf(rLine1, sizeof(rLine1), "CHUNKS: %d ACT / %d EVICT   |   RAM: %zu KB",
                      snap.streamStats.activeChunks, snap.streamStats.evictedChunksTotal,
                      snap.streamStats.estimatedRamKb);
        std::snprintf(rLine2, sizeof(rLine2), "PROPS: %d VIS / %d CULL   |   BATCHES: %d",
                      snap.streamStats.visibleProps, snap.streamStats.culledProps,
                      snap.streamStats.instancedDrawBatches);
        drawMonoText(rLine0, rageBox.x + 8.0f, rageBox.y + 5.0f, 10.5f, COL_SUN_GOLD);
        drawMonoText(rLine1, rageBox.x + 8.0f, rageBox.y + 23.0f, 10.0f, COL_BLEACHED_SAND);
        drawMonoText(rLine2, rageBox.x + 8.0f, rageBox.y + 40.0f, 10.0f, COL_MUTED_SAND);
        cy += 68.0f;

        // ---------------------------------------------------------
        // 2. Quality Preset Switcher + Render Scale / Bloom / SSAO / Sky
        // ---------------------------------------------------------
        char scaleHeader[64];
        std::snprintf(scaleHeader, sizeof(scaleHeader), "QUALITY & RENDER  (SCALE %.2fx | DIST %.0fm)",
                      snap.renderSettings.renderScale, snap.renderSettings.drawDistance);
        drawMonoText(scaleHeader, x, cy, 10.0f, COL_COPPER_OXIDE);
        cy += 14.0f;

        const float pGap = 6.0f;
        const float pW = (w - pGap * 2.0f) / 3.0f;
        const QualityPreset qPresets[3] = {
            QualityPreset::PI_3A_TURBO,
            QualityPreset::BALANCED,
            QualityPreset::HIGH_PBR
        };
        const Color qCols[3] = { COL_OLIVE_PCB, COL_COPPER_OXIDE, COL_SUN_GOLD };
        for (int i = 0; i < 3; ++i) {
            char qId[32];
            std::snprintf(qId, sizeof(qId), "tuner_qual_%d", i);
            if (drawButton(qId, Rectangle{ x + static_cast<float>(i) * (pW + pGap), cy, pW, 24.0f },
                           qualityPresetLabel(qPresets[i]), nullptr, false,
                           snap.renderSettings.qualityPreset == qPresets[i], qCols[i])) {
                action.type = UIActionType::SET_QUALITY_PRESET;
                action.intParam = static_cast<int>(qPresets[i]);
                action.strParam = qualityPresetLabel(qPresets[i]);
            }
        }
        cy += 28.0f;

        const float togW = (w - 6.0f) * 0.5f;
        if (drawPillToggle("tuner_bloom", Rectangle{ x, cy, togW, 25.0f },
                           "BLOOM", snap.renderSettings.enableBloom, COL_SUN_GOLD)) {
            action.type = UIActionType::TOGGLE_BLOOM;
            action.intParam = snap.renderSettings.enableBloom ? 0 : 1;
        }
        if (drawPillToggle("tuner_ssao", Rectangle{ x + togW + 6.0f, cy, togW, 25.0f },
                           "SSAO", snap.renderSettings.enableSsao, COL_COPPER_OXIDE)) {
            action.type = UIActionType::TOGGLE_SSAO;
            action.intParam = snap.renderSettings.enableSsao ? 0 : 1;
        }
        cy += 29.0f;

        const SkyTheme themes[3] = {
            SkyTheme::DAYLIGHT_SKY,
            SkyTheme::OUTDOOR_GOLDEN,
            SkyTheme::INDOOR_HANGAR
        };
        const Color tCols[3] = { COL_BLEACHED_SAND, COL_SUN_GOLD, COL_BRASS_RIVET };
        for (int i = 0; i < 3; ++i) {
            char tId[32];
            std::snprintf(tId, sizeof(tId), "tuner_sky_%d", i);
            if (drawButton(tId, Rectangle{ x + static_cast<float>(i) * (pW + pGap), cy, pW, 24.0f },
                           skyThemeLabel(themes[i]), nullptr, false, snap.skyTheme == themes[i], tCols[i])) {
                action.type = UIActionType::SET_SKY_THEME;
                action.intParam = static_cast<int>(themes[i]);
                action.strParam = skyThemeLabel(themes[i]);
            }
        }
        cy += 30.0f;

        // ---------------------------------------------------------
        // 3. PID Presets & 2-Column 8 PID Sliders (Roll/Pitch/Yaw/Alt P & D)
        // ---------------------------------------------------------
        drawMonoText("PID GAIN TUNER", x, cy, 10.0f, COL_COPPER_OXIDE);
        cy += 14.0f;

        const char* presetNames[3] = { "BALANCED", "RACE", "CINEMA" };
        const Color presetCols[3]  = { COL_COPPER_OXIDE, COL_TERRACOTTA, COL_OLIVE_PCB };
        for (int i = 0; i < 3; ++i) {
            char pId[32];
            std::snprintf(pId, sizeof(pId), "tuner_preset_%d", i);
            if (drawButton(pId, Rectangle{ x + static_cast<float>(i) * (pW + pGap), cy, pW, 23.0f },
                           presetNames[i], nullptr, false, activePidPreset_ == i, presetCols[i])) {
                applyPidPreset(i, mutableCtrl);
                activePidPreset_ = i;
                action.type = UIActionType::APPLY_PRESET_PID;
                action.intParam = i;
                action.strParam = presetNames[i];
            }
        }
        cy += 27.0f;

        struct PidSliderDesc {
            const char* id;
            const char* label;
            float* ptr;
            float minV;
            float maxV;
            Color col;
            int paramId;
            const char* key;
        };
        PidSliderDesc sliders[8] = {
            { "pid_roll_p",  "ROLL P",  &mutableCtrl.rollPid.kp,  1.0f, 16.0f, COL_COPPER_OXIDE, 0, "roll_kp"  },
            { "pid_roll_d",  "ROLL D",  &mutableCtrl.rollPid.kd,  0.1f,  5.0f, COL_COPPER_OXIDE, 1, "roll_kd"  },
            { "pid_pitch_p", "PITCH P", &mutableCtrl.pitchPid.kp, 1.0f, 16.0f, COL_BRASS_RIVET,  2, "pitch_kp" },
            { "pid_pitch_d", "PITCH D", &mutableCtrl.pitchPid.kd, 0.1f,  5.0f, COL_BRASS_RIVET,  3, "pitch_kd" },
            { "pid_yaw_p",   "YAW P",   &mutableCtrl.yawPid.kp,   1.0f, 14.0f, COL_SUN_GOLD,     4, "yaw_kp"   },
            { "pid_yaw_d",   "YAW D",   &mutableCtrl.yawPid.kd,   0.1f,  4.0f, COL_SUN_GOLD,     5, "yaw_kd"   },
            { "pid_alt_p",   "ALT P",   &mutableCtrl.altPid.kp,   0.5f, 10.0f, COL_OLIVE_PCB,    6, "alt_kp"   },
            { "pid_alt_d",   "ALT D",   &mutableCtrl.altPid.kd,   0.2f,  6.0f, COL_OLIVE_PCB,    7, "alt_kd"   }
        };

        const float colW = (w - 10.0f) * 0.5f;
        for (int row = 0; row < 4; ++row) {
            for (int col = 0; col < 2; ++col) {
                const int idx = row * 2 + col;
                Rectangle sr = { x + static_cast<float>(col) * (colW + 10.0f), cy, colW, 27.0f };
                if (drawSlider(sliders[idx].id, sr, sliders[idx].label,
                               *sliders[idx].ptr, sliders[idx].minV, sliders[idx].maxV, "%.2f", sliders[idx].col)) {
                    activePidPreset_ = -1;
                    action.type = UIActionType::UPDATE_PID;
                    action.intParam = sliders[idx].paramId;
                    action.floatParam = *sliders[idx].ptr;
                    action.strParam = sliders[idx].key;
                }
            }
            cy += 29.0f;
        }
        cy += 4.0f;

        // ---------------------------------------------------------
        // 4. Oscilloscope Sparklines (altHistory, speedHistory, motorHistory) + M1-M4 Bars
        // ---------------------------------------------------------
        drawMonoText("OSCILLOSCOPE SPARKLINES", x, cy, 10.0f, COL_COPPER_OXIDE);
        drawMonoText("ALT", x + w - 82.0f, cy, 9.5f, COL_BLEACHED_SAND);
        drawMonoText("SPD", x + w - 54.0f, cy, 9.5f, COL_COPPER_OXIDE);
        drawMonoText("MTR", x + w - 26.0f, cy, 9.5f, COL_OLIVE_PCB);
        cy += 13.0f;

        const float mBoxW = 86.0f;
        const float scopeW = w - mBoxW - 8.0f;
        const float scopeH = 60.0f;

        Rectangle mBox = { x, cy, mBoxW, scopeH };
        DrawRectangleRounded(mBox, 0.08f, 4, COL_SLATE_RECESSED);
        DrawRectangleRoundedLinesEx(mBox, 0.08f, 4, 1.0f, ColorAlpha(COL_WARM_BORDER, 0.7f));
        for (int m = 0; m < 4; ++m) {
            const float duty = clampf(snap.telemetry.motorDuty[m], 0.0f, 1.0f);
            const float bx = mBox.x + 8.0f + static_cast<float>(m) * 19.0f;
            const float bh = 36.0f;
            const float by = mBox.y + 8.0f;
            DrawRectangle(static_cast<int>(bx), static_cast<int>(by), 12, static_cast<int>(bh), Color{ 44, 38, 34, 220 });
            const int fh = static_cast<int>(bh * duty);
            Color mc = (duty > 0.85f) ? COL_TERRACOTTA : ((duty > 0.65f) ? COL_SUN_GOLD : COL_OLIVE_PCB);
            if (fh > 0) {
                DrawRectangle(static_cast<int>(bx), static_cast<int>(by + bh - fh), 12, fh, mc);
            }
            char mLbl[4];
            std::snprintf(mLbl, sizeof(mLbl), "M%d", m + 1);
            drawMonoText(mLbl, bx - 1.0f, by + bh + 3.0f, 9.0f, COL_MUTED_SAND);
        }

        Rectangle scopeBox = { x + mBoxW + 8.0f, cy, scopeW, scopeH };
        DrawRectangleRounded(scopeBox, 0.08f, 4, COL_SLATE_RECESSED);
        DrawRectangleRoundedLinesEx(scopeBox, 0.08f, 4, 1.0f, ColorAlpha(COL_WARM_BORDER, 0.7f));
        drawScopedGrid(scopeBox, 5, 3, Color{ 70, 58, 48, 85 });

        const int scX = static_cast<int>(std::round(scopeBox.x + 2.0f));
        const int scY = static_cast<int>(std::round(scopeBox.y + 2.0f));
        const int scW = static_cast<int>(std::round(scopeBox.width - 4.0f));
        const int scH = static_cast<int>(std::round(scopeBox.height - 4.0f));

        auto drawTrace = [&](const std::vector<float>& hist, float maxScale, Color col) {
            if (hist.size() < 2) return;
            const size_t n = hist.size();
            const float dxStep = (scopeBox.width - 8.0f) / static_cast<float>(n - 1);
            Vector2 prev = {
                scopeBox.x + 4.0f,
                scopeBox.y + scopeBox.height - 4.0f - clampf(hist[0] / maxScale, 0.0f, 1.0f) * (scopeBox.height - 8.0f)
            };
            for (size_t i = 1; i < n; ++i) {
                Vector2 cur = {
                    scopeBox.x + 4.0f + static_cast<float>(i) * dxStep,
                    scopeBox.y + scopeBox.height - 4.0f - clampf(hist[i] / maxScale, 0.0f, 1.0f) * (scopeBox.height - 8.0f)
                };
                DrawLineEx(prev, cur, 1.5f, col);
                prev = cur;
            }
            DrawCircleV(prev, 2.2f, col);
        };

        if (scW > 1 && scH > 1) {
            BeginScissorMode(scX, scY, scW, scH);
            drawTrace(snap.altHistory,   25.0f, COL_BLEACHED_SAND);
            drawTrace(snap.speedHistory, 25.0f, COL_COPPER_OXIDE);
            drawTrace(snap.motorHistory,  1.0f, COL_OLIVE_PCB);
            EndScissorMode();
        }
        cy += scopeH + 8.0f;

        // ---------------------------------------------------------
        // 5. Comm Log + UDP Status (udpPortTx / udpPortRx)
        // ---------------------------------------------------------
        char udpHeader[72];
        std::snprintf(udpHeader, sizeof(udpHeader), "COMM BUS | UDP %s TX:%d RX:%d | SEQ#%u",
                      snap.udpActive ? "ON" : "OFF", snap.udpPortTx, snap.udpPortRx, snap.telemetry.seq);
        drawMonoText(fitMonoText(udpHeader, 10.0f, w).c_str(), x, cy, 10.0f,
                     snap.udpActive ? COL_OLIVE_PCB : COL_BRASS_RIVET);
        cy += 13.0f;

        Rectangle commBox = { x, cy, w, 66.0f };
        DrawRectangleRounded(commBox, 0.08f, 4, COL_SLATE_RECESSED);
        DrawRectangleRoundedLinesEx(commBox, 0.08f, 4, 1.0f, ColorAlpha(COL_WARM_BORDER, 0.7f));

        const int cxLog = static_cast<int>(std::round(commBox.x + 3.0f));
        const int cyLog = static_cast<int>(std::round(commBox.y + 3.0f));
        const int cwLog = static_cast<int>(std::round(commBox.width - 6.0f));
        const int chLog = static_cast<int>(std::round(commBox.height - 6.0f));
        if (cwLog > 1 && chLog > 1) {
            BeginScissorMode(cxLog, cyLog, cwLog, chLog);
            if (snap.recentCommLog.empty()) {
                drawMonoText("Awaiting telemetry bus packets...", commBox.x + 8.0f, commBox.y + 8.0f, 10.0f, COL_DUSTY_UMBER);
            } else {
                const int total = static_cast<int>(snap.recentCommLog.size());
                const int start = std::max(0, total - 4);
                float ly = commBox.y + 4.0f;
                for (int i = start; i < total; ++i) {
                    const CommMessage& msg = snap.recentCommLog[i];
                    char tagStr[12];
                    std::snprintf(tagStr, sizeof(tagStr), "[%s]", commTopicTag(msg.topic));
                    drawMonoText(tagStr, commBox.x + 6.0f, ly, 10.0f, commTopicColor(msg.topic));
                    std::string body = msg.source.empty() ? msg.payload : (msg.source + ": " + msg.payload);
                    drawMonoText(fitMonoText(body, 10.0f, commBox.width - 48.0f).c_str(),
                                 commBox.x + 42.0f, ly, 10.0f, COL_MUTED_SAND);
                    ly += 14.5f;
                }
            }
            EndScissorMode();
        }

        EndScissorMode();
    }
}

// =========================================================
// Screen 5: PAUSED / MISSION_COMPLETE / GAME_OVER Modals
// =========================================================
void UIEngine::drawModalOverlay(const GameHudSnapshot& snap, UIAction& action) {
    const float sw = static_cast<float>(GetScreenWidth());
    const float sh = static_cast<float>(GetScreenHeight());

    DrawRectangle(0, 0, static_cast<int>(sw), static_cast<int>(sh), Color{ 14, 11, 9, 185 });

    const bool isPaused = (snap.screen == GameScreen::PAUSED);
    const bool isComplete = (snap.screen == GameScreen::MISSION_COMPLETE);

    Color accent = COL_COPPER_OXIDE;
    const char* title = "EXPEDITION PAUSED";
    const char* subtitle = "SYSTEM HOLD // ALMERIA TELEMETRY STANDBY";

    if (isComplete) {
        accent = COL_OLIVE_PCB;
        title = "SORTIE COMPLETE";
        subtitle = "COSTA DE COBRE OBJECTIVE CLEARED";
    } else if (snap.screen == GameScreen::GAME_OVER) {
        accent = COL_TERRACOTTA;
        title = "LINK LOST // CRAFT DOWN";
        if (snap.player.batteryPct <= 0.5f) {
            subtitle = "CRITICAL LIPO CELL DEPLETION";
        } else if (snap.player.hullPct <= 0.5f) {
            subtitle = "AIRFRAME CARBON HULL FAILURE";
        } else {
            subtitle = "EXPEDITION TERMINATED";
        }
    }

    const float modalW = 472.0f;
    const float modalH = isPaused ? 470.0f : 426.0f;
    Rectangle modal = { (sw - modalW) * 0.5f, (sh - modalH) * 0.5f, modalW, modalH };
    drawAvionicsPanel(modal, COL_ESPRESSO_MODAL, ColorAlpha(accent, 0.88f), true);

    const float x = modal.x + 24.0f;
    const float w = modal.width - 48.0f;
    float y = modal.y + 20.0f;

    drawDisplayText(title, x, y, 22.0f, accent);
    y += 28.0f;
    drawMonoText(subtitle, x, y, 10.5f, COL_MUTED_SAND);
    if (isComplete && snap.score > 0 && snap.score >= snap.highScore) {
        drawBadge(x + w - 104.0f, modal.y + 21.0f, "NEW RECORD", COL_SUN_GOLD, 10.0f);
    }
    y += 20.0f;

    DrawLineEx(Vector2{ x, y }, Vector2{ x + w, y }, 1.2f, ColorAlpha(accent, 0.50f));
    y += 14.0f;

    // 2x2 Debrief Stat Tiles
    const float tileGap = 10.0f;
    const float tileW = (w - tileGap) * 0.5f;
    const float tileH = 54.0f;

    struct StatTile {
        const char* label;
        std::string val;
        Color col;
    };

    char objStr[48];
    switch (snap.gameMode) {
        case GameModeType::TIME_TRIAL:
            std::snprintf(objStr, sizeof(objStr), "%d/%d GATES (L%d/%d)",
                          snap.gatesCleared, snap.totalGates, snap.currentLap, snap.totalLaps);
            break;
        case GameModeType::ORB_HUNT:
            std::snprintf(objStr, sizeof(objStr), "%d / %d ORBS", snap.orbsCollected, snap.totalOrbs);
            break;
        case GameModeType::SWARM_INTERCEPT:
            std::snprintf(objStr, sizeof(objStr), "%d / %d RIVALS", snap.rivalsTagged, snap.totalRivals);
            break;
        case GameModeType::FREE_FLIGHT:
            std::snprintf(objStr, sizeof(objStr), "%d CLEARED | B:%d%% H:%d%%",
                          snap.profile.totalEncountersCleared,
                          static_cast<int>(clampf(snap.player.batteryPct, 0.0f, 100.0f)),
                          static_cast<int>(clampf(snap.player.hullPct, 0.0f, 100.0f)));
            break;
    }

    char scoreStr[36];
    std::snprintf(scoreStr, sizeof(scoreStr), "%d (HI %d)", snap.score, snap.highScore);

    char copperStr[40];
    std::snprintf(copperStr, sizeof(copperStr), "%d (+%d) Cu",
                  snap.profile.copperCredits, snap.profile.unbankedCopper);

    StatTile tiles[4] = {
        { "SCORE",      scoreStr,                       COL_SUN_GOLD },
        { "TIME",       formatTimer(snap.missionTimer), COL_BLEACHED_SAND },
        { "COPPER",     copperStr,                      COL_COPPER_OXIDE },
        { "DEBRIEF",    objStr,                         COL_OLIVE_PCB }
    };

    for (int i = 0; i < 4; ++i) {
        const int col = i % 2;
        const int row = i / 2;
        Rectangle tr = {
            x + static_cast<float>(col) * (tileW + tileGap),
            y + static_cast<float>(row) * (tileH + tileGap),
            tileW,
            tileH
        };
        DrawRectangleRounded(tr, 0.08f, 4, COL_WARM_SLATE);
        DrawRectangleRoundedLinesEx(tr, 0.08f, 4, 1.0f, COL_WARM_BORDER);
        drawMonoText(tiles[i].label, tr.x + 12.0f, tr.y + 8.0f, 10.0f, COL_DUSTY_UMBER);
        drawMonoText(fitMonoText(tiles[i].val, 13.0f, tr.width - 24.0f).c_str(),
                     tr.x + 12.0f, tr.y + 25.0f, 13.0f, tiles[i].col);
    }

    y += tileH * 2.0f + tileGap + 16.0f;

    const float btnH = 38.0f;
    const float btnGap = 8.0f;

    if (isPaused) {
        if (drawButton("modal_resume", Rectangle{ x, y, w, btnH },
                       "RESUME EXPEDITION", nullptr, true, false, COL_COPPER_OXIDE)) {
            action.type = UIActionType::RESUME_GAME;
        }
        y += btnH + btnGap;
    }

    const float halfW = (w - btnGap) * 0.5f;
    if (drawButton("modal_bench", Rectangle{ x, y, halfW, btnH },
                   "WORKBENCH", nullptr, false, false, COL_OLIVE_PCB)) {
        action.type = UIActionType::OPEN_WORKBENCH;
    }
    if (drawButton("modal_restart", Rectangle{ x + halfW + btnGap, y, halfW, btnH },
                   "RESTART", nullptr, !isPaused, false, isPaused ? COL_SUN_GOLD : accent)) {
        action.type = UIActionType::RESTART_MISSION;
    }
    y += btnH + btnGap;

    if (drawButton("modal_hangar", Rectangle{ x, y, halfW, btnH },
                   "HANGAR", nullptr, false, false, COL_BRASS_RIVET)) {
        action.type = UIActionType::OPEN_HANGAR;
    }
    if (drawButton("modal_title", Rectangle{ x + halfW + btnGap, y, halfW, btnH },
                   "TITLE MENU", nullptr, false, false, COL_MUTED_SAND)) {
        action.type = UIActionType::BACK_TO_TITLE;
    }
    y += btnH + btnGap;

    if (drawButton("modal_quit", Rectangle{ x, y, w, 34.0f },
                   "EXIT", nullptr, false, false, COL_TERRACOTTA)) {
        action.type = UIActionType::QUIT_GAME;
    }
}

} // namespace quad

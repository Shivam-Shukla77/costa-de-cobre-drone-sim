#pragma once

#include "core/types.hpp"
#include <string>
#include <unordered_map>

namespace quad {

/**
 * Custom "Almeria Sun-Bleached Avionics" tactical vector UI & diegetic FPV HUD engine
 * built on Raylib 2D primitives and loaded Space Grotesk / JetBrains Mono TTF fonts.
 *
 * Manages:
 * - TITLE_MENU (Costa de Cobre expedition briefing, modes, airframe & quality presets)
 * - HANGAR_SELECT (Airframe registry & live dynamic asset library browser)
 * - WORKBENCH_UPGRADES (Field Workbench Copper upgrade shop & banking terminal)
 * - PLAYING HUD (Diegetic world encounter pins, edge skim speedlines, analog speed/boost
 *   dial, mechanical attitude drum, compass ribbon, kinetic overdrive card, compact coastal
 *   radar, and fold-away [T] Diagnostics & RAGE Streaming Profiler drawer)
 * - PAUSED / MISSION_COMPLETE / GAME_OVER debrief overlays
 *
 * Note: `toggleTuner()` is exposed so external hotkey handlers can toggle the [T] drawer
 * without double-toggling; on-screen `[T] DIAG` and `[X]` buttons invoke it internally.
 */
class UIEngine {
public:
    UIEngine() = default;
    ~UIEngine();

    void init(const std::string& assetsDir = "assets");
    void shutdown();

    UIAction drawAndHandleInput(const GameHudSnapshot& snap, ControllerState& mutableCtrl, float dt);
    bool isTunerOpen() const;
    void toggleTuner();

private:
    // Screen renderers
    void drawTitleMenu(const GameHudSnapshot& snap, UIAction& action);
    void drawHangarSelect(const GameHudSnapshot& snap, UIAction& action);
    void drawWorkbenchModal(const GameHudSnapshot& snap, UIAction& action);
    void drawPlayingHud(const GameHudSnapshot& snap, ControllerState& mutableCtrl, UIAction& action);
    void drawModalOverlay(const GameHudSnapshot& snap, UIAction& action);

    // In-flight HUD clusters
    void drawEdgeSkimEffects(const GameHudSnapshot& snap) const;
    void drawWorldEncounterPins(const GameHudSnapshot& snap) const;
    void drawAttitudeDrum(const GameHudSnapshot& snap) const;
    void drawCompassRibbon(const GameHudSnapshot& snap, float centerX, float topY) const;
    void drawTelemetryCluster(const GameHudSnapshot& snap, UIAction& action);
    void drawKineticLoopCard(const GameHudSnapshot& snap, UIAction& action);
    void drawCoastalRadarAndLegend(const GameHudSnapshot& snap) const;
    void drawTunerDrawer(const GameHudSnapshot& snap, ControllerState& mutableCtrl, UIAction& action);

    // Custom TTF typography helpers (exclusively DrawTextEx / MeasureTextEx)
    void drawDisplayText(const char* text, float x, float y, float size, Color color,
                         float spacing = 0.8f) const;
    void drawMonoText(const char* text, float x, float y, float size, Color color,
                      float spacing = 0.4f) const;
    float measureDisplay(const char* text, float size, float spacing = 0.8f) const;
    float measureMono(const char* text, float size, float spacing = 0.4f) const;
    std::string fitDisplayText(const std::string& text, float size, float maxWidth,
                               float spacing = 0.8f) const;
    std::string fitMonoText(const std::string& text, float size, float maxWidth,
                            float spacing = 0.4f) const;

    // Almeria Avionics custom vector widget primitives
    void drawAvionicsPanel(Rectangle r, Color fill, Color border, bool brassRivets = true) const;
    void drawAnalogDial(Vector2 center, float radius, float normVal, float innerArcFrac,
                        const char* valueTxt, const char* unitTxt, Color accent) const;
    bool drawButton(const char* id, Rectangle r, const char* label, const char* sublabel,
                    bool primary, bool selected, Color accent);
    bool drawPillToggle(const char* id, Rectangle r, const char* label, bool value, Color accent);
    bool drawSlider(const char* id, Rectangle r, const char* label, float& value,
                    float minVal, float maxVal, const char* fmt, Color accent);
    void drawProgressBar(Rectangle r, float fraction, Color fillColor, Color trackColor,
                         int segments = 0) const;
    void drawBadge(float x, float y, const char* text, Color accent, float fontSize = 11.0f) const;

    float updateHoverAnim(const char* id, bool hovered);
    float updateToggleAnim(const char* id, bool state);

    Font fontDisplay_{};
    Font fontMono_{};
    bool ownsDisplayFont_ = false;
    bool ownsMonoFont_ = false;

    bool initialized_ = false;
    bool tunerOpen_ = false;
    float tunerSlide_ = 0.0f;
    float timeSec_ = 0.0f;
    float frameDt_ = 0.016f;
    float bannerAlpha_ = 0.0f;
    float trickAlpha_ = 0.0f;

    GameScreen lastScreen_ = GameScreen::TITLE_MENU;
    std::string activeWidgetId_;
    bool mousePressedThisFrame_ = false;
    bool mouseDown_ = false;
    bool mouseReleasedThisFrame_ = false;
    Vector2 mousePos_ = { 0.0f, 0.0f };

    float hangarDroneScroll_ = 0.0f;
    float hangarAssetScroll_ = 0.0f;
    float tunerScroll_ = 0.0f;
    int activePidPreset_ = 0; // 0 = Balanced, 1 = Race, 2 = Cinema, -1 = Custom

    std::unordered_map<std::string, float> hoverAnims_;
    std::unordered_map<std::string, float> toggleAnims_;
};

} // namespace quad

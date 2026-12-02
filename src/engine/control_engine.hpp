#pragma once

#include "core/types.hpp"

namespace quad {

/**
 * @brief Cascaded attitude/rate/altitude PID controller and AI waypoint pilot.
 *
 * Stateless engine operating purely on per-drone ControllerState inside DroneState
 * so a single ControlEngine instance can drive the player and multiple AI drones.
 */
class ControlEngine {
public:
    ControlEngine() = default;
    ~ControlEngine() = default;

    MotorMix updatePlayerControl(DroneState& state, const DroneSpec& spec, const ControlInput& input, float dt);
    ControlInput computeAiWaypointControl(const AiDrone& ai, float dt, float minSafeAltY = 0.0f);
    void resetController(DroneState& state);
    void applyPidPreset(ControllerState& ctrl, int presetIndex); // 0=Balanced, 1=Race, 2=Smooth
};

} // namespace quad

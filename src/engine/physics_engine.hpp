#pragma once

#include "core/types.hpp"
#include <vector>

namespace quad {

/**
 * @brief 13-DOF rigid-body state integrated by the RK4 physics solver.
 */
struct RigidState {
    Vector3 pos = { 0.0f, 0.0f, 0.0f };
    Vector3 vel = { 0.0f, 0.0f, 0.0f };
    Quaternion ori = { 0.0f, 0.0f, 0.0f, 1.0f };
    Vector3 angVel = { 0.0f, 0.0f, 0.0f };
};

/**
 * @brief Time derivative of the 13-DOF rigid-body state for RK4 stage evaluation.
 */
struct RigidDeriv {
    Vector3 dPos = { 0.0f, 0.0f, 0.0f };
    Vector3 dVel = { 0.0f, 0.0f, 0.0f };
    Quaternion dOri = { 0.0f, 0.0f, 0.0f, 0.0f };
    Vector3 dAngVel = { 0.0f, 0.0f, 0.0f };
};

/**
 * @brief 6-DOF (13-state) RK4 rigid-body quadcopter physics integrator with spatial wind,
 *        quadcopter aerodynamics (ETL, H-force, blade flapping, weathercock damping),
 *        water-skim cushion, and arena collisions.
 */
class PhysicsEngine {
public:
    PhysicsEngine() = default;
    ~PhysicsEngine() = default;

    void setWind(Vector3 windMps);
    Vector3 getWind() const;

    void stepDrone(DroneState& state,
                   const DroneSpec& spec,
                   const MotorMix& mix,
                   const std::vector<ArenaCollider>& colliders,
                   float dt,
                   float groundY = 0.0f);

    void stepDrone(DroneState& state,
                   const DroneSpec& spec,
                   const MotorMix& mix,
                   const std::vector<const ArenaCollider*>& colliders,
                   float dt,
                   float groundY,
                   Vector3 localWind,
                   float damageMult = 1.0f);

private:
    Vector3 wind_ = { 0.0f, 0.0f, 0.0f };
};

} // namespace quad

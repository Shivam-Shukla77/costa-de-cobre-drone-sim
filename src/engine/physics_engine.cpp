#include "engine/physics_engine.hpp"

#include <raymath.h>
#include <algorithm>
#include <cmath>

namespace quad {
namespace {

constexpr float kGravity = 9.81f;
constexpr float kPitchRollAuthority = 55.0f; // Must match ControlEngine rotational authority
constexpr float kYawAuthority = 30.0f;
constexpr float kMaxSubDt = 1.0f / 120.0f;
constexpr int   kMaxSubsteps = 4;
constexpr float kMaxAngVel = 20.0f;
constexpr float kFlap = 0.12f;               // Blade-flapping pitch/roll restoring torque gain
constexpr float kWeathercockYawDamp = 0.06f; // Airspeed-coupled yaw rate damping
constexpr float kWeathercockAlign = 0.03f;   // Forward-flight sideslip weathervane restoring torque

Quaternion sanitizeUnitQuaternion(Quaternion q)
{
    const float lenSq = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    if (!std::isfinite(lenSq) || lenSq < 1e-8f) {
        return QuaternionIdentity();
    }
    return QuaternionNormalize(q);
}

Vector3 clampAngularRate(Vector3 angVel)
{
    const float lenSq = Vector3LengthSqr(angVel);
    if (!std::isfinite(lenSq)) {
        return Vector3{ 0.0f, 0.0f, 0.0f };
    }
    if (lenSq > kMaxAngVel * kMaxAngVel) {
        return Vector3Scale(angVel, kMaxAngVel / sqrtf(lenSq));
    }
    return angVel;
}

void updateEulerFromOrientation(DroneState& state)
{
    const Vector3 fwd   = Vector3RotateByQuaternion(Vector3{ 0.0f, 0.0f, -1.0f }, state.orientation);
    const Vector3 right = Vector3RotateByQuaternion(Vector3{ 1.0f, 0.0f,  0.0f }, state.orientation);
    const Vector3 up    = Vector3RotateByQuaternion(Vector3{ 0.0f, 1.0f,  0.0f }, state.orientation);

    // Intrinsic Y (yaw) -> X (pitch) -> Z (roll) matching raylib local -Z forward, +X right, +Y up
    state.pitch = asinf(Clamp(fwd.y, -1.0f, 1.0f));
    if (fabsf(fwd.y) < 0.995f) {
        state.yaw = atan2f(-fwd.x, -fwd.z);
    }
    if (right.y * right.y + up.y * up.y > 1e-5f) {
        state.roll = atan2f(right.y, up.y);
    }
}

struct CollisionContact {
    bool hit = false;
    Vector3 normal = { 0.0f, 1.0f, 0.0f };
    float penetration = 0.0f;
};

CollisionContact collideSphere(Vector3 pos, float droneR, const ArenaCollider& col)
{
    CollisionContact contact;
    const float colR = std::max(0.01f, col.halfExtents.x);
    const Vector3 delta = Vector3Subtract(pos, col.center);
    const float distSq = Vector3LengthSqr(delta);
    const float minDist = droneR + colR;

    if (distSq >= minDist * minDist) {
        return contact;
    }

    contact.hit = true;
    if (distSq > 1e-8f) {
        const float dist = sqrtf(distSq);
        contact.normal = Vector3Scale(delta, 1.0f / dist);
        contact.penetration = minDist - dist;
    } else {
        contact.normal = { 0.0f, 1.0f, 0.0f };
        contact.penetration = minDist;
    }
    return contact;
}

CollisionContact collideBox(Vector3 pos, float droneR, const ArenaCollider& col)
{
    CollisionContact contact;
    const float hx = std::max(0.01f, col.halfExtents.x);
    const float hy = std::max(0.01f, col.halfExtents.y);
    const float hz = std::max(0.01f, col.halfExtents.z);

    const Vector3 closest = {
        Clamp(pos.x, col.center.x - hx, col.center.x + hx),
        Clamp(pos.y, col.center.y - hy, col.center.y + hy),
        Clamp(pos.z, col.center.z - hz, col.center.z + hz)
    };

    const Vector3 delta = Vector3Subtract(pos, closest);
    const float distSq = Vector3LengthSqr(delta);

    if (distSq > 1e-8f) {
        if (distSq >= droneR * droneR) {
            return contact;
        }
        const float dist = sqrtf(distSq);
        contact.hit = true;
        contact.normal = Vector3Scale(delta, 1.0f / dist);
        contact.penetration = droneR - dist;
        return contact;
    }

    // Center of drone sphere is inside the box: push out along nearest face
    const float ox = hx - fabsf(pos.x - col.center.x);
    const float oy = hy - fabsf(pos.y - col.center.y);
    const float oz = hz - fabsf(pos.z - col.center.z);

    contact.hit = true;
    if (ox <= oy && ox <= oz) {
        contact.normal = { (pos.x >= col.center.x) ? 1.0f : -1.0f, 0.0f, 0.0f };
        contact.penetration = droneR + ox;
    } else if (oy <= oz) {
        contact.normal = { 0.0f, (pos.y >= col.center.y) ? 1.0f : -1.0f, 0.0f };
        contact.penetration = droneR + oy;
    } else {
        contact.normal = { 0.0f, 0.0f, (pos.z >= col.center.z) ? 1.0f : -1.0f };
        contact.penetration = droneR + oz;
    }
    return contact;
}

CollisionContact collideCylinder(Vector3 pos, float droneR, const ArenaCollider& col)
{
    CollisionContact contact;
    const float cylR = std::max(0.01f, col.halfExtents.x);
    const float hy   = std::max(0.01f, col.halfExtents.y);

    const float dx = pos.x - col.center.x;
    const float dz = pos.z - col.center.z;
    const float horizDistSq = dx * dx + dz * dz;
    const float dy = pos.y - col.center.y;

    const bool insideHoriz = horizDistSq <= cylR * cylR;
    const bool insideVert  = fabsf(dy) <= hy;

    if (insideHoriz && insideVert) {
        const float horizDist = sqrtf(horizDistSq);
        const float radialOverlap = cylR - horizDist;
        const float vertOverlap = hy - fabsf(dy);

        contact.hit = true;
        if (vertOverlap < radialOverlap) {
            contact.normal = { 0.0f, (dy >= 0.0f) ? 1.0f : -1.0f, 0.0f };
            contact.penetration = droneR + vertOverlap;
        } else {
            contact.normal = (horizDist > 1e-5f)
                ? Vector3{ dx / horizDist, 0.0f, dz / horizDist }
                : Vector3{ 1.0f, 0.0f, 0.0f };
            contact.penetration = droneR + radialOverlap;
        }
        return contact;
    }

    Vector3 closest = { pos.x, Clamp(pos.y, col.center.y - hy, col.center.y + hy), pos.z };
    if (!insideHoriz) {
        const float horizDist = sqrtf(horizDistSq);
        closest.x = col.center.x + dx * (cylR / horizDist);
        closest.z = col.center.z + dz * (cylR / horizDist);
    }

    const Vector3 delta = Vector3Subtract(pos, closest);
    const float distSq = Vector3LengthSqr(delta);
    if (distSq >= droneR * droneR) {
        return contact;
    }

    contact.hit = true;
    if (distSq > 1e-8f) {
        const float dist = sqrtf(distSq);
        contact.normal = Vector3Scale(delta, 1.0f / dist);
        contact.penetration = droneR - dist;
    } else {
        contact.normal = { 0.0f, (dy >= 0.0f) ? 1.0f : -1.0f, 0.0f };
        contact.penetration = droneR;
    }
    return contact;
}

void resolveCollider(DroneState& state, float mass, float droneRadius, float damageMult, const ArenaCollider& col)
{
    if (!col.solid) {
        return;
    }

    CollisionContact contact;
    switch (col.shape) {
        case ColliderShape::SPHERE:
            contact = collideSphere(state.position, droneRadius, col);
            break;
        case ColliderShape::BOX:
            contact = collideBox(state.position, droneRadius, col);
            break;
        case ColliderShape::CYLINDER:
            contact = collideCylinder(state.position, droneRadius, col);
            break;
    }

    if (!contact.hit || contact.penetration <= 0.0f) {
        return;
    }

    state.position = Vector3Add(state.position, Vector3Scale(contact.normal, contact.penetration));

    const float vn = Vector3DotProduct(state.velocity, contact.normal);
    if (vn >= 0.0f) {
        return;
    }

    const float impactSpeed = -vn;
    const float restitution = (impactSpeed > 1.5f) ? 0.28f : 0.05f;
    state.velocity = Vector3Subtract(
        state.velocity,
        Vector3Scale(contact.normal, (1.0f + restitution) * vn));

    // Tangential surface friction on bounce/scrape
    const Vector3 normVel = Vector3Scale(contact.normal, Vector3DotProduct(state.velocity, contact.normal));
    const Vector3 tangVel = Vector3Subtract(state.velocity, normVel);
    state.velocity = Vector3Add(normVel, Vector3Scale(tangVel, 0.92f));

    if (impactSpeed > 1.2f) {
        state.impactImpulse += impactSpeed * mass;
        state.angularVel = Vector3Scale(state.angularVel, 0.75f);
    }
    if (impactSpeed > 3.0f) {
        const float damage = (impactSpeed - 3.0f) * 5.0f * std::max(0.0f, damageMult);
        state.hullPct = std::max(0.0f, state.hullPct - damage);
    }
}

struct AeroParams {
    float mass = 0.085f;
    float maxThrustN = 2.0f;
    float agility = 1.0f;
    float dragBase = 0.48f;
    float maxSpeed = 18.0f;
    float collective = 0.0f;
    float pitchMix = 0.0f;
    float rollMix = 0.0f;
    float yawMix = 0.0f;
    float groundY = 0.0f;
    float surfaceY = 0.0f;
    float groundEffectHeight = 0.90f;
    float maxCushionBoost = 0.24f;
    bool overWater = false;
    Vector3 localWind = { 0.0f, 0.0f, 0.0f };
};

struct AeroDiagnostics {
    float thrustNewtons = 0.0f;
    float gForce = 1.0f;
};

RigidDeriv evalDeriv(const RigidState& s, const AeroParams& p, AeroDiagnostics* outDiag = nullptr)
{
    RigidDeriv d{};

    // Renormalize stage quaternion and clamp effective angular velocity
    const Quaternion q = sanitizeUnitQuaternion(s.ori);
    const Vector3 angVel = clampAngularRate(s.angVel);

    // Re-evaluate body axes from stage quaternion
    const Vector3 droneFwd   = Vector3RotateByQuaternion(Vector3{ 0.0f,  0.0f, -1.0f }, q);
    const Vector3 droneRight = Vector3RotateByQuaternion(Vector3{ 1.0f,  0.0f,  0.0f }, q);
    const Vector3 droneUp    = Vector3RotateByQuaternion(Vector3{ 0.0f,  1.0f,  0.0f }, q);

    d.dPos = s.vel;

    // Exact body-frame quaternion kinematics matching orientation = orientation * dq
    const Quaternion omegaQ = { angVel.x, angVel.y, angVel.z, 0.0f };
    d.dOri = QuaternionScale(QuaternionMultiply(q, omegaQ), 0.5f);

    // Ground / Water cushion effect (+16% land, +24% sea water groundY < 0.05f)
    const float agl = std::max(0.0f, s.pos.y - p.surfaceY);
    float groundEffectMult = 1.0f;
    if (agl < p.groundEffectHeight && droneUp.y > 0.2f) {
        const float ratio = 1.0f - (agl / p.groundEffectHeight);
        groundEffectMult = 1.0f + p.maxCushionBoost * ratio * ratio;
    }

    // Decompose relative airflow (airVel = vel - localWind) into body frame
    const Vector3 airVel = Vector3Subtract(s.vel, p.localWind);
    const float vFwd      = Vector3DotProduct(airVel, droneFwd);
    const float vRight    = Vector3DotProduct(airVel, droneRight);
    const float vUp       = Vector3DotProduct(airVel, droneUp);
    const float vPlanarSq = vFwd * vFwd + vRight * vRight;
    const float vPlanar   = sqrtf(vPlanarSq);
    const float airSpeed  = sqrtf(vPlanarSq + vUp * vUp);

    // Effective Translational Lift (ETL): ~+6% thrust bonus near 8-16 m/s horizontal rotor airflow
    const float etlMult = 1.0f + 0.064f * (vPlanarSq / (vPlanarSq + 12.25f));

    const float thrustN = p.collective * p.maxThrustN * groundEffectMult * etlMult;
    const Vector3 thrustAccel = Vector3Scale(droneUp, thrustN / p.mass);
    const Vector3 gravityAccel = { 0.0f, -kGravity, 0.0f };

    // Anisotropic rotor H-force (in-plane momentum drag) + directional parasitic airframe drag
    const float rotorActivity = (p.collective > 1e-4f)
        ? (0.25f + 0.75f * p.collective)
        : 0.0f;
    const float kHForce = p.dragBase * 0.28f * rotorActivity;

    const float kLinFwd   = p.dragBase * 0.24f + kHForce;
    const float kLinRight = p.dragBase * 0.34f + kHForce;
    const float kLinUp    = p.dragBase * 0.52f;

    const float kQuadBase  = (p.dragBase * 1.8f) / std::max(4.0f, p.maxSpeed);
    const float kQuadFwd   = kQuadBase * 0.78f;
    const float kQuadRight = kQuadBase * 1.02f;
    const float kQuadUp    = kQuadBase * 1.25f;

    const float aDragFwd   = -(kLinFwd   + kQuadFwd   * airSpeed) * vFwd;
    const float aDragRight = -(kLinRight + kQuadRight * airSpeed) * vRight;
    const float aDragUp    = -(kLinUp    + kQuadUp    * airSpeed) * vUp;

    const Vector3 dragAccel = Vector3Add(
        Vector3Add(Vector3Scale(droneFwd, aDragFwd), Vector3Scale(droneRight, aDragRight)),
        Vector3Scale(droneUp, aDragUp));

    // Hydroplane spray cushion & water-skim buoyancy over sea water
    Vector3 hydroAccel = { 0.0f, 0.0f, 0.0f };
    const float waterRelY = s.pos.y - p.surfaceY;
    const float horizSpeed = sqrtf(s.vel.x * s.vel.x + s.vel.z * s.vel.z);
    if (p.overWater && waterRelY <= 0.14f &&
        (horizSpeed > 1.2f || s.vel.y < -0.5f || waterRelY < 0.0f)) {
        const float skimFactor = 1.0f - Clamp(waterRelY / 0.14f, 0.0f, 1.0f);
        const float submergeBoost = (waterRelY < 0.0f)
            ? Clamp(-waterRelY * 12.0f, 0.0f, 2.5f) * kGravity
            : 0.0f;
        hydroAccel.y = 2.2f * skimFactor + submergeBoost;
    }

    const Vector3 specificForce = Vector3Add(Vector3Add(thrustAccel, dragAccel), hydroAccel);
    d.dVel = Vector3Add(specificForce, gravityAccel);

    // Blade-flapping pitch-up / roll-back restoring torque during high-speed rotor airflow
    const float flapGain = kFlap * rotorActivity * (1.0f + 0.025f * vPlanar);
    const float flapPitchTorque = flapGain * vFwd;
    const float flapRollTorque  = flapGain * vRight;

    // Weathercock yaw damping & gentle forward-flight sideslip weathervane restoring torque
    const float weathercockYawDamp = kWeathercockYawDamp * vPlanar;
    const float fwdAlignWeight = Clamp(vFwd / (vPlanar + 2.0f), 0.0f, 1.0f);
    const float weathercockAlignTorque = -kWeathercockAlign * fwdAlignWeight * vRight;

    Vector3 angAccel = {
        p.pitchMix * (kPitchRollAuthority * p.agility) - angVel.x * 1.2f + flapPitchTorque,
        p.yawMix   * (kYawAuthority       * p.agility) - angVel.y * (1.5f + weathercockYawDamp) + weathercockAlignTorque,
        p.rollMix  * (kPitchRollAuthority * p.agility) - angVel.z * 1.2f + flapRollTorque
    };

    // Prevent angular acceleration from driving rate beyond kMaxAngVel inside RK4 stages
    const float rawAngSpeedSq = Vector3LengthSqr(s.angVel);
    if (rawAngSpeedSq >= kMaxAngVel * kMaxAngVel) {
        const float rawAngSpeed = sqrtf(rawAngSpeedSq);
        const Vector3 rateDir = Vector3Scale(s.angVel, 1.0f / rawAngSpeed);
        const float radialAccel = Vector3DotProduct(angAccel, rateDir);
        if (radialAccel > 0.0f) {
            angAccel = Vector3Subtract(angAccel, Vector3Scale(rateDir, radialAccel));
        }
    }
    d.dAngVel = angAccel;

    if (outDiag) {
        outDiag->thrustNewtons = thrustN;
        outDiag->gForce = Vector3Length(specificForce) / kGravity;
    }

    return d;
}

RigidState addScaledState(const RigidState& base, const RigidDeriv& k, float dtScale)
{
    RigidState out;
    out.pos    = Vector3Add(base.pos, Vector3Scale(k.dPos, dtScale));
    out.vel    = Vector3Add(base.vel, Vector3Scale(k.dVel, dtScale));
    out.ori    = sanitizeUnitQuaternion(QuaternionAdd(base.ori, QuaternionScale(k.dOri, dtScale)));
    out.angVel = Vector3Add(base.angVel, Vector3Scale(k.dAngVel, dtScale));
    return out;
}

RigidState stepRigidRK4(const RigidState& s0, const AeroParams& p, float h)
{
    const float halfH = 0.5f * h;
    const float sixthH = h / 6.0f;

    RigidState s1 = s0;
    s1.ori = sanitizeUnitQuaternion(s1.ori);
    const RigidDeriv k1 = evalDeriv(s1, p);

    const RigidState s2 = addScaledState(s1, k1, halfH);
    const RigidDeriv k2 = evalDeriv(s2, p);

    const RigidState s3 = addScaledState(s1, k2, halfH);
    const RigidDeriv k3 = evalDeriv(s3, p);

    const RigidState s4 = addScaledState(s1, k3, h);
    const RigidDeriv k4 = evalDeriv(s4, p);

    const Vector3 sumPos = Vector3Add(
        Vector3Add(k1.dPos, k4.dPos),
        Vector3Scale(Vector3Add(k2.dPos, k3.dPos), 2.0f));
    const Vector3 sumVel = Vector3Add(
        Vector3Add(k1.dVel, k4.dVel),
        Vector3Scale(Vector3Add(k2.dVel, k3.dVel), 2.0f));
    const Quaternion sumOri = QuaternionAdd(
        QuaternionAdd(k1.dOri, k4.dOri),
        QuaternionScale(QuaternionAdd(k2.dOri, k3.dOri), 2.0f));
    const Vector3 sumAngVel = Vector3Add(
        Vector3Add(k1.dAngVel, k4.dAngVel),
        Vector3Scale(Vector3Add(k2.dAngVel, k3.dAngVel), 2.0f));

    RigidState next;
    next.pos    = Vector3Add(s1.pos, Vector3Scale(sumPos, sixthH));
    next.vel    = Vector3Add(s1.vel, Vector3Scale(sumVel, sixthH));
    next.ori    = sanitizeUnitQuaternion(QuaternionAdd(s1.ori, QuaternionScale(sumOri, sixthH)));
    next.angVel = clampAngularRate(Vector3Add(s1.angVel, Vector3Scale(sumAngVel, sixthH)));
    return next;
}

void settleOrientationLevel(DroneState& state, float rateHz, float dt)
{
    updateEulerFromOrientation(state);
    const Quaternion levelQ = QuaternionFromAxisAngle(Vector3{ 0.0f, 1.0f, 0.0f }, state.yaw);
    const float blend = 1.0f - expf(-rateHz * dt);
    state.orientation = sanitizeUnitQuaternion(QuaternionNlerp(state.orientation, levelQ, blend));
    updateEulerFromOrientation(state);
}

void resolveGroundAndWater(DroneState& state,
                           const AeroParams& p,
                           float hoverDuty,
                           float safeDamageMult,
                           float subDt)
{
    if (p.overWater && state.position.y <= p.surfaceY + 0.14f) {
        const float curHoriz = sqrtf(state.velocity.x * state.velocity.x + state.velocity.z * state.velocity.z);
        if (curHoriz > 1.2f || state.position.y <= p.surfaceY) {
            const float sprayDamp = expf(-2.4f * subDt);
            state.velocity.x *= sprayDamp;
            state.velocity.z *= sprayDamp;
        }

        if (state.position.y <= p.surfaceY) {
            const float downwardSpeed = -state.velocity.y;
            state.position.y = p.surfaceY;

            const bool skimmingBounce = (downwardSpeed > 0.65f) ||
                                        (curHoriz > 2.5f && downwardSpeed > 0.25f);
            if (skimmingBounce) {
                if (downwardSpeed > 1.8f) {
                    state.impactImpulse += downwardSpeed * p.mass * 0.45f;
                }
                if (downwardSpeed > 5.5f) {
                    const float gentleDmg = (downwardSpeed - 5.5f) * 2.2f * safeDamageMult;
                    state.hullPct = std::max(0.0f, state.hullPct - gentleDmg);
                }
                state.velocity.y = std::min(3.8f, downwardSpeed * 0.42f + 0.55f);
                state.grounded = false;
            } else {
                if (downwardSpeed > 0.0f) {
                    state.velocity.y = 0.0f;
                }
                if (curHoriz <= 1.2f) {
                    const float idleDamp = expf(-10.0f * subDt);
                    state.velocity.x *= idleDamp;
                    state.velocity.z *= idleDamp;
                }
                state.angularVel = Vector3Scale(state.angularVel, expf(-10.0f * subDt));
                settleOrientationLevel(state, 10.0f, subDt);
                state.grounded = true;
            }
        } else {
            state.grounded = false;
        }
    } else if (state.position.y <= p.surfaceY) {
        const float downwardSpeed = -state.velocity.y;
        state.position.y = p.surfaceY;

        if (downwardSpeed > 0.0f) {
            if (downwardSpeed > 3.5f) {
                state.impactImpulse += downwardSpeed * p.mass;
                const float dmg = (downwardSpeed - 3.5f) * 6.5f * safeDamageMult;
                state.hullPct = std::max(0.0f, state.hullPct - dmg);
                state.velocity.y = downwardSpeed * 0.22f;
            } else {
                state.velocity.y = 0.0f;
            }
        }

        const float skidFriction = expf(-10.0f * subDt);
        state.velocity.x *= skidFriction;
        state.velocity.z *= skidFriction;
        state.angularVel = Vector3Scale(state.angularVel, expf(-12.0f * subDt));
        settleOrientationLevel(state, 10.0f, subDt);
        state.grounded = true;
    } else {
        state.grounded = (state.position.y <= p.surfaceY + 0.06f &&
                          state.velocity.y <= 0.1f &&
                          p.collective <= hoverDuty * 0.8f);
    }
}

template <typename ResolveCollidersFn>
void stepDroneImpl(DroneState& state,
                   const DroneSpec& spec,
                   const MotorMix& mix,
                   float dt,
                   float groundY,
                   Vector3 localWind,
                   float damageMult,
                   ResolveCollidersFn&& resolveColliders)
{
    state.impactImpulse = 0.0f;
    state.motors = mix;

    if (dt <= 0.0f) {
        return;
    }
    const float safeDt = std::min(dt, 0.05f);
    const float safeDamageMult = std::max(0.0f, damageMult);

    state.orientation = sanitizeUnitQuaternion(state.orientation);
    state.angularVel  = clampAngularRate(state.angularVel);

    const float mass = std::max(0.01f, spec.massKg);
    const float maxThrustRatio = std::max(1.1f, spec.maxThrustRatio);
    const float hoverDuty = 1.0f / maxThrustRatio;
    const float droneRadius = std::max(0.15f, spec.collisionRadius);
    const bool overWater = (groundY < 0.05f);

    AeroParams params;
    params.mass = mass;
    params.maxThrustN = maxThrustRatio * mass * kGravity;
    params.agility = std::max(0.3f, spec.agility);
    params.dragBase = std::max(0.05f, spec.dragCoeff);
    params.maxSpeed = std::max(4.0f, spec.maxSpeedMps);
    params.groundY = groundY;
    params.overWater = overWater;
    params.surfaceY = overWater ? std::max(0.0f, groundY) : groundY;
    params.groundEffectHeight = overWater
        ? std::max(0.90f, spec.collisionRadius * 1.9f)
        : std::max(0.60f, spec.collisionRadius * 1.4f);
    params.maxCushionBoost = overWater ? 0.24f : 0.16f;
    params.localWind = localWind;

    // 1. Motor duties -> collective thrust & X-frame torques (cut if battery empty)
    const float d0 = Clamp(mix.duty[0], 0.0f, 1.0f);
    const float d1 = Clamp(mix.duty[1], 0.0f, 1.0f);
    const float d2 = Clamp(mix.duty[2], 0.0f, 1.0f);
    const float d3 = Clamp(mix.duty[3], 0.0f, 1.0f);

    const float mixCollective = 0.25f * (d0 + d1 + d2 + d3);
    const float mixPitch      = 0.25f * ((d0 + d1) - (d2 + d3));
    const float mixRoll       = 0.25f * ((d0 + d3) - (d1 + d2));
    const float mixYaw        = 0.25f * ((d1 + d3) - (d0 + d2));

    // 2. Sub-stepping (<= 1/120s, max 4 substeps) for rock-solid 20-30 FPS stability
    const int numSubsteps = std::clamp(
        static_cast<int>(std::ceil(safeDt / kMaxSubDt - 1e-5f)),
        1,
        kMaxSubsteps);
    const float subDt = safeDt / static_cast<float>(numSubsteps);
    const float batteryDrainCoeff = std::max(0.0f, spec.batteryDrainPerSec) / hoverDuty;
    const float clampedAvgDuty = Clamp(mix.averageDuty, 0.0f, 1.0f);

    for (int stepIdx = 0; stepIdx < numSubsteps; ++stepIdx) {
        const bool hasBattery = (state.batteryPct > 0.0f);
        if (hasBattery) {
            params.collective = mixCollective;
            params.pitchMix   = mixPitch;
            params.rollMix    = mixRoll;
            params.yawMix     = mixYaw;
            const float drainRate = clampedAvgDuty * batteryDrainCoeff;
            state.batteryPct = std::max(0.0f, state.batteryPct - drainRate * subDt);
        } else {
            params.collective = 0.0f;
            params.pitchMix   = 0.0f;
            params.rollMix    = 0.0f;
            params.yawMix     = 0.0f;
        }

        // Classical 4-stage RK4 integration of 13-DOF rigid-body state
        const RigidState rigidIn{ state.position, state.velocity, state.orientation, state.angularVel };
        const RigidState rigidOut = stepRigidRK4(rigidIn, params, subDt);

        state.position    = rigidOut.pos;
        state.velocity    = rigidOut.vel;
        state.orientation = rigidOut.ori;
        state.angularVel  = rigidOut.angVel;

        // Post-step collider resolution (BOX, CYLINDER, SPHERE)
        resolveColliders(droneRadius, mass, safeDamageMult);

        // Post-step water-skim buoyancy/splashdown vs solid terrain bounce/damage
        resolveGroundAndWater(state, params, hoverDuty, safeDamageMult, subDt);
    }

    // 3. Telemetry update from final aerodynamic state
    const RigidState finalRigid{ state.position, state.velocity, state.orientation, state.angularVel };
    AeroDiagnostics diag{};
    (void)evalDeriv(finalRigid, params, &diag);

    state.rotorRpmFactor = Clamp(params.collective, 0.0f, 1.0f);
    state.thrustNewtons  = diag.thrustNewtons;
    state.gForce         = state.grounded ? std::max(1.0f, diag.gForce) : diag.gForce;
    updateEulerFromOrientation(state);
}

} // namespace

void PhysicsEngine::setWind(Vector3 windMps)
{
    wind_ = windMps;
}

Vector3 PhysicsEngine::getWind() const
{
    return wind_;
}

void PhysicsEngine::stepDrone(DroneState& state,
                              const DroneSpec& spec,
                              const MotorMix& mix,
                              const std::vector<ArenaCollider>& colliders,
                              float dt,
                              float groundY)
{
    stepDroneImpl(state, spec, mix, dt, groundY, wind_, 1.0f,
                  [&](float droneRadius, float mass, float damageMult) {
                      for (const ArenaCollider& col : colliders) {
                          resolveCollider(state, mass, droneRadius, damageMult, col);
                      }
                  });
}

void PhysicsEngine::stepDrone(DroneState& state,
                              const DroneSpec& spec,
                              const MotorMix& mix,
                              const std::vector<const ArenaCollider*>& colliders,
                              float dt,
                              float groundY,
                              Vector3 localWind,
                              float damageMult)
{
    stepDroneImpl(state, spec, mix, dt, groundY, localWind, damageMult,
                  [&](float droneRadius, float mass, float dmgMult) {
                      for (const ArenaCollider* col : colliders) {
                          if (col) {
                              resolveCollider(state, mass, droneRadius, dmgMult, *col);
                          }
                      }
                  });
}

} // namespace quad

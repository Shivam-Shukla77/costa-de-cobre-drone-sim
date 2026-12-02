#include "engine/control_engine.hpp"

#include <raymath.h>
#include <algorithm>
#include <cmath>

namespace quad {
namespace {

constexpr float kGravity = 9.81f;
constexpr float kIdleDuty = 0.12f;
constexpr float kMinFlightDuty = 0.08f;
constexpr float kPitchRollAuthority = 55.0f; // Must match PhysicsEngine rotational authority
constexpr float kYawAuthority = 30.0f;

void clearAxisStates(ControllerState& ctrl)
{
    ctrl.rollState = PidAxisState{};
    ctrl.pitchState = PidAxisState{};
    ctrl.yawState = PidAxisState{};
    ctrl.altState = PidAxisState{};
}

Quaternion sanitizeUnitQuaternion(Quaternion q)
{
    float lenSq = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    if (lenSq < 1e-8f) {
        return QuaternionIdentity();
    }
    return QuaternionNormalize(q);
}

void computeYawHorizBasis(float yaw, Vector3& outFwd, Vector3& outRight)
{
    const float s = sinf(yaw);
    const float c = cosf(yaw);
    outFwd   = { -s, 0.0f, -c };
    outRight = {  c, 0.0f, -s };
}

Vector3 computeBodyAttitudeError(const Quaternion& orientation,
                                 float currentYaw,
                                 float targetPitchRad,
                                 float targetRollRad)
{
    Quaternion currQ = sanitizeUnitQuaternion(orientation);
    Quaternion yawQ = QuaternionFromAxisAngle(Vector3{ 0.0f, 1.0f, 0.0f }, currentYaw);
    Quaternion tiltQ = QuaternionFromEuler(targetPitchRad, 0.0f, targetRollRad);
    Quaternion targetQ = QuaternionNormalize(QuaternionMultiply(yawQ, tiltQ));

    Quaternion errQ = QuaternionMultiply(QuaternionInvert(currQ), targetQ);
    if (errQ.w < 0.0f) {
        errQ = QuaternionScale(errQ, -1.0f);
    }

    Vector3 v = { errQ.x, errQ.y, errQ.z };
    float vLen = Vector3Length(v);
    if (vLen <= 1e-6f) {
        return Vector3{ 0.0f, 0.0f, 0.0f };
    }

    // Use atan2f instead of acosf to prevent NaNs when errQ.w rounds slightly past 1.0
    float angle = 2.0f * atan2f(vLen, Clamp(errQ.w, 0.0f, 1.0f));
    return Vector3Scale(v, angle / vLen);
}

float stepRatePid(const PidGains& gains,
                  PidAxisState& axis,
                  float desiredRate,
                  float currentRate,
                  float dt,
                  bool allowIntegral)
{
    const float rateError = desiredRate - currentRate;
    if (allowIntegral && dt > 0.0f) {
        axis.integral = Clamp(axis.integral + rateError * dt,
                              -gains.maxIntegral,
                              gains.maxIntegral);
    }

    // Derivative-on-measurement avoids stick D-kick; clamped to suppress collision spikes
    float dMeas = 0.0f;
    if (dt > 1e-5f) {
        dMeas = Clamp((currentRate - axis.prevError) / dt, -60.0f, 60.0f);
    }
    axis.prevError = currentRate;

    return gains.kp * rateError + gains.ki * axis.integral - (0.06f * gains.kd) * dMeas;
}

float computeManualThrottle(float throttleIn, float hoverDuty, bool boost)
{
    const float t = Clamp(throttleIn, -1.0f, 1.0f);
    const float centerDuty = Clamp(hoverDuty * 0.88f, kMinFlightDuty, 0.75f);
    const float maxDuty = boost ? 1.0f : 0.90f;

    float base = (t >= 0.0f)
        ? Lerp(centerDuty, maxDuty, t)
        : Lerp(centerDuty, kMinFlightDuty, -t);

    if (boost) {
        base = std::min(1.0f, base + 0.08f);
    }
    return Clamp(base, kMinFlightDuty, 1.0f);
}

MotorMix mixAndDesaturateMotors(float baseThrottle, float uPitch, float uRoll, float uYaw)
{
    // X-frame order: [0]=FR (+p, +r, -y), [1]=FL (+p, -r, +y), [2]=RL (-p, -r, -y), [3]=RR (-p, +r, +y)
    std::array<float, 4> d = {
        uPitch + uRoll - uYaw,
        uPitch - uRoll + uYaw,
       -uPitch - uRoll - uYaw,
       -uPitch + uRoll + uYaw
    };

    float minDiff = d[0];
    float maxDiff = d[0];
    for (int i = 1; i < 4; ++i) {
        minDiff = std::min(minDiff, d[i]);
        maxDiff = std::max(maxDiff, d[i]);
    }

    // Preserve attitude proportions if total differential spread exceeds [0..1]
    const float span = maxDiff - minDiff;
    if (span > 1.0f) {
        const float invSpan = 1.0f / span;
        for (float& val : d) {
            val *= invSpan;
        }
    }

    std::array<float, 4> m{};
    float minM = 1e9f;
    float maxM = -1e9f;
    for (int i = 0; i < 4; ++i) {
        m[i] = baseThrottle + d[i];
        minM = std::min(minM, m[i]);
        maxM = std::max(maxM, m[i]);
    }

    // Airmode-style collective shift keeps attitude control alive near throttle limits
    if (maxM > 1.0f) {
        const float shift = maxM - 1.0f;
        for (float& val : m) {
            val -= shift;
        }
    } else if (minM < 0.0f) {
        const float shift = -minM;
        for (float& val : m) {
            val += shift;
        }
    }

    MotorMix out;
    float sum = 0.0f;
    for (int i = 0; i < 4; ++i) {
        out.duty[i] = Clamp(m[i], 0.0f, 1.0f);
        sum += out.duty[i];
    }
    out.averageDuty = sum * 0.25f;
    return out;
}

} // namespace

MotorMix ControlEngine::updatePlayerControl(DroneState& state,
                                            const DroneSpec& spec,
                                            const ControlInput& input,
                                            float dt)
{
    MotorMix mix;
    const float safeDt = Clamp(dt, 0.0f, 0.05f);
    ControllerState& ctrl = state.ctrl;

    // Disarmed or depleted battery: cut all motors and keep targets synced
    if (state.mode == FlightMode::DISARMED || !state.armed || state.batteryPct <= 0.0f) {
        clearAxisStates(ctrl);
        ctrl.targetRollRad = 0.0f;
        ctrl.targetPitchRad = 0.0f;
        ctrl.targetYawRate = 0.0f;
        ctrl.targetAltitude = state.position.y;
        state.motors = mix;
        return mix;
    }

    const float agility = std::max(0.3f, spec.agility);
    const float maxThrustRatio = std::max(1.1f, spec.maxThrustRatio);
    const float hoverDuty = 1.0f / maxThrustRatio;
    const float maxThrustAccel = maxThrustRatio * kGravity;

    const float throttleIn = Clamp(input.throttle, -1.0f, 1.0f);
    const float pitchIn    = Clamp(input.pitch, -1.0f, 1.0f);
    const float rollIn     = Clamp(input.roll, -1.0f, 1.0f);
    const float yawIn      = Clamp(input.yaw, -1.0f, 1.0f);

    const bool isAltHoldMode = (state.mode == FlightMode::STABILIZE_HOVER ||
                                state.mode == FlightMode::AI_PATROL);
    const bool isAcroMode = (state.mode == FlightMode::ACRO_RATE);
    const bool idleGrounded = state.grounded && throttleIn <= 0.05f && !input.boost;

    // 1. Compute collective base throttle
    float baseThrottle = kIdleDuty;
    if (idleGrounded) {
        baseThrottle = kIdleDuty;
        ctrl.targetAltitude = state.position.y;
        ctrl.altState.integral = 0.0f;
    } else if (isAltHoldMode) {
        const float maxClimbSpeed = 5.5f * (input.boost ? 1.45f : 1.0f);
        const float desiredClimbVel = (fabsf(throttleIn) > 0.02f) ? (throttleIn * maxClimbSpeed) : 0.0f;

        if (fabsf(throttleIn) > 0.02f && safeDt > 0.0f) {
            ctrl.targetAltitude += desiredClimbVel * safeDt;
            const float maxLead = 0.45f + 0.16f * fabsf(desiredClimbVel);
            ctrl.targetAltitude = Clamp(ctrl.targetAltitude,
                                        std::max(0.0f, state.position.y - maxLead),
                                        state.position.y + maxLead);
        }

        const float altError = ctrl.targetAltitude - state.position.y;
        const float pTerm = (fabsf(throttleIn) > 0.02f)
            ? Clamp(ctrl.altPid.kp * altError, -3.5f, 3.5f)
            : (ctrl.altPid.kp * altError);
        const float dTerm = ctrl.altPid.kd * (desiredClimbVel - state.velocity.y);
        const float pdAccel = kGravity + pTerm + dTerm;

        const Quaternion q = sanitizeUnitQuaternion(state.orientation);
        const Vector3 droneUp = Vector3RotateByQuaternion(Vector3{ 0.0f, 1.0f, 0.0f }, q);
        const float cosTilt = std::max(0.35f, droneUp.y);

        // Conditional anti-windup: only integrate steady-state trim once near hover
        const float preAccel = (pdAccel + ctrl.altPid.ki * ctrl.altState.integral) / cosTilt;
        const float preThrottle = preAccel / maxThrustAccel;
        if (safeDt > 0.0f &&
            fabsf(throttleIn) <= 0.05f &&
            fabsf(altError) < 0.40f &&
            fabsf(state.velocity.y) < 0.50f &&
            ((preThrottle > kMinFlightDuty && preThrottle < 1.0f) ||
             (preThrottle <= kMinFlightDuty && altError > 0.0f) ||
             (preThrottle >= 1.0f && altError < 0.0f))) {
            ctrl.altState.integral = Clamp(ctrl.altState.integral + altError * safeDt,
                                           -ctrl.altPid.maxIntegral,
                                           ctrl.altPid.maxIntegral);
        }
        ctrl.altState.prevError = altError;

        const float desiredUpAccel = pdAccel + ctrl.altPid.ki * ctrl.altState.integral;
        const float totalThrustAccel = std::max(0.0f, desiredUpAccel / cosTilt);
        baseThrottle = Clamp(totalThrustAccel / maxThrustAccel, kMinFlightDuty, 1.0f);
    } else {
        // SPORT_ANGLE and ACRO_RATE: keep targetAltitude synced for seamless switch to STABILIZE_HOVER
        ctrl.targetAltitude = state.position.y;
        ctrl.altState = PidAxisState{};
        baseThrottle = computeManualThrottle(throttleIn, hoverDuty, input.boost);
    }

    // 2. Compute desired body angular rates (outer attitude loop or direct acro rate)
    float desiredPitchRate = 0.0f;
    float desiredRollRate  = 0.0f;
    float desiredYawRate   = 0.0f;

    if (idleGrounded) {
        ctrl.targetPitchRad = 0.0f;
        ctrl.targetRollRad = 0.0f;
        ctrl.targetYawRate = 0.0f;
        // Gently keep level while idling on ground without fighting skids
        for (int i = 0; i < 4; ++i) {
            mix.duty[i] = kIdleDuty;
        }
        mix.averageDuty = kIdleDuty;
        mix.animSpeedMultiplier = 4.0f + 2.0f * std::max(0.0f, throttleIn);
        clearAxisStates(ctrl);
        state.motors = mix;
        return mix;
    }

    if (isAcroMode) {
        const float maxAcroRate = (6.8f * agility) * (input.boost ? 1.25f : 1.0f);
        const float maxYawRate  = (4.6f * agility) * (input.boost ? 1.20f : 1.0f);
        if (input.brake) {
            desiredPitchRate = 0.0f;
            desiredRollRate = 0.0f;
            desiredYawRate = 0.0f;
        } else {
            desiredPitchRate = pitchIn * maxAcroRate;
            desiredRollRate  = rollIn * maxAcroRate;
            desiredYawRate   = yawIn * maxYawRate;
        }
        ctrl.targetPitchRad = state.pitch;
        ctrl.targetRollRad = state.roll;
        ctrl.targetYawRate = desiredYawRate;
    } else {
        // Angle modes: STABILIZE_HOVER, AI_PATROL, SPORT_ANGLE
        float maxTilt = input.boost ? 0.78f : 0.50f; // ~29 deg normal, ~45 deg boost/overdrive
        float outerScale = input.boost ? 1.12f : 0.85f;
        float maxYawRate = 2.6f * agility;

        if (state.mode == FlightMode::SPORT_ANGLE) {
            maxTilt = input.boost ? 1.04f : 0.82f; // ~47-60 deg snappy sport tilt
            outerScale = input.boost ? 1.12f : 1.05f;
            maxYawRate = 3.6f * agility * (input.boost ? 1.12f : 1.0f);
        }

        if (input.brake && !state.grounded) {
            Vector3 fwdHoriz{};
            Vector3 rightHoriz{};
            computeYawHorizBasis(state.yaw, fwdHoriz, rightHoriz);
            const Vector3 vHoriz = { state.velocity.x, 0.0f, state.velocity.z };
            const float vFwd = Vector3DotProduct(vHoriz, fwdHoriz);
            const float vRight = Vector3DotProduct(vHoriz, rightHoriz);
            ctrl.targetPitchRad = Clamp(vFwd * 0.14f, -maxTilt, maxTilt);
            ctrl.targetRollRad  = Clamp(vRight * 0.14f, -maxTilt, maxTilt);
            ctrl.targetYawRate  = yawIn * maxYawRate;
        } else {
            ctrl.targetPitchRad = pitchIn * maxTilt;
            ctrl.targetRollRad  = rollIn * maxTilt;
            ctrl.targetYawRate  = yawIn * maxYawRate;
        }

        const Vector3 angleErr = computeBodyAttitudeError(
            state.orientation, state.yaw, ctrl.targetPitchRad, ctrl.targetRollRad);

        const float maxTiltRate = (6.5f * agility) * (input.boost ? 1.15f : 1.0f);
        const float pitchOuterKp = Clamp(ctrl.pitchPid.kp * outerScale, 2.5f, 12.0f);
        const float rollOuterKp  = Clamp(ctrl.rollPid.kp * outerScale, 2.5f, 12.0f);

        desiredPitchRate = Clamp(pitchOuterKp * angleErr.x, -maxTiltRate, maxTiltRate);
        desiredRollRate  = Clamp(rollOuterKp * angleErr.z, -maxTiltRate, maxTiltRate);
        desiredYawRate   = ctrl.targetYawRate;
    }

    // 3. Inner angular rate PID loop -> angular acceleration commands -> normalized motor differentials
    const bool allowRateIntegral = !state.grounded;
    const float pitchAlphaCmd = stepRatePid(
        ctrl.pitchPid, ctrl.pitchState, desiredPitchRate, state.angularVel.x, safeDt, allowRateIntegral);
    const float yawAlphaCmd = stepRatePid(
        ctrl.yawPid, ctrl.yawState, desiredYawRate, state.angularVel.y, safeDt, allowRateIntegral);
    const float rollAlphaCmd = stepRatePid(
        ctrl.rollPid, ctrl.rollState, desiredRollRate, state.angularVel.z, safeDt, allowRateIntegral);

    const float prScale = 1.0f / (kPitchRollAuthority * agility);
    const float yScale  = 1.0f / (kYawAuthority * agility);

    const float uPitch = Clamp(pitchAlphaCmd * prScale, -0.45f, 0.45f);
    const float uRoll  = Clamp(rollAlphaCmd * prScale, -0.45f, 0.45f);
    const float uYaw   = Clamp(yawAlphaCmd * yScale, -0.35f, 0.35f);

    // 4. Mix and desaturate X-frame motors
    mix = mixAndDesaturateMotors(baseThrottle, uPitch, uRoll, uYaw);

    // 5. Animation speed multiplier: 0 disarmed, ~4 idle grounded, 10..20 flying/boosting
    if (state.grounded && baseThrottle <= kIdleDuty + 0.02f) {
        mix.animSpeedMultiplier = 4.0f + 2.0f * std::max(0.0f, throttleIn);
    } else {
        const float stickLoad = (fabsf(pitchIn) + fabsf(rollIn) + fabsf(yawIn)) * 1.15f;
        const float boostBonus = input.boost ? 2.5f : 0.0f;
        mix.animSpeedMultiplier = Clamp(10.0f + 7.2f * mix.averageDuty + stickLoad + boostBonus,
                                        10.0f,
                                        20.0f);
    }

    state.motors = mix;
    return mix;
}

ControlInput ControlEngine::computeAiWaypointControl(const AiDrone& ai, float dt, float minSafeAltY)
{
    (void)dt;
    ControlInput cmd;
    if (ai.waypoints.empty()) {
        return cmd;
    }

    const int wpCount = static_cast<int>(ai.waypoints.size());
    const int wpIdx = ((ai.currentWaypoint % wpCount) + wpCount) % wpCount;
    const Vector3 target = ai.waypoints[wpIdx];

    const Vector3 toTarget = Vector3Subtract(target, ai.state.position);
    const Vector3 horizToTarget = { toTarget.x, 0.0f, toTarget.z };
    const float horizDist = Vector3Length(horizToTarget);

    // Smooth horizontal velocity vector toward waypoint with deceleration near arrival
    const float maxCruise = std::clamp(ai.spec.maxSpeedMps * 0.65f, 4.5f, 12.5f);
    const float desiredSpeed = std::min(maxCruise, horizDist * 0.95f);
    const Vector3 desiredVelHoriz = (horizDist > 0.05f)
        ? Vector3Scale(horizToTarget, desiredSpeed / horizDist)
        : Vector3{ 0.0f, 0.0f, 0.0f };

    const Vector3 velErrWorld = {
        desiredVelHoriz.x - ai.state.velocity.x,
        0.0f,
        desiredVelHoriz.z - ai.state.velocity.z
    };

    Vector3 fwdHoriz{};
    Vector3 rightHoriz{};
    computeYawHorizBasis(ai.state.yaw, fwdHoriz, rightHoriz);

    const float errFwd = Vector3DotProduct(velErrWorld, fwdHoriz);
    const float errRight = Vector3DotProduct(velErrWorld, rightHoriz);

    const float clearanceErr = minSafeAltY - ai.state.position.y;
    const float horizScale = (clearanceErr > 2.0f) ? 0.55f : 1.0f;

    // ControlInput: pitch (-1 fwd .. +1 back), roll (-1 right .. +1 left)
    cmd.pitch = Clamp(-errFwd * 0.26f * horizScale, -0.85f, 0.85f);
    cmd.roll  = Clamp(-errRight * 0.26f * horizScale, -0.85f, 0.85f);

    // Smoothly orient nose toward next waypoint when separated horizontally
    if (horizDist > 1.0f) {
        const Vector3 dirHoriz = Vector3Scale(horizToTarget, 1.0f / horizDist);
        const float fwdProj = Vector3DotProduct(dirHoriz, fwdHoriz);
        const float rightProj = Vector3DotProduct(dirHoriz, rightHoriz);
        const float yawErr = atan2f(-rightProj, fwdProj);
        cmd.yaw = Clamp(yawErr * 1.15f, -0.85f, 0.85f);
    }

    // Track terrain-cleared altitude smoothly to climb cleanly over sloped Las Negras ridges
    const float desiredAltY = std::max(target.y, minSafeAltY);
    const float altDiff = desiredAltY - ai.state.ctrl.targetAltitude;
    float throttleCmd = Clamp(altDiff * 0.65f, -0.90f, 0.95f);
    if (clearanceErr > 0.25f) {
        throttleCmd = std::max(throttleCmd, Clamp(0.35f + clearanceErr * 0.35f, 0.35f, 1.0f));
    }
    cmd.throttle = throttleCmd;
    cmd.boost = (clearanceErr > 3.5f);

    return cmd;
}

void ControlEngine::resetController(DroneState& state)
{
    clearAxisStates(state.ctrl);
    state.ctrl.targetRollRad = 0.0f;
    state.ctrl.targetPitchRad = 0.0f;
    state.ctrl.targetYawRate = 0.0f;
    state.ctrl.targetAltitude = state.position.y;
    state.motors = MotorMix{};
    state.rotorRpmFactor = 0.0f;
    state.thrustNewtons = 0.0f;
}

void ControlEngine::applyPidPreset(ControllerState& ctrl, int presetIndex)
{
    switch (presetIndex) {
        case 1: // Race
            ctrl.rollPid  = PidGains{ 10.5f, 0.8f, 2.4f, 2.0f };
            ctrl.pitchPid = PidGains{ 10.5f, 0.8f, 2.4f, 2.0f };
            ctrl.yawPid   = PidGains{  7.5f, 0.5f, 1.1f, 1.5f };
            ctrl.altPid   = PidGains{  5.2f, 0.9f, 3.6f, 3.0f };
            break;

        case 2: // Smooth
            ctrl.rollPid  = PidGains{ 5.0f, 0.4f, 1.3f, 1.0f };
            ctrl.pitchPid = PidGains{ 5.0f, 0.4f, 1.3f, 1.0f };
            ctrl.yawPid   = PidGains{ 3.8f, 0.3f, 0.7f, 0.9f };
            ctrl.altPid   = PidGains{ 3.0f, 0.5f, 2.4f, 2.0f };
            break;

        case 0: // Balanced
        default:
            ctrl.rollPid  = PidGains{ 7.5f, 0.6f, 1.8f, 1.5f };
            ctrl.pitchPid = PidGains{ 7.5f, 0.6f, 1.8f, 1.5f };
            ctrl.yawPid   = PidGains{ 5.5f, 0.4f, 0.9f, 1.2f };
            ctrl.altPid   = PidGains{ 3.8f, 0.7f, 2.2f, 2.5f };
            break;
    }

    clearAxisStates(ctrl);
}

} // namespace quad

#include <raylib.h>
#include <raymath.h>
#include <r3d/r3d.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

struct Gate {
    Vector3 pos;
    float yawDeg;
    Color color;
};

int main() {
    const int screenW = 1280;
    const int screenH = 720;

    InitWindow(screenW, screenH, "DIY Perfboard Quadcopter V2 - Flyable r3d Simulator");
    SetTargetFPS(60);

    // Initialize r3d PBR pipeline (r3d 0.11.0 API)
    R3D_Init();
    R3D_SetAntiAliasingMode(NULL, R3D_ANTI_ALIASING_MODE_FXAA);

    R3D_Environment* env = R3D_GetEnvironment(NULL);
    env->background.color = Color{ 14, 18, 26, 255 };
    env->ambient.color = Color{ 48, 56, 74, 255 };
    env->ambient.energy = 1.1f;
    env->tonemap.mode = R3D_TONEMAP_ACES;

    // Load rigged V2 GLB model and Spin animation
    const float modelScale = 10.0f;
    R3D_Model quad = R3D_LoadModel("D:/3d moddeling/quadcopter.glb");
    R3D_AnimationLib quadAnims = R3D_LoadAnimationLib("D:/3d moddeling/quadcopter.glb");
    R3D_AnimationPlayer quadPlayer = R3D_LoadAnimationPlayer(quad.skeleton, quadAnims);
    const bool hasAnim = R3D_IsAnimationPlayerValid(quadPlayer) && quadAnims.count > 0;
    if (hasAnim) {
        R3D_SetAnimationLoop(&quadPlayer, 0, true);
        R3D_PlayAnimation(&quadPlayer, 0);
        R3D_SetAnimationSpeed(&quadPlayer, 0, 0.0f);
    }

    // Workbench studio arena meshes
    R3D_Mesh tableMesh = R3D_GenMeshPlane(40.0f, 40.0f, 1, 1);
    R3D_Material tableMat = R3D_GetDefaultMaterial();
    tableMat.albedo.color = Color{ 48, 52, 60, 255 };
    tableMat.orm.roughness = 0.72f;
    tableMat.orm.metalness = 0.05f;

    R3D_Mesh matMesh = R3D_GenMeshCube(3.2f, 0.02f, 2.4f);
    R3D_Material matMat = R3D_GetDefaultMaterial();
    matMat.albedo.color = Color{ 20, 22, 27, 255 };
    matMat.orm.roughness = 0.90f;

    R3D_Mesh padRing = R3D_GenMeshTorus(0.55f, 0.025f, 32, 12);
    R3D_Material padMat = R3D_GetDefaultMaterial();
    padMat.albedo.color = Color{ 235, 115, 25, 255 };
    padMat.emission.color = Color{ 235, 115, 25, 255 };
    padMat.emission.energy = 0.6f;

    R3D_Mesh gateMesh = R3D_GenMeshTorus(1.35f, 0.065f, 36, 14);
    R3D_Mesh pylonMesh = R3D_GenMeshCylinder(0.10f, 1.4f, 16);
    R3D_Material pylonMat = R3D_GetDefaultMaterial();
    pylonMat.albedo.color = Color{ 70, 78, 92, 255 };
    pylonMat.orm.roughness = 0.45f;
    pylonMat.orm.metalness = 0.6f;

    const Gate gates[] = {
        { Vector3{  0.0f, 1.8f, -5.5f },   0.0f, Color{ 0, 210, 255, 255 } },
        { Vector3{  5.5f, 2.6f, -9.0f }, -40.0f, Color{ 255, 130, 30, 255 } },
        { Vector3{  8.5f, 2.2f, -2.5f }, -90.0f, Color{ 80, 240, 140, 255 } },
        { Vector3{ -5.0f, 2.4f, -6.5f },  35.0f, Color{ 220, 90, 255, 255 } },
    };

    // Lighting
    R3D_Light keyLight = R3D_CreateDirLight(
        Vector3{ -0.45f, -1.0f, -0.35f },
        Color{ 255, 245, 230, 255 },
        2.6f
    );
    R3D_ShadowMap keyShadow = R3D_LoadShadowMap(R3D_LIGHT_DIR);
    keyShadow.softness = 2.0f;

    R3D_Light rimLight = R3D_CreateDirLight(
        Vector3{ 0.6f, -0.5f, 0.7f },
        Color{ 160, 200, 255, 255 },
        0.95f
    );

    // Quadcopter flight state
    const float groundY = 0.01f;
    Vector3 dronePos = Vector3{ 0.0f, groundY, 0.0f };
    Vector3 droneVel = Vector3{ 0.0f, 0.0f, 0.0f };
    float droneYaw = 0.0f;
    float dronePitch = 0.0f;
    float droneRoll = 0.0f;
    float rotorSpeed = 0.0f;

    bool armed = false;
    bool autoHover = true;
    bool chaseCam = true;

    // Orbit / chase camera state
    float camYaw = 0.35f;
    float camPitch = 0.38f;
    float camDist = 2.6f;
    Vector3 smoothCamPos = Vector3{ 1.0f, 1.1f, 2.3f };
    Vector3 smoothCamTarget = Vector3{ 0.0f, 0.25f, 0.0f };

    Camera3D cam = {};
    cam.up         = Vector3{ 0.0f, 1.0f, 0.0f };
    cam.fovy       = 50.0f;
    cam.projection = CAMERA_PERSPECTIVE;

    while (!WindowShouldClose()) {
        float dt = std::min(GetFrameTime(), 0.05f);

        // Toggle modes
        if (IsKeyPressed(KEY_H)) autoHover = !autoHover;
        if (IsKeyPressed(KEY_F)) {
            chaseCam = !chaseCam;
            if (chaseCam) {
                camYaw = 0.0f;
                camPitch = 0.35f;
            }
        }
        if (IsKeyPressed(KEY_X)) {
            armed = false;
        }
        if (IsKeyPressed(KEY_R)) {
            dronePos = Vector3{ 0.0f, groundY, 0.0f };
            droneVel = Vector3{ 0.0f, 0.0f, 0.0f };
            droneYaw = 0.0f;
            dronePitch = 0.0f;
            droneRoll = 0.0f;
            rotorSpeed = 0.0f;
            armed = false;
        }

        // Flight inputs
        float climbIn = 0.0f;
        if (IsKeyDown(KEY_SPACE)) {
            climbIn += 1.0f;
            armed = true;
        }
        if (IsKeyDown(KEY_C) || IsKeyDown(KEY_LEFT_CONTROL)) {
            climbIn -= 1.0f;
        }

        float pitchIn = (float)(IsKeyDown(KEY_S) || IsKeyDown(KEY_DOWN)) - (float)(IsKeyDown(KEY_W) || IsKeyDown(KEY_UP));
        float rollIn  = (float)(IsKeyDown(KEY_A)) - (float)(IsKeyDown(KEY_D));
        float yawIn   = (float)(IsKeyDown(KEY_Q) || IsKeyDown(KEY_LEFT)) - (float)(IsKeyDown(KEY_E) || IsKeyDown(KEY_RIGHT));

        const bool airborne = dronePos.y > groundY + 0.02f;

        // Smooth attitude response
        const float maxTilt = 0.42f; // ~24 deg
        float targetPitch = (armed && (airborne || climbIn > 0.0f)) ? pitchIn * maxTilt : 0.0f;
        float targetRoll  = (armed && (airborne || climbIn > 0.0f)) ? rollIn * maxTilt  : 0.0f;
        dronePitch += (targetPitch - dronePitch) * std::min(1.0f, 10.0f * dt);
        droneRoll  += (targetRoll  - droneRoll)  * std::min(1.0f, 10.0f * dt);
        if (armed) {
            droneYaw += yawIn * 2.4f * dt;
        }

        Quaternion droneRot = QuaternionFromEuler(dronePitch, droneYaw, droneRoll);
        Vector3 droneUp = Vector3RotateByQuaternion(Vector3{ 0.0f, 1.0f, 0.0f }, droneRot);

        // Thrust & gravity physics
        const float gravity = 9.81f;
        float thrustAccel = 0.0f;
        if (armed) {
            if (autoHover) {
                float hoverComp = gravity / std::max(0.4f, droneUp.y);
                thrustAccel = hoverComp + climbIn * 7.5f - droneVel.y * 2.8f;
                if (!airborne && climbIn <= 0.0f) {
                    thrustAccel = 0.0f;
                }
            } else {
                thrustAccel = gravity * 0.85f + climbIn * 8.5f;
            }
        }
        thrustAccel = std::max(0.0f, thrustAccel);

        Vector3 accel = Vector3{
            droneUp.x * thrustAccel - droneVel.x * 1.8f,
            droneUp.y * thrustAccel - gravity - droneVel.y * 0.4f,
            droneUp.z * thrustAccel - droneVel.z * 1.8f
        };

        droneVel = Vector3Add(droneVel, Vector3Scale(accel, dt));
        dronePos = Vector3Add(dronePos, Vector3Scale(droneVel, dt));

        // Ground collision
        if (dronePos.y <= groundY) {
            dronePos.y = groundY;
            if (droneVel.y < 0.0f) droneVel.y = 0.0f;
            droneVel.x *= std::max(0.0f, 1.0f - 8.0f * dt);
            droneVel.z *= std::max(0.0f, 1.0f - 8.0f * dt);
        }

        // Dynamic rotor spin animation driven by throttle & flight load
        float targetRpm = 0.0f;
        if (armed) {
            float load = fabsf(climbIn) * 5.0f + (fabsf(pitchIn) + fabsf(rollIn) + fabsf(yawIn)) * 2.5f;
            targetRpm = airborne ? (10.5f + load) : (4.0f + std::max(0.0f, climbIn) * 8.0f);
        }
        rotorSpeed += (targetRpm - rotorSpeed) * std::min(1.0f, 8.0f * dt);

        if (hasAnim) {
            R3D_SetAnimationSpeed(&quadPlayer, 0, rotorSpeed);
            R3D_UpdateAnimationPlayer(&quadPlayer, dt);
        }

        // Camera control (Chase vs Orbit)
        if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
            Vector2 delta = GetMouseDelta();
            camYaw   -= delta.x * 0.008f;
            camPitch += delta.y * 0.008f;
            camPitch = std::clamp(camPitch, 0.05f, 1.45f);
        }
        camDist -= GetMouseWheelMove() * 0.25f;
        camDist = std::clamp(camDist, 1.0f, 14.0f);

        Vector3 desiredTarget = Vector3{ dronePos.x, dronePos.y + 0.20f, dronePos.z };
        float effectiveYaw = chaseCam ? (droneYaw + camYaw) : camYaw;
        Vector3 desiredPos = Vector3{
            desiredTarget.x + camDist * cosf(camPitch) * sinf(effectiveYaw),
            std::max(0.15f, desiredTarget.y + camDist * sinf(camPitch)),
            desiredTarget.z + camDist * cosf(camPitch) * cosf(effectiveYaw)
        };

        float camLerp = std::min(1.0f, (chaseCam ? 8.0f : 14.0f) * dt);
        smoothCamPos = Vector3Lerp(smoothCamPos, desiredPos, camLerp);
        smoothCamTarget = Vector3Lerp(smoothCamTarget, desiredTarget, camLerp);
        cam.position = smoothCamPos;
        cam.target = smoothCamTarget;

        BeginDrawing();
        ClearBackground(Color{ 14, 18, 26, 255 });

        R3D_Begin(cam);
            R3D_PushLightEx(keyLight, keyShadow, true);
            R3D_PushLight(rimLight);

            // Workbench floor, desk mat, and landing ring (torus is generated in XZ plane)
            R3D_DrawMesh(tableMesh, tableMat, Vector3{ 0.0f, -0.012f, 0.0f }, 1.0f);
            R3D_DrawMeshEx(matMesh, matMat, Vector3{ 0.0f, 0.0f, 0.0f }, QuaternionFromEuler(0.0f, 0.17f, 0.0f), Vector3{ 1.0f, 1.0f, 1.0f });
            R3D_DrawMesh(padRing, padMat, Vector3{ 0.0f, 0.015f, 0.0f }, 1.0f);

            // Upright FPV race gates around the arena
            for (const Gate& g : gates) {
                R3D_Material gm = R3D_GetDefaultMaterial();
                gm.albedo.color = g.color;
                gm.emission.color = g.color;
                gm.emission.energy = 0.85f;
                gm.orm.roughness = 0.25f;
                R3D_DrawMeshEx(gateMesh, gm, g.pos, QuaternionFromEuler(PI * 0.5f, g.yawDeg * DEG2RAD, 0.0f), Vector3{ 1.0f, 1.0f, 1.0f });
                R3D_DrawMesh(pylonMesh, pylonMat, Vector3{ g.pos.x, 0.7f, g.pos.z }, 1.0f);
            }

            // Draw rigged & animated quadcopter
            if (hasAnim) {
                R3D_DrawAnimatedModelEx(quad, quadPlayer, dronePos, droneRot, Vector3{ modelScale, modelScale, modelScale });
            } else {
                R3D_DrawModelEx(quad, dronePos, droneRot, Vector3{ modelScale, modelScale, modelScale });
            }
        R3D_End();

        // HUD Overlay
        float speedHoriz = sqrtf(droneVel.x * droneVel.x + droneVel.z * droneVel.z);
        const char* stateLabel = !armed ? "DISARMED (Press SPACE)" : (airborne ? "FLYING" : "ARMED IDLE");
        Color stateColor = !armed ? ORANGE : (airborne ? LIME : SKYBLUE);

        DrawRectangle(12, 12, 540, 96, Color{ 10, 14, 20, 185 });
        DrawText(TextFormat("STATE: %s   |   HOVER: %s   |   CAM: %s",
            stateLabel, autoHover ? "AUTO" : "MANUAL", chaseCam ? "CHASE" : "ORBIT"), 22, 20, 16, stateColor);
        DrawText(TextFormat("ALT: %.2f m   |   SPD: %.2f m/s   |   ROTOR ANIM: %.1fx",
            dronePos.y - groundY, speedHoriz, rotorSpeed), 22, 44, 16, RAYWHITE);
        DrawText("SPACE: Climb/Arm | C/Ctrl: Descend | WASD: Pitch/Roll | Q/E: Yaw", 22, 68, 14, LIGHTGRAY);
        DrawText("H: Auto-Hover | F: Chase/Orbit Cam | X: Cut Motors | R: Reset", 22, 86, 14, LIGHTGRAY);
        DrawFPS(screenW - 95, 16);

        EndDrawing();
    }

    if (hasAnim) {
        R3D_UnloadAnimationPlayer(quadPlayer);
        R3D_UnloadAnimationLib(quadAnims);
    }
    R3D_UnloadShadowMap(keyShadow);
    R3D_UnloadMesh(pylonMesh);
    R3D_UnloadMesh(gateMesh);
    R3D_UnloadMesh(padRing);
    R3D_UnloadMesh(matMesh);
    R3D_UnloadMesh(tableMesh);
    R3D_UnloadModel(quad, true);
    R3D_Close();
    CloseWindow();
    return 0;
}

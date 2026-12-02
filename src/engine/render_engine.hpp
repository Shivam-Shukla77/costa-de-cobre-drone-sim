#pragma once

#include <core/types.hpp>
#include <array>
#include <cstdint>
#include <random>
#include <string>
#include <vector>

namespace quad {

struct TerrainChunk;
class ModelLoader;
class PropAnimator;

/**
 * @brief Dual-path RAGE-style rendering engine supporting Raylib Forward-Lite
 *        (PI_3A_TURBO) and R3D PBR with frustum culling, GPU instancing, and
 *        throttled shadows (BALANCED / HIGH_PBR).
 */
class RenderEngine {
public:
    RenderEngine() = default;
    ~RenderEngine();

    RenderEngine(const RenderEngine&) = delete;
    RenderEngine& operator=(const RenderEngine&) = delete;

    bool init(int screenW, int screenH, QualityPreset initialPreset = QualityPreset::BALANCED);
    void shutdown();

    void applySettings(const RenderSettings& settings);
    void loadGroundTextures(const std::string& texDir);

    void spawnBurstParticles(Vector3 pos, Color color, int count, float speed, float size, float life);
    void updateParticles(float dt, Vector3 dronePos, Vector3 droneVel, bool armed, float rotorFactor, bool boosting, bool skimming = false);

    void updateCamera(CameraViewMode mode, const DroneState& drone, float dt, bool allowMouseOrbit, float boostFactor = 0.0f);

    void beginScene(const DroneState& player);
    void drawWorldAndProps(const std::vector<TerrainChunk>& chunks,
                           const ModelLoader& loader,
                           float timeSec,
                           const PropAnimator* propAnimator = nullptr);
    void drawEncountersAndWinds(const std::vector<WorldEncounter>& encounters,
                                const std::vector<WindVolume>& winds,
                                const ModelLoader& loader,
                                float timeSec,
                                const PropAnimator* propAnimator = nullptr);
    void drawProp(const LoadedModelAsset* asset, const PropInstance& inst);
    void drawAnimatedDrone(const LoadedModelAsset* asset, R3D_AnimationPlayer* player, const DroneState& state, float scale);
    void drawRaceGates(const std::vector<RaceGate>& gates,
                       int activeGateIdx,
                       const LoadedModelAsset* gateAsset,
                       float timeSec,
                       const PropAnimator* propAnimator = nullptr);
    void drawPickups(const std::vector<PickupItem>& pickups, const LoadedModelAsset* orbAsset, const LoadedModelAsset* batteryAsset, float timeSec);
    void drawParticles();
    void endScene();

    void addScreenShake(float amount);
    Camera3D getCamera() const;

    int getLastVisibleProps() const;
    int getLastCulledProps() const;
    int getLastInstancedBatches() const;

private:
    struct SkyCacheEntry {
        bool attempted = false;
        bool valid = false;
        R3D_Cubemap cubemap = {};
        R3D_AmbientMap ambient = {};
    };

    struct PropBatchGroup {
        const LoadedModelAsset* asset = nullptr;
        R3D_AnimationPlayer* animPlayer = nullptr;
        std::vector<const PropInstance*> instances;
    };

    struct DrawBatch {
        const LoadedModelAsset* asset = nullptr;
        R3D_AnimationPlayer* animPlayer = nullptr;
        int offset = 0;
        int count = 0;
    };

    static constexpr int kMaxParticles = 1024;
    static constexpr int kMaxPropInstances = 512;
    static constexpr int kMaxDynamicLights = 28;

    void ensureSkyLoaded(SkyTheme theme);
    void unloadGroundTextures();
    void pushDynamicOmniLight(Vector3 pos, float range, Color color, float energy);
    void updateFrustumCache();
    bool isSphereInFrustum(Vector3 center, float radius) const;
    bool isBoxInFrustum(const BoundingBox& aabb) const;

    void drawFallbackDrone(const DroneState& state, float scale);
    void drawForwardLowSpecDrone(const DroneState& state, float scale);
    void drawForwardProxyProp(const LoadedModelAsset* asset, const PropInstance& inst);

    bool initialized_ = false;
    int screenW_ = 1280;
    int screenH_ = 720;
    uint64_t frameIdx_ = 0;
    float timeSec_ = 0.0f;

    RenderSettings settings_{};
    std::array<SkyCacheEntry, 3> skyCache_{};

    // Lights & shadow maps
    R3D_Light keyLight_{};
    R3D_Light rimLight_{};
    R3D_Light spotLight_{};
    R3D_ShadowMap keyShadow_{};
    R3D_ShadowMap spotShadow_{};
    int dynamicLightCount_ = 0;

    // Ground / terrain / sea meshes & materials
    R3D_Mesh seaMesh_{};
    R3D_Material groundMat_{};
    R3D_Material terrainPbrMat_{};
    R3D_Material seaMat_{};
    Material terrainRlMat_{};
    bool terrainRlMatLoaded_ = false;

    std::string groundTexDir_;
    bool groundLoadedHighRes_ = false;
    bool groundHasCustomAlbedo_ = false;
    bool groundHasCustomOrm_ = false;
    bool groundHasCustomNormal_ = false;

    // Procedural helper & fallback meshes
    R3D_Mesh padBaseMesh_{};
    R3D_Mesh gateTorusMesh_{};
    R3D_Mesh gatePylonMesh_{};
    R3D_Mesh gateBeaconMesh_{};
    R3D_Mesh orbMesh_{};
    R3D_Mesh batteryMesh_{};
    R3D_Mesh droneFallbackBodyMesh_{};
    R3D_Mesh droneFallbackRotorMesh_{};
    R3D_Mesh windRingMesh_{};
    R3D_Mesh windStreakMesh_{};
    R3D_Mesh relayDishMesh_{};

    // GPU instancing for world props
    R3D_InstanceBuffer propInstanceBuf_{};
    std::vector<Vector3> batchedPos_;
    std::vector<Quaternion> batchedRot_;
    std::vector<Vector3> batchedScale_;
    std::vector<PropBatchGroup> propGroups_;
    std::vector<DrawBatch> propBatches_;

    // Frustum & render stats
    R3D_Frustum frustum_{};
    int visiblePropsCount_ = 0;
    int culledPropsCount_ = 0;
    int instancedBatchCount_ = 0;

    // Instanced particle system
    R3D_Mesh particleMesh_{};
    R3D_Material particleMat_{};
    R3D_InstanceBuffer particleInstances_{};
    std::vector<Particle> particles_;
    float downwashAccum_ = 0.0f;
    float trailAccum_ = 0.0f;
    float skimAccum_ = 0.0f;
    float forwardRotorPhase_ = 0.0f;
    std::mt19937 rng_{ 0x51A7D9E3u };

    // Camera & screen shake state
    Camera3D camera_{};
    CameraViewMode lastCamMode_ = CameraViewMode::CHASE;
    bool camInitialized_ = false;
    Vector3 smoothCamPos_ = { 0.0f, 1.8f, 3.8f };
    Vector3 smoothCamTarget_ = { 0.0f, 0.25f, 0.0f };

    float chaseOrbitYaw_ = 0.0f;
    float chaseOrbitPitch_ = 0.28f;
    float chaseDist_ = 3.8f;

    float freeOrbitYaw_ = 0.45f;
    float freeOrbitPitch_ = 0.38f;
    float freeOrbitDist_ = 5.5f;

    float showcaseYaw_ = 0.6f;
    float showcaseTime_ = 0.0f;

    float shakeAmount_ = 0.0f;
    float shakePhase_ = 0.0f;
};

} // namespace quad

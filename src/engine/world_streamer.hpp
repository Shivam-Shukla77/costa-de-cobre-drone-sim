#pragma once

#include "core/types.hpp"
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace quad {

/**
 * @brief Streamed 64m x 64m coastal terrain tile with dual R3D/Raylib meshes, props, colliders, and local wind volumes.
 *
 * All mesh vertices and AABB bounds are generated in world space (render with identity transform).
 */
struct TerrainChunk {
    int cx = 0;
    int cz = 0;
    uint32_t seed = 0;
    ChunkBiome biome = ChunkBiome::COVE_SEA;
    Vector3 centerWorld = { 0.0f, 0.0f, 0.0f };
    BoundingBox aabb = {};

    R3D_Mesh r3dMesh = { 0 };
    bool r3dLoaded = false;

    Mesh rlMesh = { 0 };
    bool rlLoaded = false;

    size_t ramBytes = 0;

    std::vector<PropInstance> props;
    std::vector<ArenaCollider> colliders;
    std::vector<WindVolume> winds;
};

/**
 * @brief RAGE-style sliding-window world streamer backed by real Las Negras DEM + endless procedural FBM.
 */
class WorldStreamer {
public:
    static constexpr float kChunkSize = 64.0f;
    static constexpr int kGridSamples = 17; // 4.0m cell step -> 289 verts / 512 tris per chunk
    static constexpr float kSeaLevel = 0.0f;

    WorldStreamer() = default;
    ~WorldStreamer();

    WorldStreamer(const WorldStreamer&) = delete;
    WorldStreamer& operator=(const WorldStreamer&) = delete;

    bool init(const std::string& demBinPath, bool createGpuMeshes = true);
    void shutdown();

    void setWindowRadius(int radius); // Clamped to [1, 3], default 2
    int getWindowRadius() const;

    void update(Vector3 focusPos, std::vector<WorldEncounter>& encounters, int protectedEncounterId = -1);

    float sampleHeight(float x, float z) const;
    Vector3 sampleNormal(float x, float z) const;
    ChunkBiome classifyBiome(float x, float z, float h, float slope) const;
    Vector3 sampleWindAt(Vector3 pos, float timeSec) const;

    const std::vector<TerrainChunk>& getActiveChunks() const;
    void gatherNearbyColliders(Vector3 pos, float radius, std::vector<const ArenaCollider*>& out) const;
    void gatherActiveProps(std::vector<const PropInstance*>& out) const;
    void gatherActiveWinds(std::vector<WindVolume>& out) const;

    StreamingStats getStats(float fps, float frameMs) const;

private:
    float sampleDemRaw(float x, float z) const;
    float sampleProceduralHeight(float x, float z) const;

    void buildChunkMeshes(TerrainChunk& chunk);
    void unloadChunkMeshes(TerrainChunk& chunk);
    void generateChunkContents(TerrainChunk& chunk, std::vector<WorldEncounter>& encounters);
    void spawnChunkEncounters(const TerrainChunk& chunk, std::vector<WorldEncounter>& encounters);

    bool createGpuMeshes_ = true;
    int windowRadius_ = 2;
    int lastFocusCx_ = 0;
    int lastFocusCz_ = 0;
    bool hasFocus_ = false;
    int evictedChunksTotal_ = 0;
    int nextEncounterId_ = 1;

    // Las Negras binary DEM grid
    bool hasDem_ = false;
    uint32_t demNx_ = 0;
    uint32_t demNz_ = 0;
    float demCellM_ = 5.0f;
    float demHalfX_ = 0.0f;
    float demHalfZ_ = 0.0f;
    float plateauHeight_ = 2.13f;
    std::vector<float> demHeights_;

    std::vector<TerrainChunk> activeChunks_;
};

} // namespace quad

#include "engine/world_streamer.hpp"

#include <raymath.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>

namespace quad {
namespace {

uint32_t hashChunk(int cx, int cz)
{
    uint32_t h = static_cast<uint32_t>(cx) * 0x9E3779B1u ^
                 static_cast<uint32_t>(cz) * 0x85EBCA77u ^
                 0xC2B2AE3Du;
    h ^= h >> 16;
    h *= 0x7FEB352Du;
    h ^= h >> 15;
    h *= 0x846CA68Bu;
    h ^= h >> 16;
    return h != 0u ? h : 0xA5A5A5A5u;
}

struct ChunkRng {
    uint32_t state = 0x12345678u;

    explicit ChunkRng(uint32_t seed) : state(seed != 0u ? seed : 0x6C078965u) {}

    uint32_t nextU32()
    {
        uint32_t x = state;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        state = x;
        return x;
    }

    float nextFloat()
    {
        return static_cast<float>(nextU32() & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
    }

    float range(float lo, float hi)
    {
        return lo + (hi - lo) * nextFloat();
    }

    bool chance(float p)
    {
        return nextFloat() < p;
    }
};

float hash2D(int ix, int iz)
{
    uint32_t h = hashChunk(ix, iz);
    return static_cast<float>(h & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
}

float smoothstep(float e0, float e1, float x)
{
    const float t = Clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float valueNoise2D(float x, float z)
{
    const int ix = static_cast<int>(std::floor(x));
    const int iz = static_cast<int>(std::floor(z));
    const float fx = x - static_cast<float>(ix);
    const float fz = z - static_cast<float>(iz);
    const float ux = fx * fx * (3.0f - 2.0f * fx);
    const float uz = fz * fz * (3.0f - 2.0f * fz);

    const float a = hash2D(ix, iz);
    const float b = hash2D(ix + 1, iz);
    const float c = hash2D(ix, iz + 1);
    const float d = hash2D(ix + 1, iz + 1);

    return Lerp(Lerp(a, b, ux), Lerp(c, d, ux), uz);
}

float fbm2D(float x, float z, int octaves)
{
    float sum = 0.0f;
    float amp = 0.5f;
    float freq = 1.0f;
    float norm = 0.0f;
    for (int i = 0; i < octaves; ++i) {
        sum += amp * (valueNoise2D(x * freq, z * freq) * 2.0f - 1.0f);
        norm += amp;
        amp *= 0.5f;
        freq *= 2.07f;
    }
    return (norm > 0.0f) ? (sum / norm) : 0.0f;
}

Color lerpColor(Color a, Color b, float t)
{
    const float u = Clamp(t, 0.0f, 1.0f);
    return Color{
        static_cast<unsigned char>(Lerp(static_cast<float>(a.r), static_cast<float>(b.r), u)),
        static_cast<unsigned char>(Lerp(static_cast<float>(a.g), static_cast<float>(b.g), u)),
        static_cast<unsigned char>(Lerp(static_cast<float>(a.b), static_cast<float>(b.b), u)),
        255
    };
}

Color evaluateTerrainColor(float h, float slope, float x, float z)
{
    constexpr Color kSeabed    = { 0x28, 0x5E, 0x6B, 255 }; // #285E6B shallow coastal seabed
    constexpr Color kSand      = { 0xDF, 0xCA, 0x9D, 255 }; // #DFCA9D Mediterranean sand
    constexpr Color kLimestone = { 0xC9, 0xB3, 0x8C, 255 }; // #C9B38C warm coastal limestone
    constexpr Color kScrub     = { 0x69, 0x73, 0x43, 255 }; // #697343 dry scrub olive
    constexpr Color kBasalt    = { 0x5D, 0x52, 0x4A, 255 }; // #5D524A volcanic basalt cliff

    if (h < 0.15f) {
        const float shoreT = smoothstep(-0.35f, 0.15f, h);
        return lerpColor(kSeabed, kSand, shoreT * 0.72f);
    }

    Color col = kSand;
    const float lowLandT = smoothstep(0.15f, 3.8f, h);
    col = lerpColor(col, kLimestone, lowLandT);

    // Dry scrub olive patches on mid-elevation gentle slopes
    const float scrubNoise = 0.5f + 0.5f * fbm2D(x * 0.018f + 13.7f, z * 0.018f - 9.2f, 2);
    const float gentleSlope = 1.0f - smoothstep(0.18f, 0.42f, slope);
    const float scrubWeight = smoothstep(1.8f, 16.0f, h) * gentleSlope * smoothstep(0.32f, 0.72f, scrubNoise);
    col = lerpColor(col, kScrub, scrubWeight * 0.85f);

    // Volcanic basalt outcrops on steep cliffs and high Cerro Negro ridges
    const float cliffWeight = std::max(smoothstep(0.30f, 0.58f, slope), smoothstep(18.0f, 36.0f, h) * 0.85f);
    col = lerpColor(col, kBasalt, cliffWeight);

    return col;
}

float colliderEffectiveRadius(const ArenaCollider& col)
{
    switch (col.shape) {
        case ColliderShape::SPHERE:
            return std::max(0.1f, col.halfExtents.x);
        case ColliderShape::CYLINDER:
            return std::max(col.halfExtents.x, col.halfExtents.y);
        case ColliderShape::BOX:
        default:
            return Vector3Length(col.halfExtents);
    }
}

Quaternion yawQuat(float yawRad)
{
    return QuaternionFromAxisAngle(Vector3{ 0.0f, 1.0f, 0.0f }, yawRad);
}

} // namespace

WorldStreamer::~WorldStreamer()
{
    shutdown();
}

bool WorldStreamer::init(const std::string& demBinPath, bool createGpuMeshes)
{
    shutdown();

    createGpuMeshes_ = createGpuMeshes;
    nextEncounterId_ = 1;
    evictedChunksTotal_ = 0;

    std::ifstream file(demBinPath, std::ios::binary);
    if (!file.is_open()) {
        hasDem_ = false;
        plateauHeight_ = 2.13f;
        return false;
    }

    uint32_t nx = 0;
    uint32_t nz = 0;
    float cellM = 0.0f;
    file.read(reinterpret_cast<char*>(&nx), sizeof(uint32_t));
    file.read(reinterpret_cast<char*>(&nz), sizeof(uint32_t));
    file.read(reinterpret_cast<char*>(&cellM), sizeof(float));

    if (!file || nx < 2 || nz < 2 || nx > 4096 || nz > 4096 || cellM <= 0.01f) {
        hasDem_ = false;
        plateauHeight_ = 2.13f;
        return false;
    }

    const size_t count = static_cast<size_t>(nx) * static_cast<size_t>(nz);
    std::vector<float> loaded(count, 0.0f);
    file.read(reinterpret_cast<char*>(loaded.data()), static_cast<std::streamsize>(count * sizeof(float)));
    if (!file) {
        hasDem_ = false;
        plateauHeight_ = 2.13f;
        return false;
    }

    demNx_ = nx;
    demNz_ = nz;
    demCellM_ = cellM;
    demHalfX_ = 0.5f * static_cast<float>(nx - 1) * cellM;
    demHalfZ_ = 0.5f * static_cast<float>(nz - 1) * cellM;
    demHeights_ = std::move(loaded);
    hasDem_ = true;

    plateauHeight_ = Clamp(sampleDemRaw(0.0f, 0.0f), 1.6f, 4.0f);
    return true;
}

void WorldStreamer::shutdown()
{
    for (TerrainChunk& chunk : activeChunks_) {
        unloadChunkMeshes(chunk);
    }
    activeChunks_.clear();
    demHeights_.clear();
    hasDem_ = false;
    hasFocus_ = false;
    lastFocusCx_ = 0;
    lastFocusCz_ = 0;
}

void WorldStreamer::setWindowRadius(int radius)
{
    windowRadius_ = std::clamp(radius, 1, 3);
}

int WorldStreamer::getWindowRadius() const
{
    return windowRadius_;
}

float WorldStreamer::sampleDemRaw(float x, float z) const
{
    if (!hasDem_ || demHeights_.empty()) {
        return 0.0f;
    }

    const float gx = Clamp((x + demHalfX_) / demCellM_, 0.0f, static_cast<float>(demNx_ - 1) - 0.0001f);
    const float gz = Clamp((z + demHalfZ_) / demCellM_, 0.0f, static_cast<float>(demNz_ - 1) - 0.0001f);

    const uint32_t x0 = static_cast<uint32_t>(gx);
    const uint32_t z0 = static_cast<uint32_t>(gz);
    const uint32_t x1 = std::min(x0 + 1u, demNx_ - 1u);
    const uint32_t z1 = std::min(z0 + 1u, demNz_ - 1u);

    const float tx = gx - static_cast<float>(x0);
    const float tz = gz - static_cast<float>(z0);

    const float h00 = demHeights_[static_cast<size_t>(z0) * demNx_ + x0];
    const float h10 = demHeights_[static_cast<size_t>(z0) * demNx_ + x1];
    const float h01 = demHeights_[static_cast<size_t>(z1) * demNx_ + x0];
    const float h11 = demHeights_[static_cast<size_t>(z1) * demNx_ + x1];

    return Lerp(Lerp(h00, h10, tx), Lerp(h01, h11, tx), tz);
}

float WorldStreamer::sampleProceduralHeight(float x, float z) const
{
    // Winding Mediterranean shoreline running roughly north-south near x ~ +45m
    const float coastLineX = 42.0f + 58.0f * fbm2D(z * 0.0022f + 3.1f, 1.7f, 3)
                                   + 22.0f * sinf(z * 0.0045f);
    const float inlandDist = coastLineX - x;

    // Offshore sea cove & occasional rocky sea stack
    if (inlandDist <= 0.0f) {
        const float seaDepth = Clamp(inlandDist * 0.018f, -0.45f, 0.0f);
        const float isletNoise = fbm2D(x * 0.006f - 4.2f, z * 0.006f + 7.9f, 3);
        if (isletNoise > 0.56f && inlandDist < -70.0f) {
            return (isletNoise - 0.56f) * 26.0f;
        }
        return seaDepth;
    }

    // Inland volcanic ridges & dry rambla canyon gullies
    const float baseSlope = smoothstep(0.0f, 320.0f, inlandDist);
    const float macro = fbm2D(x * 0.0024f, z * 0.0024f, 4);
    const float ridge = 1.0f - fabsf(fbm2D(x * 0.0041f + 11.3f, z * 0.0041f - 5.7f, 3));
    const float detail = fbm2D(x * 0.014f, z * 0.014f, 2);

    const float h = baseSlope * (14.0f + 24.0f * (0.5f + 0.5f * macro) + 22.0f * ridge * ridge) +
                    2.4f * detail +
                    smoothstep(0.0f, 38.0f, inlandDist) * 1.8f;

    return std::max(-0.40f, h);
}

float WorldStreamer::sampleHeight(float x, float z) const
{
    const float procH = sampleProceduralHeight(x, z);
    float baseH = procH;

    if (hasDem_) {
        const float maxCoord = std::max(fabsf(x), fabsf(z));
        const float coreLimit = std::min(demHalfX_, demHalfZ_);
        if (maxCoord < coreLimit) {
            const float demH = sampleDemRaw(x, z);
            const float edgeBlend = smoothstep(coreLimit - 120.0f, coreLimit, maxCoord);
            baseH = Lerp(demH, procH, edgeBlend);
        }
    }

    // Clamp open sea floor softly near sea level so shallow coves stay navigable
    if (baseH < 0.02f) {
        baseH = std::max(-0.45f, baseH);
    }

    // Smooth coastal launch helipad plateau centered at (0, 0)
    const float r = sqrtf(x * x + z * z);
    if (r < 22.0f) {
        const float w = smoothstep(10.0f, 22.0f, r);
        baseH = Lerp(plateauHeight_, baseH, w);
    }

    return baseH;
}

Vector3 WorldStreamer::sampleNormal(float x, float z) const
{
    constexpr float kEps = 1.0f;
    const float hL = sampleHeight(x - kEps, z);
    const float hR = sampleHeight(x + kEps, z);
    const float hD = sampleHeight(x, z - kEps);
    const float hU = sampleHeight(x, z + kEps);
    return Vector3Normalize(Vector3{ hL - hR, 2.0f * kEps, hD - hU });
}

ChunkBiome WorldStreamer::classifyBiome(float x, float z, float h, float slope) const
{
    if (h < 0.35f) {
        return ChunkBiome::COVE_SEA;
    }
    if (slope > 0.34f || h > 19.0f) {
        return ChunkBiome::VOLCANIC_CLIFF;
    }

    const float distOrigin = sqrtf(x * x + z * z);
    const float hamletNoise = 0.5f + 0.5f * fbm2D(x * 0.0045f + 2.5f, z * 0.0045f - 6.1f, 2);
    if ((distOrigin < 190.0f && h < 11.0f && slope < 0.25f) ||
        (h < 9.0f && slope < 0.20f && hamletNoise > 0.56f)) {
        return ChunkBiome::VILLAGE;
    }
    return ChunkBiome::RAMBLA_CANYON;
}

Vector3 WorldStreamer::sampleWindAt(Vector3 pos, float timeSec) const
{
    // Base Mediterranean coastal sea-to-land breeze (gentle 2-3 m/s from East/SE)
    const float altFactor = Clamp(pos.y / 24.0f, 0.25f, 1.45f);
    Vector3 wind = {
        (-2.2f + 0.85f * sinf(timeSec * 0.43f + pos.z * 0.018f)) * altFactor,
        0.05f * sinf(timeSec * 0.65f + pos.x * 0.025f),
        (0.75f + 0.55f * cosf(timeSec * 0.35f + pos.x * 0.018f)) * altFactor
    };

    for (const TerrainChunk& chunk : activeChunks_) {
        for (const WindVolume& vol : chunk.winds) {
            const float dx = pos.x - vol.origin.x;
            const float dz = pos.z - vol.origin.z;
            const float rSq = dx * dx + dz * dz;
            const float rad = std::max(1.0f, vol.radius);
            if (rSq > rad * rad) {
                continue;
            }

            const float dy = pos.y - vol.origin.y;
            const float h = std::max(1.0f, vol.height);
            if (dy < -2.0f || dy > h) {
                continue;
            }

            const float radialFactor = 1.0f - (rSq / (rad * rad));
            const float radialSmooth = radialFactor * radialFactor;
            const float vertT = Clamp(dy / h, 0.0f, 1.0f);
            const float vertEnv = sinf(vertT * PI);

            const float strength = vol.peakSpeedMps * radialSmooth * std::max(0.2f, vertEnv);
            const Vector3 flowDir = Vector3Normalize(vol.dir);
            wind = Vector3Add(wind, Vector3Scale(flowDir, strength));

            if (vol.kind == WindVolumeKind::THERMAL_COLUMN && rSq > 0.01f) {
                // Subtle warm helical swirl inside thermal updrafts
                const float invR = 1.0f / sqrtf(rSq);
                wind.x += (-dz * invR) * strength * 0.22f;
                wind.z += ( dx * invR) * strength * 0.22f;
            }
        }
    }

    return wind;
}

void WorldStreamer::buildChunkMeshes(TerrainChunk& chunk)
{
    constexpr int N = kGridSamples;
    constexpr int vertCount = N * N;
    constexpr int triCount = (N - 1) * (N - 1) * 2;
    constexpr int indexCount = triCount * 3;
    constexpr float step = kChunkSize / static_cast<float>(N - 1);

    const float x0 = static_cast<float>(chunk.cx) * kChunkSize;
    const float z0 = static_cast<float>(chunk.cz) * kChunkSize;

    std::vector<Vector3> positions(vertCount);
    std::vector<Vector3> normals(vertCount);
    std::vector<Vector2> uvs(vertCount);
    std::vector<Color> colors(vertCount);

    float minY =  1e9f;
    float maxY = -1e9f;

    for (int iz = 0; iz < N; ++iz) {
        const float wz = z0 + static_cast<float>(iz) * step;
        for (int ix = 0; ix < N; ++ix) {
            const float wx = x0 + static_cast<float>(ix) * step;
            const float h = sampleHeight(wx, wz);
            const Vector3 n = sampleNormal(wx, wz);
            const float slope = sqrtf(std::max(0.0f, 1.0f - n.y * n.y));

            const int idx = iz * N + ix;
            positions[idx] = { wx, h, wz };
            normals[idx] = n;
            uvs[idx] = { wx * 0.08f, wz * 0.08f };
            colors[idx] = evaluateTerrainColor(h, slope, wx, wz);

            minY = std::min(minY, h);
            maxY = std::max(maxY, h);
        }
    }

    chunk.aabb = BoundingBox{
        Vector3{ x0, minY, z0 },
        Vector3{ x0 + kChunkSize, maxY + 0.05f, z0 + kChunkSize }
    };
    chunk.centerWorld = {
        x0 + kChunkSize * 0.5f,
        0.5f * (minY + maxY),
        z0 + kChunkSize * 0.5f
    };

    const float centerH = sampleHeight(chunk.centerWorld.x, chunk.centerWorld.z);
    const Vector3 centerN = sampleNormal(chunk.centerWorld.x, chunk.centerWorld.z);
    const float centerSlope = sqrtf(std::max(0.0f, 1.0f - centerN.y * centerN.y));
    chunk.biome = classifyBiome(chunk.centerWorld.x, chunk.centerWorld.z, centerH, centerSlope);

    size_t gpuRamBytes = 0;
    if (createGpuMeshes_) {
        R3D_MeshData md = R3D_LoadMeshData(vertCount, indexCount);
        md.vertexCount = vertCount;
        md.indexCount = indexCount;

        for (int i = 0; i < vertCount; ++i) {
            Vector3 tangent = Vector3CrossProduct(normals[i], Vector3{ 0.0f, 0.0f, 1.0f });
            if (Vector3LengthSqr(tangent) < 1e-6f) {
                tangent = { 1.0f, 0.0f, 0.0f };
            } else {
                tangent = Vector3Normalize(tangent);
            }
            md.vertices[i] = R3D_MakeVertex(
                positions[i],
                uvs[i],
                normals[i],
                Vector4{ tangent.x, tangent.y, tangent.z, 1.0f },
                colors[i]);
        }

        int k = 0;
        for (int iz = 0; iz < N - 1; ++iz) {
            for (int ix = 0; ix < N - 1; ++ix) {
                const uint32_t v00 = static_cast<uint32_t>(iz * N + ix);
                const uint32_t v10 = v00 + 1u;
                const uint32_t v01 = v00 + static_cast<uint32_t>(N);
                const uint32_t v11 = v01 + 1u;

                md.indices[k++] = v00;
                md.indices[k++] = v01;
                md.indices[k++] = v11;

                md.indices[k++] = v00;
                md.indices[k++] = v11;
                md.indices[k++] = v10;
            }
        }

        chunk.r3dMesh = R3D_LoadMesh(R3D_PRIMITIVE_TRIANGLES, md, &chunk.aabb);
        chunk.r3dLoaded = R3D_IsMeshValid(chunk.r3dMesh);
        R3D_UnloadMeshData(md);

        // Build lightweight Raylib forward mesh for PI_3A_TURBO preset
        Mesh rl{};
        rl.vertexCount = vertCount;
        rl.triangleCount = triCount;
        rl.vertices = static_cast<float*>(MemAlloc(static_cast<unsigned int>(vertCount * 3 * sizeof(float))));
        rl.normals = static_cast<float*>(MemAlloc(static_cast<unsigned int>(vertCount * 3 * sizeof(float))));
        rl.texcoords = static_cast<float*>(MemAlloc(static_cast<unsigned int>(vertCount * 2 * sizeof(float))));
        rl.colors = static_cast<unsigned char*>(MemAlloc(static_cast<unsigned int>(vertCount * 4 * sizeof(unsigned char))));
        rl.indices = static_cast<unsigned short*>(MemAlloc(static_cast<unsigned int>(indexCount * sizeof(unsigned short))));

        for (int i = 0; i < vertCount; ++i) {
            rl.vertices[i * 3 + 0] = positions[i].x;
            rl.vertices[i * 3 + 1] = positions[i].y;
            rl.vertices[i * 3 + 2] = positions[i].z;

            rl.normals[i * 3 + 0] = normals[i].x;
            rl.normals[i * 3 + 1] = normals[i].y;
            rl.normals[i * 3 + 2] = normals[i].z;

            rl.texcoords[i * 2 + 0] = uvs[i].x;
            rl.texcoords[i * 2 + 1] = uvs[i].y;

            rl.colors[i * 4 + 0] = colors[i].r;
            rl.colors[i * 4 + 1] = colors[i].g;
            rl.colors[i * 4 + 2] = colors[i].b;
            rl.colors[i * 4 + 3] = colors[i].a;
        }

        int ki = 0;
        for (int iz = 0; iz < N - 1; ++iz) {
            for (int ix = 0; ix < N - 1; ++ix) {
                const unsigned short v00 = static_cast<unsigned short>(iz * N + ix);
                const unsigned short v10 = static_cast<unsigned short>(v00 + 1);
                const unsigned short v01 = static_cast<unsigned short>(v00 + N);
                const unsigned short v11 = static_cast<unsigned short>(v01 + 1);

                rl.indices[ki++] = v00;
                rl.indices[ki++] = v01;
                rl.indices[ki++] = v11;

                rl.indices[ki++] = v00;
                rl.indices[ki++] = v11;
                rl.indices[ki++] = v10;
            }
        }

        UploadMesh(&rl, false);
        chunk.rlMesh = rl;
        chunk.rlLoaded = true;

        gpuRamBytes = static_cast<size_t>(vertCount) * sizeof(R3D_Vertex) +
                      static_cast<size_t>(indexCount) * sizeof(uint32_t) +
                      static_cast<size_t>(vertCount) * (3 * sizeof(float) + 3 * sizeof(float) + 2 * sizeof(float) + 4) +
                      static_cast<size_t>(indexCount) * sizeof(unsigned short);
    }

    chunk.ramBytes = sizeof(TerrainChunk) + gpuRamBytes;
}

void WorldStreamer::unloadChunkMeshes(TerrainChunk& chunk)
{
    if (chunk.r3dLoaded) {
        R3D_UnloadMesh(chunk.r3dMesh);
        chunk.r3dMesh = R3D_Mesh{};
        chunk.r3dLoaded = false;
    }
    if (chunk.rlLoaded) {
        UnloadMesh(chunk.rlMesh);
        chunk.rlMesh = Mesh{};
        chunk.rlLoaded = false;
    }
}

void WorldStreamer::generateChunkContents(TerrainChunk& chunk, std::vector<WorldEncounter>& encounters)
{
    ChunkRng rng(chunk.seed);
    const float x0 = static_cast<float>(chunk.cx) * kChunkSize;
    const float z0 = static_cast<float>(chunk.cz) * kChunkSize;

    auto addProp = [&](const std::string& id,
                       Vector3 pos,
                       float yawRad,
                       float scaleUniform,
                       float boundR,
                       bool castsShadow) {
        PropInstance prop;
        prop.modelId = id;
        prop.position = pos;
        prop.rotation = yawQuat(yawRad);
        prop.scale = { scaleUniform, scaleUniform, scaleUniform };
        prop.boundingRadius = boundR * scaleUniform;
        prop.castsShadow = castsShadow;
        chunk.props.push_back(std::move(prop));
    };

    auto addBoxCol = [&](const std::string& tag, Vector3 center, Vector3 halfExtents) {
        chunk.colliders.push_back(ArenaCollider{ tag, ColliderShape::BOX, center, halfExtents, true });
    };
    auto addCylCol = [&](const std::string& tag, Vector3 center, float radius, float halfH) {
        chunk.colliders.push_back(ArenaCollider{ tag, ColliderShape::CYLINDER, center, Vector3{ radius, halfH, radius }, true });
    };
    auto addSphCol = [&](const std::string& tag, Vector3 center, float radius) {
        chunk.colliders.push_back(ArenaCollider{ tag, ColliderShape::SPHERE, center, Vector3{ radius, radius, radius }, true });
    };

    const auto isNearSpawn = [](float px, float pz) {
        return (px * px + pz * pz) < (14.0f * 14.0f);
    };

    bool hasWorkbenchPad = false;
    Vector3 workbenchPos = { 0.0f, 0.0f, 0.0f };

    // Starter Workbench helipad in chunk (0, 0)
    if (chunk.cx == 0 && chunk.cz == 0) {
        const float h = sampleHeight(0.0f, 0.0f);
        workbenchPos = { 0.0f, h, 0.0f };
        hasWorkbenchPad = true;
        addProp("helipad", workbenchPos, 0.0f, 1.0f, 2.6f, false);
    } else if ((std::abs(chunk.cx) % 3 == 2) && (std::abs(chunk.cz) % 3 == 0) &&
               chunk.biome != ChunkBiome::COVE_SEA && chunk.biome != ChunkBiome::VOLCANIC_CLIFF) {
        const float px = chunk.centerWorld.x;
        const float pz = chunk.centerWorld.z;
        const Vector3 n = sampleNormal(px, pz);
        const float slope = sqrtf(std::max(0.0f, 1.0f - n.y * n.y));
        const float h = sampleHeight(px, pz);
        if (h > 0.6f && slope < 0.22f) {
            workbenchPos = { px, h + 0.04f, pz };
            hasWorkbenchPad = true;
            addProp("helipad", workbenchPos, rng.range(0.0f, PI * 2.0f), 1.0f, 2.6f, false);
        }
    }

    if (chunk.biome == ChunkBiome::COVE_SEA) {
        // Coastal fishing trawlers & emergent sea rocks
        if (rng.chance(0.55f)) {
            const float bx = x0 + rng.range(16.0f, 48.0f);
            const float bz = z0 + rng.range(16.0f, 48.0f);
            if (sampleHeight(bx, bz) < 0.15f && !isNearSpawn(bx, bz)) {
                const float yaw = rng.range(0.0f, PI * 2.0f);
                addProp("trawler_boat", Vector3{ bx, kSeaLevel - 0.1f, bz }, yaw, 1.0f, 5.5f, true);
                addBoxCol("trawler_boat", Vector3{ bx, kSeaLevel + 2.0f, bz }, Vector3{ 2.3f, 2.4f, 3.6f });
            }
        }
        const int seaRocks = rng.chance(0.6f) ? 2 : 1;
        for (int i = 0; i < seaRocks; ++i) {
            const float rx = x0 + rng.range(10.0f, 54.0f);
            const float rz = z0 + rng.range(10.0f, 54.0f);
            const float rh = sampleHeight(rx, rz);
            if (!isNearSpawn(rx, rz) && rh < 0.4f) {
                const float sc = rng.range(0.75f, 1.15f);
                addProp("coast_land_rocks_02", Vector3{ rx, kSeaLevel - 0.25f, rz }, rng.range(0.0f, PI * 2.0f), sc, 5.5f, false);
                addSphCol("sea_rock", Vector3{ rx, kSeaLevel + 0.6f * sc, rz }, 2.2f * sc);
            }
        }
    } else if (chunk.biome == ChunkBiome::VILLAGE) {
        // Andalusian whitewashed villas, dock crates, coastal palms & headland lighthouses
        const int houseCount = rng.chance(0.6f) ? 2 : 1;
        for (int i = 0; i < houseCount; ++i) {
            const float hx = x0 + rng.range(12.0f, 52.0f);
            const float hz = z0 + rng.range(12.0f, 52.0f);
            if (isNearSpawn(hx, hz) || (hasWorkbenchPad && fabsf(hx - workbenchPos.x) < 10.0f && fabsf(hz - workbenchPos.z) < 10.0f)) {
                continue;
            }
            const float hh = sampleHeight(hx, hz);
            const Vector3 hn = sampleNormal(hx, hz);
            const float hSlope = sqrtf(std::max(0.0f, 1.0f - hn.y * hn.y));
            if (hh >= 0.45f && hSlope < 0.24f) {
                const bool useA = rng.chance(0.55f);
                const float yaw = rng.range(0.0f, PI * 2.0f);
                addProp(useA ? "villa_house_a" : "villa_house_b", Vector3{ hx, hh - 0.1f, hz }, yaw, 1.0f, 5.5f, true);
                addBoxCol(useA ? "villa_a" : "villa_b", Vector3{ hx, hh + 2.6f, hz }, Vector3{ 3.4f, 2.8f, 3.0f });
            }
        }

        // Headland lighthouse on coastal cliffs overlooking the sea
        if ((chunk.seed % 5u == 0u) && !isNearSpawn(chunk.centerWorld.x, chunk.centerWorld.z)) {
            const float lx = x0 + rng.range(16.0f, 48.0f);
            const float lz = z0 + rng.range(16.0f, 48.0f);
            const float lh = sampleHeight(lx, lz);
            if (lh > 1.2f && lh < 14.0f && (!hasWorkbenchPad || fabsf(lx - workbenchPos.x) > 10.0f)) {
                addProp("lighthouse_tower", Vector3{ lx, lh - 0.15f, lz }, rng.range(0.0f, PI * 2.0f), 1.0f, 8.5f, true);
                addCylCol("lighthouse", Vector3{ lx, lh + 7.5f, lz }, 2.7f, 7.6f);
            }
        }

        // Village cargo crates, barrels, palms & Mediterranean scrub
        const int clutter = 2 + static_cast<int>(chunk.seed % 3u);
        for (int i = 0; i < clutter; ++i) {
            const float px = x0 + rng.range(8.0f, 56.0f);
            const float pz = z0 + rng.range(8.0f, 56.0f);
            if (isNearSpawn(px, pz)) continue;
            const float ph = sampleHeight(px, pz);
            if (ph < 0.35f) continue;

            const float roll = rng.nextFloat();
            const float yaw = rng.range(0.0f, PI * 2.0f);
            if (roll < 0.28f) {
                addProp("wooden_crate_01", Vector3{ px, ph, pz }, yaw, 1.8f, 0.55f, true);
                addBoxCol("crate", Vector3{ px, ph + 0.35f, pz }, Vector3{ 0.78f, 0.38f, 0.45f });
            } else if (roll < 0.48f) {
                addProp("barrel_01", Vector3{ px, ph, pz }, yaw, 1.5f, 0.60f, true);
                addCylCol("barrel", Vector3{ px, ph + 0.65f, pz }, 0.48f, 0.70f);
            } else if (roll < 0.65f) {
                const float sc = rng.range(2.6f, 3.6f);
                addProp("ammo_box", Vector3{ px, ph, pz }, yaw, sc, 0.16f, false);
            } else if (roll < 0.85f) {
                addProp("coastal_palm", Vector3{ px, ph - 0.05f, pz }, yaw, rng.range(0.95f, 1.25f), 4.2f, true);
                addCylCol("palm_trunk", Vector3{ px, ph + 2.4f, pz }, 0.45f, 2.5f);
            } else {
                addProp("mediterranean_scrub", Vector3{ px, ph, pz }, yaw, rng.range(1.1f, 1.6f), 1.8f, false);
            }
        }
    } else {
        // VOLCANIC_CLIFF and RAMBLA_CANYON
        const int rockCount = (chunk.biome == ChunkBiome::VOLCANIC_CLIFF) ? 3 : 2;
        for (int i = 0; i < rockCount; ++i) {
            const float rx = x0 + rng.range(10.0f, 54.0f);
            const float rz = z0 + rng.range(10.0f, 54.0f);
            if (isNearSpawn(rx, rz)) continue;
            const float rh = sampleHeight(rx, rz);
            if (rh < 0.35f) continue;

            const float yaw = rng.range(0.0f, PI * 2.0f);
            if (chunk.biome == ChunkBiome::VOLCANIC_CLIFF && i == 0) {
                // coastal_cliff_01 raw AABB is ~91.93m wide -> scale 0.35..0.52 gives ~32-48m ridge
                const float sc = rng.range(0.35f, 0.52f);
                addProp("coastal_cliff_01", Vector3{ rx, rh - 0.5f, rz }, yaw, sc, 46.0f, true);
                const float c = cosf(yaw);
                const float s = sinf(yaw);
                for (int k = -1; k <= 1; ++k) {
                    const float localX = static_cast<float>(k) * 24.0f * sc;
                    addSphCol("cliff_rock",
                              Vector3{ rx + localX * c, rh + 3.2f * sc, rz - localX * s },
                              5.5f * sc);
                }
            } else {
                const float sc = rng.range(1.1f, 2.0f);
                addProp("boulder_01", Vector3{ rx, rh - 0.15f, rz }, yaw, sc, 1.15f, true);
                addSphCol("boulder", Vector3{ rx, rh + 0.85f * sc, rz }, 1.05f * sc);
            }
        }

        // RF relay dishes on high ridges
        if (chunk.centerWorld.y > 7.5f && rng.chance(0.50f)) {
            const float dx = x0 + rng.range(18.0f, 46.0f);
            const float dz = z0 + rng.range(18.0f, 46.0f);
            const float dh = sampleHeight(dx, dz);
            if (dh > 6.5f) {
                addProp("rf_relay_dish", Vector3{ dx, dh - 0.05f, dz }, rng.range(0.0f, PI * 2.0f), 1.25f, 3.2f, true);
                addCylCol("rf_relay", Vector3{ dx, dh + 1.9f, dz }, 1.1f, 2.0f);
            }
        }

        // Concrete road barriers & dry scrub along canyons
        if (chunk.biome == ChunkBiome::RAMBLA_CANYON && rng.chance(0.55f)) {
            const float bx = x0 + rng.range(14.0f, 50.0f);
            const float bz = z0 + rng.range(14.0f, 50.0f);
            if (!isNearSpawn(bx, bz)) {
                const float bh = sampleHeight(bx, bz);
                addProp("concrete_road_barrier", Vector3{ bx, bh, bz }, rng.range(0.0f, PI * 2.0f), 1.15f, 2.2f, true);
                addBoxCol("barrier", Vector3{ bx, bh + 0.65f, bz }, Vector3{ 1.5f, 0.7f, 0.7f });
            }
        }

        const int scrubCount = 2 + static_cast<int>(chunk.seed % 2u);
        for (int i = 0; i < scrubCount; ++i) {
            const float sx = x0 + rng.range(6.0f, 58.0f);
            const float sz = z0 + rng.range(6.0f, 58.0f);
            if (isNearSpawn(sx, sz)) continue;
            const float sh = sampleHeight(sx, sz);
            if (sh > 0.4f) {
                addProp("mediterranean_scrub", Vector3{ sx, sh - 0.05f, sz }, rng.range(0.0f, PI * 2.0f), rng.range(1.1f, 1.7f), 1.8f, false);
            }
        }
    }

    // Scenic survey/sprint arches along coastal ridges & canyons
    if (chunk.biome != ChunkBiome::COVE_SEA && (chunk.seed % 3u == 1u) &&
        !isNearSpawn(chunk.centerWorld.x, chunk.centerWorld.z)) {
        const float gx = x0 + rng.range(18.0f, 46.0f);
        const float gz = z0 + rng.range(18.0f, 46.0f);
        const float gh = sampleHeight(gx, gz);
        if (gh > 0.6f && (!hasWorkbenchPad || fabsf(gx - workbenchPos.x) > 10.0f)) {
            addProp("race_gate", Vector3{ gx, gh - 0.05f, gz }, rng.range(0.0f, PI * 2.0f), 1.0f, 3.6f, true);
        }
    }

    // Spawn 1-2 WindVolumes per chunk matched to biome & terrain
    {
        const float wx = x0 + rng.range(16.0f, 48.0f);
        const float wz = z0 + rng.range(16.0f, 48.0f);
        const float wh = std::max(kSeaLevel, sampleHeight(wx, wz));
        WindVolume primary;
        if (chunk.biome == ChunkBiome::VOLCANIC_CLIFF) {
            primary.kind = WindVolumeKind::RIDGE_LIFT;
            const Vector3 n = sampleNormal(wx, wz);
            primary.origin = { wx, wh, wz };
            primary.dir = Vector3Normalize(Vector3{ n.x * 0.4f - 0.3f, 0.92f, n.z * 0.4f });
            primary.radius = rng.range(11.0f, 16.0f);
            primary.height = rng.range(38.0f, 54.0f);
            primary.peakSpeedMps = rng.range(7.5f, 11.5f);
        } else if (chunk.biome == ChunkBiome::RAMBLA_CANYON) {
            primary.kind = WindVolumeKind::CANYON_VENTURI;
            const float ang = rng.range(0.0f, PI * 2.0f);
            primary.origin = { wx, wh + 1.0f, wz };
            primary.dir = Vector3Normalize(Vector3{ cosf(ang), 0.12f, sinf(ang) });
            primary.radius = rng.range(10.0f, 15.0f);
            primary.height = rng.range(24.0f, 36.0f);
            primary.peakSpeedMps = rng.range(8.0f, 12.0f);
        } else {
            primary.kind = WindVolumeKind::THERMAL_COLUMN;
            primary.origin = { wx, wh, wz };
            primary.dir = { 0.0f, 1.0f, 0.0f };
            primary.radius = rng.range(9.0f, 14.0f);
            primary.height = rng.range(36.0f, 50.0f);
            primary.peakSpeedMps = rng.range(6.5f, 9.5f);
        }
        chunk.winds.push_back(primary);

        if (rng.chance(0.45f)) {
            WindVolume secondary;
            secondary.kind = WindVolumeKind::THERMAL_COLUMN;
            const float sx = x0 + rng.range(14.0f, 50.0f);
            const float sz = z0 + rng.range(14.0f, 50.0f);
            secondary.origin = { sx, std::max(kSeaLevel, sampleHeight(sx, sz)), sz };
            secondary.dir = { -0.15f, 1.0f, 0.10f };
            secondary.radius = rng.range(8.0f, 12.0f);
            secondary.height = rng.range(32.0f, 44.0f);
            secondary.peakSpeedMps = rng.range(6.0f, 8.5f);
            chunk.winds.push_back(secondary);
        }
    }

    chunk.ramBytes += chunk.props.capacity() * sizeof(PropInstance) +
                      chunk.colliders.capacity() * sizeof(ArenaCollider) +
                      chunk.winds.capacity() * sizeof(WindVolume);

    spawnChunkEncounters(chunk, encounters);
}

void WorldStreamer::spawnChunkEncounters(const TerrainChunk& chunk, std::vector<WorldEncounter>& encounters)
{
    // Keep ID generator strictly ahead of any caller-owned encounters
    int activeCount = 0;
    for (const WorldEncounter& e : encounters) {
        if (e.id >= nextEncounterId_) {
            nextEncounterId_ = e.id + 1;
        }
        if (e.chunkX == chunk.cx && e.chunkZ == chunk.cz) {
            return; // Chunk already populated (e.g. completed or protected encounter present)
        }
        if (!e.completed) {
            ++activeCount;
        }
    }

    constexpr int kMaxActiveEncounters = 20;
    if (activeCount >= kMaxActiveEncounters) {
        return;
    }

    ChunkRng rng(chunk.seed ^ 0x5A17D39Bu);
    const float x0 = static_cast<float>(chunk.cx) * kChunkSize;
    const float z0 = static_cast<float>(chunk.cz) * kChunkSize;

    int spawnedHere = 0;
    auto pushEncounter = [&](EncounterKind kind, Vector3 pos, float radius, Vector3 vel = { 0, 0, 0 }) {
        if (activeCount >= kMaxActiveEncounters || spawnedHere >= 2) {
            return false;
        }
        WorldEncounter enc;
        enc.id = nextEncounterId_++;
        enc.kind = kind;
        enc.position = pos;
        enc.radius = radius;
        enc.progress = 0.0f;
        enc.timeRemaining = (kind == EncounterKind::CORNICE_SPRINT_GATE) ? 35.0f : 0.0f;
        enc.active = true;
        enc.completed = false;
        enc.linkedEntityId = -1;
        enc.velocity = vel;
        enc.chunkX = chunk.cx;
        enc.chunkZ = chunk.cz;
        encounters.push_back(enc);
        ++activeCount;
        ++spawnedHere;
        return true;
    };

    // Workbench Cargo Deliver Pad markers near helipads
    for (const PropInstance& prop : chunk.props) {
        if (prop.modelId == "helipad") {
            pushEncounter(EncounterKind::CARGO_DELIVER_PAD,
                          Vector3{ prop.position.x, prop.position.y + 1.0f, prop.position.z },
                          5.5f);
            break;
        }
    }

    // Spawn prop-anchored encounters when matching landmark props exist in this chunk
    for (const PropInstance& prop : chunk.props) {
        if (spawnedHere >= 2 || activeCount >= kMaxActiveEncounters) {
            break;
        }
        if (prop.modelId == "rf_relay_dish") {
            pushEncounter(EncounterKind::RF_RELAY_HACK,
                          Vector3{ prop.position.x, prop.position.y + 3.5f, prop.position.z },
                          8.0f);
        } else if (prop.modelId == "race_gate") {
            pushEncounter(EncounterKind::CORNICE_SPRINT_GATE,
                          Vector3{ prop.position.x, prop.position.y + 2.2f, prop.position.z },
                          4.2f);
        } else if (prop.modelId == "trawler_boat") {
            pushEncounter(EncounterKind::RECON_SCAN,
                          Vector3{ prop.position.x, prop.position.y + 6.5f, prop.position.z },
                          8.5f);
        } else if (prop.modelId == "wooden_crate_01" && rng.chance(0.75f)) {
            pushEncounter(EncounterKind::CARGO_PICKUP,
                          Vector3{ prop.position.x, prop.position.y + 2.0f, prop.position.z },
                          5.5f);
        }
    }

    // Guarantee 1-2 dynamic encounters on chunks without landmark spawns (unless starter pad already filled slot)
    if (spawnedHere == 0 && activeCount < kMaxActiveEncounters) {
        const float ex = x0 + rng.range(16.0f, 48.0f);
        const float ez = z0 + rng.range(16.0f, 48.0f);
        const float eh = std::max(kSeaLevel, sampleHeight(ex, ez));

        if (chunk.biome == ChunkBiome::COVE_SEA) {
            if (rng.chance(0.5f)) {
                pushEncounter(EncounterKind::RIVAL_INTERCEPT,
                              Vector3{ ex, 8.0f + rng.range(0.0f, 6.0f), ez },
                              6.5f,
                              Vector3{ rng.range(-3.0f, 3.0f), 0.0f, rng.range(-3.0f, 3.0f) });
            } else {
                pushEncounter(EncounterKind::RECON_SCAN, Vector3{ ex, 6.0f, ez }, 7.5f);
            }
        } else if (chunk.biome == ChunkBiome::VILLAGE) {
            pushEncounter(EncounterKind::CARGO_PICKUP, Vector3{ ex, eh + 2.2f, ez }, 5.5f);
        } else {
            const float pick = rng.nextFloat();
            if (pick < 0.35f) {
                pushEncounter(EncounterKind::RECON_SCAN, Vector3{ ex, eh + 6.0f, ez }, 7.5f);
            } else if (pick < 0.70f) {
                pushEncounter(EncounterKind::RIVAL_INTERCEPT,
                              Vector3{ ex, eh + 8.5f, ez },
                              6.5f,
                              Vector3{ rng.range(-3.5f, 3.5f), 0.0f, rng.range(-3.5f, 3.5f) });
            } else {
                pushEncounter(EncounterKind::RF_RELAY_HACK, Vector3{ ex, eh + 3.5f, ez }, 7.5f);
            }
        }
    }
}

void WorldStreamer::update(Vector3 focusPos, std::vector<WorldEncounter>& encounters, int protectedEncounterId)
{
    const int curCx = static_cast<int>(std::floor(focusPos.x / kChunkSize));
    const int curCz = static_cast<int>(std::floor(focusPos.z / kChunkSize));

    // 1. Evict chunks outside sliding window
    for (size_t i = 0; i < activeChunks_.size();) {
        TerrainChunk& chunk = activeChunks_[i];
        const int distChebyshev = std::max(std::abs(chunk.cx - curCx), std::abs(chunk.cz - curCz));
        if (distChebyshev > windowRadius_) {
            encounters.erase(
                std::remove_if(encounters.begin(), encounters.end(),
                    [&](const WorldEncounter& e) {
                        return e.chunkX == chunk.cx &&
                               e.chunkZ == chunk.cz &&
                               e.id != protectedEncounterId &&
                               !e.completed;
                    }),
                encounters.end());

            unloadChunkMeshes(chunk);
            ++evictedChunksTotal_;
            activeChunks_.erase(activeChunks_.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            ++i;
        }
    }

    // 2. Load missing chunks inside [-windowRadius_, +windowRadius_]
    for (int dz = -windowRadius_; dz <= windowRadius_; ++dz) {
        for (int dx = -windowRadius_; dx <= windowRadius_; ++dx) {
            const int cx = curCx + dx;
            const int cz = curCz + dz;

            bool exists = false;
            for (const TerrainChunk& existing : activeChunks_) {
                if (existing.cx == cx && existing.cz == cz) {
                    exists = true;
                    break;
                }
            }
            if (exists) {
                continue;
            }

            TerrainChunk chunk;
            chunk.cx = cx;
            chunk.cz = cz;
            chunk.seed = hashChunk(cx, cz);

            buildChunkMeshes(chunk);
            generateChunkContents(chunk, encounters);
            activeChunks_.push_back(std::move(chunk));
        }
    }

    lastFocusCx_ = curCx;
    lastFocusCz_ = curCz;
    hasFocus_ = true;
}

const std::vector<TerrainChunk>& WorldStreamer::getActiveChunks() const
{
    return activeChunks_;
}

void WorldStreamer::gatherNearbyColliders(Vector3 pos, float radius, std::vector<const ArenaCollider*>& out) const
{
    out.clear();
    const float r = std::max(0.0f, radius);

    for (const TerrainChunk& chunk : activeChunks_) {
        const float minX = static_cast<float>(chunk.cx) * kChunkSize;
        const float maxX = minX + kChunkSize;
        const float minZ = static_cast<float>(chunk.cz) * kChunkSize;
        const float maxZ = minZ + kChunkSize;

        const float nearX = Clamp(pos.x, minX, maxX);
        const float nearZ = Clamp(pos.z, minZ, maxZ);
        const float dx = pos.x - nearX;
        const float dz = pos.z - nearZ;
        const float pad = r + 14.0f;
        if (dx * dx + dz * dz > pad * pad) {
            continue;
        }

        for (const ArenaCollider& col : chunk.colliders) {
            if (!col.solid) {
                continue;
            }
            const float limit = r + colliderEffectiveRadius(col);
            if (Vector3DistanceSqr(pos, col.center) <= limit * limit) {
                out.push_back(&col);
            }
        }
    }
}

void WorldStreamer::gatherActiveProps(std::vector<const PropInstance*>& out) const
{
    out.clear();
    for (const TerrainChunk& chunk : activeChunks_) {
        for (const PropInstance& prop : chunk.props) {
            out.push_back(&prop);
        }
    }
}

void WorldStreamer::gatherActiveWinds(std::vector<WindVolume>& out) const
{
    out.clear();
    for (const TerrainChunk& chunk : activeChunks_) {
        for (const WindVolume& vol : chunk.winds) {
            out.push_back(vol);
        }
    }
}

StreamingStats WorldStreamer::getStats(float fps, float frameMs) const
{
    StreamingStats stats;
    stats.activeChunks = static_cast<int>(activeChunks_.size());
    stats.evictedChunksTotal = evictedChunksTotal_;

    size_t totalBytes = demHeights_.capacity() * sizeof(float);
    for (const TerrainChunk& chunk : activeChunks_) {
        stats.activeColliders += static_cast<int>(chunk.colliders.size());
        stats.visibleProps += static_cast<int>(chunk.props.size());
        totalBytes += chunk.ramBytes;
    }

    stats.estimatedRamKb = totalBytes / 1024u;
    stats.fps = fps;
    stats.frameMs = frameMs;
    return stats;
}

} // namespace quad

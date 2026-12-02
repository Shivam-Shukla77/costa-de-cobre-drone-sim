#include "engine/render_engine.hpp"
#include "engine/model_loader.hpp"
#include "engine/prop_animator.hpp"
#include "engine/world_streamer.hpp"

#include <rlgl.h>
#include <raymath.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>

namespace fs = std::filesystem;

namespace quad {
namespace {

constexpr const char* kPanoramaBaseDir = "D:/3d moddeling/r3d/examples/resources/panorama/";

bool containsAsciiInsensitive(const std::string& haystack, const char* lowerNeedle)
{
    if (!lowerNeedle || lowerNeedle[0] == '\0') {
        return true;
    }
    const size_t nLen = std::strlen(lowerNeedle);
    if (haystack.size() < nLen) {
        return false;
    }
    const size_t limit = haystack.size() - nLen;
    for (size_t i = 0; i <= limit; ++i) {
        bool match = true;
        for (size_t j = 0; j < nLen; ++j) {
            const char hc = static_cast<char>(std::tolower(static_cast<unsigned char>(haystack[i + j])));
            if (hc != lowerNeedle[j]) {
                match = false;
                break;
            }
        }
        if (match) {
            return true;
        }
    }
    return false;
}

std::string toLowerAscii(std::string str)
{
    std::transform(str.begin(), str.end(), str.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return str;
}

bool containsAscii(const std::string& value, const std::string& needle)
{
    return value.find(needle) != std::string::npos;
}

struct ForwardTerrainLighting {
    Vector3 sunDir;
    Vector3 sunColor;
    Vector3 skyAmbient;
    Vector3 groundAmbient;
    Vector3 fogColor;
    bool fogEnabled;
};

ForwardTerrainLighting lightingForTheme(SkyTheme theme)
{
    switch (theme) {
        case SkyTheme::DAYLIGHT_SKY:
            return ForwardTerrainLighting{
                Vector3Normalize(Vector3{ 0.45f, 0.95f, 0.35f }),
                Vector3{ 0.58f, 0.56f, 0.50f },
                Vector3{ 0.80f, 0.88f, 0.98f },
                Vector3{ 0.54f, 0.50f, 0.44f },
                Vector3{ 168.0f / 255.0f, 206.0f / 255.0f, 238.0f / 255.0f },
                true
            };
        case SkyTheme::INDOOR_HANGAR:
            return ForwardTerrainLighting{
                Vector3Normalize(Vector3{ 0.25f, 1.00f, 0.28f }),
                Vector3{ 0.48f, 0.50f, 0.56f },
                Vector3{ 0.56f, 0.62f, 0.72f },
                Vector3{ 0.38f, 0.36f, 0.34f },
                Vector3{ 24.0f / 255.0f, 28.0f / 255.0f, 38.0f / 255.0f },
                false
            };
        case SkyTheme::OUTDOOR_GOLDEN:
        default:
            return ForwardTerrainLighting{
                Vector3Normalize(Vector3{ 0.55f, 0.68f, 0.48f }),
                Vector3{ 0.64f, 0.55f, 0.40f },
                Vector3{ 0.78f, 0.84f, 0.92f },
                Vector3{ 0.56f, 0.48f, 0.40f },
                Vector3{ 232.0f / 255.0f, 188.0f / 255.0f, 140.0f / 255.0f },
                true
            };
    }
}

Shader createForwardTerrainShader()
{
    const int glVer = rlGetVersion();

    const char* vsCode = nullptr;
    const char* fsCode = nullptr;

    if (glVer == RL_OPENGL_ES_20) {
        vsCode =
            "#version 100\n"
            "precision highp float;\n"
            "attribute vec3 vertexPosition;\n"
            "attribute vec2 vertexTexCoord;\n"
            "attribute vec3 vertexNormal;\n"
            "attribute vec4 vertexColor;\n"
            "varying vec2 fragTexCoord;\n"
            "varying vec3 fragNormal;\n"
            "varying vec3 fragWorldPos;\n"
            "varying vec4 fragColor;\n"
            "uniform mat4 mvp;\n"
            "void main() {\n"
            "    fragTexCoord = vertexTexCoord;\n"
            "    fragNormal = vertexNormal;\n"
            "    fragWorldPos = vertexPosition;\n"
            "    fragColor = vertexColor;\n"
            "    gl_Position = mvp * vec4(vertexPosition, 1.0);\n"
            "}\n";
        fsCode =
            "#version 100\n"
            "#ifdef GL_FRAGMENT_PRECISION_HIGH\n"
            "precision highp float;\n"
            "#else\n"
            "precision mediump float;\n"
            "#endif\n"
            "varying vec2 fragTexCoord;\n"
            "varying vec3 fragNormal;\n"
            "varying vec3 fragWorldPos;\n"
            "varying vec4 fragColor;\n"
            "uniform sampler2D texture0;\n"
            "uniform vec4 colDiffuse;\n"
            "uniform vec3 uSunDir;\n"
            "uniform vec3 uSunColor;\n"
            "uniform vec3 uSkyAmbient;\n"
            "uniform vec3 uGroundAmbient;\n"
            "uniform vec3 uCamPos;\n"
            "uniform vec3 uFogColor;\n"
            "uniform vec2 uFogRange;\n"
            "void main() {\n"
            "    vec4 texelColor = texture2D(texture0, fragTexCoord);\n"
            "    vec3 n = normalize(fragNormal);\n"
            "    float ndl = max(dot(n, uSunDir), 0.0);\n"
            "    float hemi = 0.5 + 0.5 * n.y;\n"
            "    vec3 lit = mix(uGroundAmbient, uSkyAmbient, hemi) + uSunColor * ndl;\n"
            "    vec3 rgb = min(texelColor.rgb * colDiffuse.rgb * fragColor.rgb * lit, vec3(1.0));\n"
            "    float dist = length(fragWorldPos - uCamPos);\n"
            "    float fogT = clamp((dist - uFogRange.x) / max(1.0, uFogRange.y - uFogRange.x), 0.0, 1.0);\n"
            "    gl_FragColor = vec4(mix(rgb, uFogColor, fogT), texelColor.a * colDiffuse.a * fragColor.a);\n"
            "}\n";
    } else if (glVer == RL_OPENGL_21) {
        vsCode =
            "#version 120\n"
            "attribute vec3 vertexPosition;\n"
            "attribute vec2 vertexTexCoord;\n"
            "attribute vec3 vertexNormal;\n"
            "attribute vec4 vertexColor;\n"
            "varying vec2 fragTexCoord;\n"
            "varying vec3 fragNormal;\n"
            "varying vec3 fragWorldPos;\n"
            "varying vec4 fragColor;\n"
            "uniform mat4 mvp;\n"
            "void main() {\n"
            "    fragTexCoord = vertexTexCoord;\n"
            "    fragNormal = vertexNormal;\n"
            "    fragWorldPos = vertexPosition;\n"
            "    fragColor = vertexColor;\n"
            "    gl_Position = mvp * vec4(vertexPosition, 1.0);\n"
            "}\n";
        fsCode =
            "#version 120\n"
            "varying vec2 fragTexCoord;\n"
            "varying vec3 fragNormal;\n"
            "varying vec3 fragWorldPos;\n"
            "varying vec4 fragColor;\n"
            "uniform sampler2D texture0;\n"
            "uniform vec4 colDiffuse;\n"
            "uniform vec3 uSunDir;\n"
            "uniform vec3 uSunColor;\n"
            "uniform vec3 uSkyAmbient;\n"
            "uniform vec3 uGroundAmbient;\n"
            "uniform vec3 uCamPos;\n"
            "uniform vec3 uFogColor;\n"
            "uniform vec2 uFogRange;\n"
            "void main() {\n"
            "    vec4 texelColor = texture2D(texture0, fragTexCoord);\n"
            "    vec3 n = normalize(fragNormal);\n"
            "    float ndl = max(dot(n, uSunDir), 0.0);\n"
            "    float hemi = 0.5 + 0.5 * n.y;\n"
            "    vec3 lit = mix(uGroundAmbient, uSkyAmbient, hemi) + uSunColor * ndl;\n"
            "    vec3 rgb = min(texelColor.rgb * colDiffuse.rgb * fragColor.rgb * lit, vec3(1.0));\n"
            "    float dist = length(fragWorldPos - uCamPos);\n"
            "    float fogT = clamp((dist - uFogRange.x) / max(1.0, uFogRange.y - uFogRange.x), 0.0, 1.0);\n"
            "    gl_FragColor = vec4(mix(rgb, uFogColor, fogT), texelColor.a * colDiffuse.a * fragColor.a);\n"
            "}\n";
    } else if (glVer == RL_OPENGL_ES_30) {
        vsCode =
            "#version 300 es\n"
            "precision highp float;\n"
            "in vec3 vertexPosition;\n"
            "in vec2 vertexTexCoord;\n"
            "in vec3 vertexNormal;\n"
            "in vec4 vertexColor;\n"
            "out vec2 fragTexCoord;\n"
            "out vec3 fragNormal;\n"
            "out vec3 fragWorldPos;\n"
            "out vec4 fragColor;\n"
            "uniform mat4 mvp;\n"
            "void main() {\n"
            "    fragTexCoord = vertexTexCoord;\n"
            "    fragNormal = vertexNormal;\n"
            "    fragWorldPos = vertexPosition;\n"
            "    fragColor = vertexColor;\n"
            "    gl_Position = mvp * vec4(vertexPosition, 1.0);\n"
            "}\n";
        fsCode =
            "#version 300 es\n"
            "#ifdef GL_FRAGMENT_PRECISION_HIGH\n"
            "precision highp float;\n"
            "#else\n"
            "precision mediump float;\n"
            "#endif\n"
            "in vec2 fragTexCoord;\n"
            "in vec3 fragNormal;\n"
            "in vec3 fragWorldPos;\n"
            "in vec4 fragColor;\n"
            "out vec4 finalColor;\n"
            "uniform sampler2D texture0;\n"
            "uniform vec4 colDiffuse;\n"
            "uniform vec3 uSunDir;\n"
            "uniform vec3 uSunColor;\n"
            "uniform vec3 uSkyAmbient;\n"
            "uniform vec3 uGroundAmbient;\n"
            "uniform vec3 uCamPos;\n"
            "uniform vec3 uFogColor;\n"
            "uniform vec2 uFogRange;\n"
            "void main() {\n"
            "    vec4 texelColor = texture(texture0, fragTexCoord);\n"
            "    vec3 n = normalize(fragNormal);\n"
            "    float ndl = max(dot(n, uSunDir), 0.0);\n"
            "    float hemi = 0.5 + 0.5 * n.y;\n"
            "    vec3 lit = mix(uGroundAmbient, uSkyAmbient, hemi) + uSunColor * ndl;\n"
            "    vec3 rgb = min(texelColor.rgb * colDiffuse.rgb * fragColor.rgb * lit, vec3(1.0));\n"
            "    float dist = length(fragWorldPos - uCamPos);\n"
            "    float fogT = clamp((dist - uFogRange.x) / max(1.0, uFogRange.y - uFogRange.x), 0.0, 1.0);\n"
            "    finalColor = vec4(mix(rgb, uFogColor, fogT), texelColor.a * colDiffuse.a * fragColor.a);\n"
            "}\n";
    } else {
        vsCode =
            "#version 330\n"
            "in vec3 vertexPosition;\n"
            "in vec2 vertexTexCoord;\n"
            "in vec3 vertexNormal;\n"
            "in vec4 vertexColor;\n"
            "out vec2 fragTexCoord;\n"
            "out vec3 fragNormal;\n"
            "out vec3 fragWorldPos;\n"
            "out vec4 fragColor;\n"
            "uniform mat4 mvp;\n"
            "void main() {\n"
            "    fragTexCoord = vertexTexCoord;\n"
            "    fragNormal = vertexNormal;\n"
            "    fragWorldPos = vertexPosition;\n"
            "    fragColor = vertexColor;\n"
            "    gl_Position = mvp * vec4(vertexPosition, 1.0);\n"
            "}\n";
        fsCode =
            "#version 330\n"
            "in vec2 fragTexCoord;\n"
            "in vec3 fragNormal;\n"
            "in vec3 fragWorldPos;\n"
            "in vec4 fragColor;\n"
            "out vec4 finalColor;\n"
            "uniform sampler2D texture0;\n"
            "uniform vec4 colDiffuse;\n"
            "uniform vec3 uSunDir;\n"
            "uniform vec3 uSunColor;\n"
            "uniform vec3 uSkyAmbient;\n"
            "uniform vec3 uGroundAmbient;\n"
            "uniform vec3 uCamPos;\n"
            "uniform vec3 uFogColor;\n"
            "uniform vec2 uFogRange;\n"
            "void main() {\n"
            "    vec4 texelColor = texture(texture0, fragTexCoord);\n"
            "    vec3 n = normalize(fragNormal);\n"
            "    float ndl = max(dot(n, uSunDir), 0.0);\n"
            "    float hemi = 0.5 + 0.5 * n.y;\n"
            "    vec3 lit = mix(uGroundAmbient, uSkyAmbient, hemi) + uSunColor * ndl;\n"
            "    vec3 rgb = min(texelColor.rgb * colDiffuse.rgb * fragColor.rgb * lit, vec3(1.0));\n"
            "    float dist = length(fragWorldPos - uCamPos);\n"
            "    float fogT = clamp((dist - uFogRange.x) / max(1.0, uFogRange.y - uFogRange.x), 0.0, 1.0);\n"
            "    finalColor = vec4(mix(rgb, uFogColor, fogT), texelColor.a * colDiffuse.a * fragColor.a);\n"
            "}\n";
    }

    return LoadShaderFromMemory(vsCode, fsCode);
}

void applyForwardTerrainShaderUniforms(const Shader& shader, SkyTheme theme, float drawDistance)
{
    if (shader.id == 0 || shader.id == rlGetShaderIdDefault()) {
        return;
    }

    const ForwardTerrainLighting lit = lightingForTheme(theme);
    const int locSunDir = GetShaderLocation(shader, "uSunDir");
    const int locSunCol = GetShaderLocation(shader, "uSunColor");
    const int locSkyAmb = GetShaderLocation(shader, "uSkyAmbient");
    const int locGndAmb = GetShaderLocation(shader, "uGroundAmbient");
    const int locFogCol = GetShaderLocation(shader, "uFogColor");
    const int locFogRng = GetShaderLocation(shader, "uFogRange");

    if (locSunDir >= 0) SetShaderValue(shader, locSunDir, &lit.sunDir, SHADER_UNIFORM_VEC3);
    if (locSunCol >= 0) SetShaderValue(shader, locSunCol, &lit.sunColor, SHADER_UNIFORM_VEC3);
    if (locSkyAmb >= 0) SetShaderValue(shader, locSkyAmb, &lit.skyAmbient, SHADER_UNIFORM_VEC3);
    if (locGndAmb >= 0) SetShaderValue(shader, locGndAmb, &lit.groundAmbient, SHADER_UNIFORM_VEC3);
    if (locFogCol >= 0) SetShaderValue(shader, locFogCol, &lit.fogColor, SHADER_UNIFORM_VEC3);
    if (locFogRng >= 0) {
        const float fogRange[2] = {
            lit.fogEnabled ? (drawDistance * 0.56f) : 99999.0f,
            lit.fogEnabled ? (drawDistance * 1.02f) : 100000.0f
        };
        SetShaderValue(shader, locFogRng, fogRange, SHADER_UNIFORM_VEC2);
    }
}

void updateForwardTerrainCamPos(const Shader& shader, Vector3 camPos)
{
    if (shader.id == 0 || shader.id == rlGetShaderIdDefault()) {
        return;
    }
    const int locCamPos = GetShaderLocation(shader, "uCamPos");
    if (locCamPos >= 0) {
        SetShaderValue(shader, locCamPos, &camPos, SHADER_UNIFORM_VEC3);
    }
}

TextureFilter textureFilterForPreset(QualityPreset preset)
{
    switch (preset) {
        case QualityPreset::PI_3A_TURBO: return TEXTURE_FILTER_BILINEAR;
        case QualityPreset::BALANCED:    return TEXTURE_FILTER_TRILINEAR;
        case QualityPreset::HIGH_PBR:    return TEXTURE_FILTER_ANISOTROPIC_8X;
        default:                         return TEXTURE_FILTER_TRILINEAR;
    }
}

const char* skyFilenameForTheme(SkyTheme theme)
{
    switch (theme) {
        case SkyTheme::DAYLIGHT_SKY:   return "sky.hdr";
        case SkyTheme::OUTDOOR_GOLDEN: return "outdoor.hdr";
        case SkyTheme::INDOOR_HANGAR:  return "indoor.hdr";
        default:                       return "outdoor.hdr";
    }
}

size_t skyIndexForTheme(SkyTheme theme)
{
    switch (theme) {
        case SkyTheme::DAYLIGHT_SKY:   return 0;
        case SkyTheme::OUTDOOR_GOLDEN: return 1;
        case SkyTheme::INDOOR_HANGAR:  return 2;
        default:                       return 1;
    }
}

Color forwardSkyColorForTheme(SkyTheme theme)
{
    switch (theme) {
        case SkyTheme::DAYLIGHT_SKY:   return Color{ 168, 206, 238, 255 };
        case SkyTheme::OUTDOOR_GOLDEN: return Color{ 232, 188, 140, 255 };
        case SkyTheme::INDOOR_HANGAR:  return Color{ 24, 28, 38, 255 };
        default:                       return Color{ 232, 188, 140, 255 };
    }
}

R3D_Material makeEmissiveMaterial(Color baseColor, Color emissiveColor, float energy, float roughness = 0.25f, float metalness = 0.2f)
{
    R3D_Material mat = R3D_GetDefaultMaterial();
    mat.albedo.color = baseColor;
    mat.emission.color = emissiveColor;
    mat.emission.energy = energy;
    mat.orm.roughness = roughness;
    mat.orm.metalness = metalness;
    return mat;
}

void enforcePresetSettings(RenderSettings& s)
{
    switch (s.qualityPreset) {
        case QualityPreset::PI_3A_TURBO:
            s.forwardLowSpec = true;
            s.renderScale = 0.55f;
            s.enableShadows = false;
            s.enableSsao = false;
            s.enableBloom = false;
            s.shadowCadence = 0;
            s.drawDistance = 140.0f;
            break;

        case QualityPreset::BALANCED:
            s.forwardLowSpec = false;
            s.renderScale = 0.75f;
            s.enableShadows = true;
            s.enableSsao = false;
            s.enableBloom = false;
            s.shadowCadence = 2;
            s.drawDistance = 210.0f;
            break;

        case QualityPreset::HIGH_PBR:
            s.forwardLowSpec = false;
            s.renderScale = 1.0f;
            s.enableShadows = true;
            s.enableSsao = true;
            s.enableBloom = true;
            s.shadowCadence = 1;
            s.drawDistance = 280.0f;
            break;
    }
}

Quaternion rotationFromUpToDir(Vector3 dir)
{
    const float lenSq = Vector3LengthSqr(dir);
    if (lenSq < 1e-6f) {
        return QuaternionIdentity();
    }
    const Vector3 d = Vector3Scale(dir, 1.0f / std::sqrt(lenSq));
    const Vector3 up = { 0.0f, 1.0f, 0.0f };
    const float dot = std::clamp(Vector3DotProduct(up, d), -1.0f, 1.0f);
    if (dot > 0.9995f) {
        return QuaternionIdentity();
    }
    if (dot < -0.9995f) {
        return QuaternionFromAxisAngle(Vector3{ 1.0f, 0.0f, 0.0f }, PI);
    }
    const Vector3 axis = Vector3Normalize(Vector3CrossProduct(up, d));
    return QuaternionFromAxisAngle(axis, std::acos(dot));
}

} // namespace

RenderEngine::~RenderEngine()
{
    shutdown();
}

bool RenderEngine::init(int screenW, int screenH, QualityPreset initialPreset)
{
    if (initialized_) {
        return true;
    }

    screenW_ = std::max(1, screenW);
    screenH_ = std::max(1, screenH);

    settings_.qualityPreset = initialPreset;
    enforcePresetSettings(settings_);
    const bool isPiLowSpec = (settings_.qualityPreset == QualityPreset::PI_3A_TURBO);

    // RAGE-style R3D startup memory/FPS optimization before R3D_Init
    R3D_SetHint(R3D_HINT_SHADOW_DIR_SIZE, isPiLowSpec ? 512 : 1024);
    R3D_SetHint(R3D_HINT_SHADOW_SPOT_SIZE, isPiLowSpec ? 256 : 512);
    R3D_SetHint(R3D_HINT_SHADOW_OMNI_SIZE, isPiLowSpec ? 64 : 256);
    R3D_SetHint(R3D_HINT_DEFAULT_VIEWPORT_WIDTH, screenW_);
    R3D_SetHint(R3D_HINT_DEFAULT_VIEWPORT_HEIGHT, screenH_);
    R3D_SetHint(R3D_HINT_IBL_IRRADIANCE_SIZE, isPiLowSpec ? 4 : 16);
    R3D_SetHint(R3D_HINT_IBL_PREFILTER_SIZE, isPiLowSpec ? 8 : 64);
    R3D_SetHint(R3D_HINT_MESH_VERTEX_BUFFER_CAPACITY, isPiLowSpec ? 16384 : 65536);
    R3D_SetHint(R3D_HINT_MESH_INDEX_BUFFER_CAPACITY, isPiLowSpec ? 32768 : 131072);
    R3D_SetHint(R3D_HINT_DRAW_CALL_CAPACITY, isPiLowSpec ? 256 : 1024);
    R3D_SetHint(R3D_HINT_PROBE_ILLUMINATION_MAX_ACTIVE, isPiLowSpec ? 1 : 32);
    R3D_SetHint(R3D_HINT_PROBE_REFLECTION_MAX_ACTIVE, isPiLowSpec ? 1 : 8);

    if (!R3D_Init()) {
        TraceLog(LOG_ERROR, "RenderEngine: R3D_Init failed");
        return false;
    }

    R3D_SetTextureFilter(textureFilterForPreset(settings_.qualityPreset));

    // Raylib forward-mode terrain material with sunlit directional + hemisphere ambient shader
    terrainRlMat_ = LoadMaterialDefault();
    terrainRlMat_.maps[MATERIAL_MAP_DIFFUSE].color = WHITE;
    {
        Shader terrainShader = createForwardTerrainShader();
        if (IsShaderValid(terrainShader)) {
            terrainRlMat_.shader = terrainShader;
            applyForwardTerrainShaderUniforms(terrainRlMat_.shader, settings_.skyTheme, settings_.drawDistance);
        }
    }
    terrainRlMatLoaded_ = true;

    // Mediterranean sea & procedural helper/fallback meshes
    seaMesh_ = R3D_GenMeshPlane(640.0f, 640.0f, 1, 1);
    seaMesh_.shadowCastMode = R3D_SHADOW_CAST_DISABLED;

    groundMat_ = R3D_GetDefaultMaterial();
    groundMat_.albedo.color = Color{ 195, 168, 134, 255 };
    groundMat_.orm.roughness = 0.84f;
    groundMat_.orm.metalness = 0.03f;
    groundMat_.orm.specular = 0.42f;
    groundMat_.uvScale = Vector2{ 24.0f, 24.0f };

    terrainPbrMat_ = groundMat_;
    terrainPbrMat_.albedo.color = Color{ 244, 238, 228, 255 };
    terrainPbrMat_.uvScale = Vector2{ 1.0f, 1.0f };

    seaMat_ = R3D_GetDefaultMaterial();
    seaMat_.albedo.color = Color{ 18, 86, 122, 255 };
    seaMat_.orm.roughness = 0.14f;
    seaMat_.orm.metalness = 0.08f;
    seaMat_.orm.specular = 0.88f;

    padBaseMesh_ = R3D_GenMeshCylinder(2.4f, 0.08f, 32);

    gateTorusMesh_ = R3D_GenMeshTorus(1.65f, 0.09f, 32, 12);
    gatePylonMesh_ = R3D_GenMeshCylinder(0.11f, 1.0f, 12);
    gateBeaconMesh_ = R3D_GenMeshSphere(0.18f, 14, 10);

    orbMesh_ = R3D_GenMeshSphere(0.36f, 16, 16);
    batteryMesh_ = R3D_GenMeshCube(0.44f, 0.62f, 0.32f);

    droneFallbackBodyMesh_ = R3D_GenMeshCube(0.55f, 0.14f, 0.72f);
    droneFallbackRotorMesh_ = R3D_GenMeshCylinder(0.28f, 0.02f, 14);

    windRingMesh_ = R3D_GenMeshTorus(1.0f, 0.035f, 28, 8);
    windRingMesh_.shadowCastMode = R3D_SHADOW_CAST_DISABLED;
    windStreakMesh_ = R3D_GenMeshCylinder(0.035f, 1.0f, 8);
    windStreakMesh_.shadowCastMode = R3D_SHADOW_CAST_DISABLED;
    relayDishMesh_ = R3D_GenMeshCylinder(0.75f, 0.18f, 16);

    // GPU instancing buffer for streamed world props
    propInstanceBuf_ = R3D_LoadInstanceBuffer(
        kMaxPropInstances,
        R3D_INSTANCE_POSITION | R3D_INSTANCE_ROTATION | R3D_INSTANCE_SCALE
    );
    batchedPos_.reserve(kMaxPropInstances);
    batchedRot_.reserve(kMaxPropInstances);
    batchedScale_.reserve(kMaxPropInstances);
    propGroups_.reserve(32);
    propBatches_.reserve(32);

    // Instanced particle mesh & GPU buffer
    particleMesh_ = R3D_GenMeshSphere(0.5f, 8, 8);
    particleMesh_.shadowCastMode = R3D_SHADOW_CAST_DISABLED;

    particleMat_ = R3D_GetDefaultMaterial();
    particleMat_.albedo.color = WHITE;
    particleMat_.transparencyMode = R3D_TRANSPARENCY_BLEND;
    particleMat_.blendMode = R3D_BLEND_ALPHA;
    particleMat_.unlit = true;

    particleInstances_ = R3D_LoadInstanceBuffer(
        kMaxParticles,
        R3D_INSTANCE_POSITION | R3D_INSTANCE_SCALE | R3D_INSTANCE_COLOR
    );
    particles_.reserve(kMaxParticles);

    // Almería Mediterranean warm sunlight & cool sea bounce rim + drone spotlight
    // Shadow maps are deferred/lazy-allocated so PI_3A_TURBO consumes 0 MB shadow VRAM
    keyLight_ = R3D_CreateDirLight(
        Vector3Normalize(Vector3{ -0.55f, -0.68f, -0.48f }),
        Color{ 255, 236, 200, 255 },
        2.85f
    );
    if (!settings_.forwardLowSpec && settings_.enableShadows) {
        keyShadow_ = R3D_LoadShadowMap(R3D_LIGHT_DIR);
        keyShadow_.softness = 2.0f;
    }

    rimLight_ = R3D_CreateDirLight(
        Vector3Normalize(Vector3{ 0.60f, -0.45f, 0.68f }),
        Color{ 118, 168, 225, 255 },
        0.92f
    );

    spotLight_ = R3D_CreateSpotLight(
        Vector3{ 0.0f, 1.0f, 0.0f },
        Vector3{ 0.0f, -0.2f, -1.0f },
        42.0f,
        Color{ 255, 232, 195, 255 },
        9.5f
    );
    spotLight_.innerCutOff = 14.0f;
    spotLight_.outerCutOff = 28.0f;
    spotLight_.falloff = 1.2f;
    if (!settings_.forwardLowSpec && settings_.enableShadows &&
        settings_.qualityPreset == QualityPreset::HIGH_PBR) {
        spotShadow_ = R3D_LoadShadowMap(R3D_LIGHT_SPOT);
        spotShadow_.softness = 2.2f;
    }

    // Default camera setup
    camera_ = {};
    camera_.position = smoothCamPos_;
    camera_.target = smoothCamTarget_;
    camera_.up = Vector3{ 0.0f, 1.0f, 0.0f };
    camera_.fovy = 62.0f;
    camera_.projection = CAMERA_PERSPECTIVE;

    initialized_ = true;

    applySettings(settings_);
    return true;
}

void RenderEngine::shutdown()
{
    if (!initialized_) {
        return;
    }

    R3D_Environment* env = R3D_GetEnvironment(nullptr);
    if (env) {
        env->background.sky = R3D_Cubemap{};
        env->ambient.map = R3D_AmbientMap{};
    }

    for (SkyCacheEntry& entry : skyCache_) {
        if (entry.valid) {
            R3D_UnloadAmbientMap(entry.ambient);
            R3D_UnloadCubemap(entry.cubemap);
        }
        entry = {};
    }

    unloadGroundTextures();

    if (terrainRlMatLoaded_) {
        UnloadMaterial(terrainRlMat_);
        terrainRlMat_ = {};
        terrainRlMatLoaded_ = false;
    }

    if (R3D_IsShadowMapValid(spotShadow_)) {
        R3D_UnloadShadowMap(spotShadow_);
    }
    if (R3D_IsShadowMapValid(keyShadow_)) {
        R3D_UnloadShadowMap(keyShadow_);
    }
    spotShadow_ = {};
    keyShadow_ = {};

    R3D_UnloadInstanceBuffer(propInstanceBuf_);
    propInstanceBuf_ = {};
    batchedPos_.clear();
    batchedRot_.clear();
    batchedScale_.clear();
    propGroups_.clear();
    propBatches_.clear();

    R3D_UnloadInstanceBuffer(particleInstances_);
    particleInstances_ = {};
    particles_.clear();

    auto safeUnloadMesh = [](R3D_Mesh& mesh) {
        if (R3D_IsMeshValid(mesh)) {
            R3D_UnloadMesh(mesh);
        }
        mesh = {};
    };

    safeUnloadMesh(particleMesh_);
    safeUnloadMesh(relayDishMesh_);
    safeUnloadMesh(windStreakMesh_);
    safeUnloadMesh(windRingMesh_);
    safeUnloadMesh(droneFallbackRotorMesh_);
    safeUnloadMesh(droneFallbackBodyMesh_);
    safeUnloadMesh(batteryMesh_);
    safeUnloadMesh(orbMesh_);
    safeUnloadMesh(gateBeaconMesh_);
    safeUnloadMesh(gatePylonMesh_);
    safeUnloadMesh(gateTorusMesh_);
    safeUnloadMesh(padBaseMesh_);
    safeUnloadMesh(seaMesh_);

    R3D_Close();

    camInitialized_ = false;
    initialized_ = false;
}

void RenderEngine::ensureSkyLoaded(SkyTheme theme)
{
    if (settings_.forwardLowSpec || settings_.qualityPreset == QualityPreset::PI_3A_TURBO) {
        return;
    }

    const size_t idx = skyIndexForTheme(theme);
    SkyCacheEntry& entry = skyCache_[idx];
    if (entry.attempted) {
        return;
    }
    entry.attempted = true;

    const std::string fullPath = std::string(kPanoramaBaseDir) + skyFilenameForTheme(theme);
    if (!FileExists(fullPath.c_str())) {
        TraceLog(LOG_WARNING, "RenderEngine: HDRI skybox not found: %s", fullPath.c_str());
        return;
    }

    R3D_Cubemap sky = R3D_LoadCubemap(fullPath.c_str(), R3D_CUBEMAP_LAYOUT_PANORAMA);
    if (sky.texture == 0 || sky.size <= 0) {
        TraceLog(LOG_WARNING, "RenderEngine: Failed to load HDRI cubemap: %s", fullPath.c_str());
        return;
    }

    R3D_AmbientMap ambient = R3D_GenAmbientMap(sky, R3D_AMBIENT_ILLUMINATION | R3D_AMBIENT_REFLECTION);
    entry.cubemap = sky;
    entry.ambient = ambient;
    entry.valid = true;
}

void RenderEngine::applySettings(const RenderSettings& settings)
{
    settings_ = settings;
    enforcePresetSettings(settings_);

    if (!initialized_) {
        return;
    }

    R3D_SetTextureFilter(textureFilterForPreset(settings_.qualityPreset));
    R3D_SetRenderScale(nullptr, settings_.renderScale);

    if (settings_.qualityPreset == QualityPreset::PI_3A_TURBO) {
        R3D_SetAntiAliasingMode(nullptr, R3D_ANTI_ALIASING_MODE_NONE);
    } else if (settings_.qualityPreset == QualityPreset::BALANCED) {
        R3D_SetAntiAliasingMode(nullptr, R3D_ANTI_ALIASING_MODE_FXAA);
        R3D_SetAntiAliasingPreset(nullptr, R3D_ANTI_ALIASING_PRESET_LOW);
    } else {
        R3D_SetAntiAliasingMode(nullptr, R3D_ANTI_ALIASING_MODE_FXAA);
        R3D_SetAntiAliasingPreset(nullptr, R3D_ANTI_ALIASING_PRESET_HIGH);
    }

    if (terrainRlMatLoaded_) {
        applyForwardTerrainShaderUniforms(terrainRlMat_.shader, settings_.skyTheme, settings_.drawDistance);
    }

    if (settings_.forwardLowSpec) {
        // Release heavy PBR ground maps, shadow maps & HDRI cubemaps to keep Pi 3A+ < 64 MB
        unloadGroundTextures();
        if (R3D_IsShadowMapValid(spotShadow_)) {
            R3D_UnloadShadowMap(spotShadow_);
            spotShadow_ = {};
        }
        if (R3D_IsShadowMapValid(keyShadow_)) {
            R3D_UnloadShadowMap(keyShadow_);
            keyShadow_ = {};
        }
        if (R3D_Environment* env = R3D_GetEnvironment(nullptr)) {
            env->background.sky = R3D_Cubemap{};
            env->ambient.map = R3D_AmbientMap{};
        }
        for (SkyCacheEntry& entry : skyCache_) {
            if (entry.valid) {
                R3D_UnloadAmbientMap(entry.ambient);
                R3D_UnloadCubemap(entry.cubemap);
            }
            entry = {};
        }
        return;
    }

    if (settings_.enableShadows && !R3D_IsShadowMapValid(keyShadow_)) {
        keyShadow_ = R3D_LoadShadowMap(R3D_LIGHT_DIR);
        keyShadow_.softness = 2.0f;
    }
    if (settings_.enableShadows && settings_.qualityPreset == QualityPreset::HIGH_PBR) {
        if (!R3D_IsShadowMapValid(spotShadow_)) {
            spotShadow_ = R3D_LoadShadowMap(R3D_LIGHT_SPOT);
            spotShadow_.softness = 2.2f;
        }
    } else if (R3D_IsShadowMapValid(spotShadow_)) {
        R3D_UnloadShadowMap(spotShadow_);
        spotShadow_ = {};
    }

    // Swap ground texture LOD (_512 vs full-res) or load if returning from PI_3A_TURBO
    const bool wantHighRes = (settings_.qualityPreset == QualityPreset::HIGH_PBR);
    if (!groundTexDir_.empty() && (!groundHasCustomAlbedo_ || wantHighRes != groundLoadedHighRes_)) {
        loadGroundTextures(groundTexDir_);
    }

    ensureSkyLoaded(settings_.skyTheme);
    const SkyCacheEntry& skyEntry = skyCache_[skyIndexForTheme(settings_.skyTheme)];

    R3D_Environment* env = R3D_GetEnvironment(nullptr);
    if (env) {
        if (skyEntry.valid) {
            env->background.sky = skyEntry.cubemap;
            env->ambient.map = skyEntry.ambient;
        } else {
            env->background.sky = R3D_Cubemap{};
            env->ambient.map = R3D_AmbientMap{};
        }

        switch (settings_.skyTheme) {
            case SkyTheme::DAYLIGHT_SKY:
                env->background.color = Color{ 125, 175, 230, 255 };
                env->background.energy = 0.85f;
                env->ambient.color = Color{ 78, 96, 122, 255 };
                env->ambient.energy = 0.72f;
                keyLight_.direction = Vector3Normalize(Vector3{ -0.45f, -0.95f, -0.35f });
                keyLight_.color = Color{ 255, 246, 232, 255 };
                keyLight_.energy = 2.65f;
                rimLight_.color = Color{ 130, 185, 245, 255 };
                rimLight_.energy = 0.85f;
                env->fog.mode = R3D_FOG_LINEAR;
                env->fog.color = Color{ 195, 215, 232, 255 };
                env->fog.start = settings_.drawDistance * 0.52f;
                env->fog.end = settings_.drawDistance * 0.98f;
                env->fog.skyAffect = 0.15f;
                break;

            case SkyTheme::OUTDOOR_GOLDEN:
                env->background.color = Color{ 185, 132, 90, 255 };
                env->background.energy = 0.84f;
                env->ambient.color = Color{ 88, 74, 66, 255 };
                env->ambient.energy = 0.70f;
                // Warm Almería late-afternoon golden sun + cool Mediterranean sea bounce rim
                keyLight_.direction = Vector3Normalize(Vector3{ -0.55f, -0.68f, -0.48f });
                keyLight_.color = Color{ 255, 236, 200, 255 };
                keyLight_.energy = 2.85f;
                rimLight_.color = Color{ 118, 168, 225, 255 };
                rimLight_.energy = 0.92f;
                env->fog.mode = R3D_FOG_LINEAR;
                env->fog.color = Color{ 225, 192, 152, 255 };
                env->fog.start = settings_.drawDistance * 0.50f;
                env->fog.end = settings_.drawDistance * 0.98f;
                env->fog.skyAffect = 0.18f;
                break;

            case SkyTheme::INDOOR_HANGAR:
                env->background.color = Color{ 20, 24, 32, 255 };
                env->background.energy = 0.58f;
                env->ambient.color = Color{ 44, 52, 68, 255 };
                env->ambient.energy = 0.65f;
                keyLight_.direction = Vector3Normalize(Vector3{ -0.25f, -1.0f, -0.28f });
                keyLight_.color = Color{ 225, 236, 255, 255 };
                keyLight_.energy = 1.85f;
                rimLight_.color = Color{ 255, 185, 120, 255 };
                rimLight_.energy = 0.78f;
                env->fog.mode = R3D_FOG_DISABLED;
                break;
        }

        env->bloom.mode = settings_.enableBloom ? R3D_BLOOM_MIX : R3D_BLOOM_DISABLED;
        env->bloom.intensity = std::clamp(settings_.bloomIntensity, 0.0f, 1.0f);
        env->bloom.threshold = 0.80f;
        env->bloom.softThreshold = 0.50f;
        env->bloom.levels = 0.55f;

        env->ssao.enabled = settings_.enableSsao;
        env->ssao.sampleCount = 12;
        env->ssao.intensity = 1.10f;
        env->ssao.power = 1.15f;
        env->ssao.radius = 0.85f;

        env->tonemap.mode = R3D_TONEMAP_ACES;
        env->tonemap.exposure = std::clamp(settings_.exposure, 0.25f, 3.0f);
    }
}

void RenderEngine::unloadGroundTextures()
{
    if (groundHasCustomAlbedo_) {
        R3D_UnloadAlbedoMap(groundMat_.albedo);
        groundHasCustomAlbedo_ = false;
    }
    if (groundHasCustomOrm_) {
        R3D_UnloadOrmMap(groundMat_.orm);
        groundHasCustomOrm_ = false;
    }
    if (groundHasCustomNormal_) {
        R3D_UnloadNormalMap(groundMat_.normal);
        groundHasCustomNormal_ = false;
    }
}

void RenderEngine::loadGroundTextures(const std::string& texDir)
{
    groundTexDir_ = texDir;
    const bool prefer512 = (settings_.qualityPreset != QualityPreset::HIGH_PBR);
    groundLoadedHighRes_ = !prefer512;

    if (!initialized_) {
        return;
    }

    unloadGroundTextures();

    groundMat_ = R3D_GetDefaultMaterial();
    groundMat_.albedo.color = Color{ 195, 168, 134, 255 };
    groundMat_.orm.roughness = 0.84f;
    groundMat_.orm.metalness = 0.03f;
    groundMat_.orm.specular = 0.42f;
    groundMat_.uvScale = Vector2{ 24.0f, 24.0f };

    terrainPbrMat_ = groundMat_;
    terrainPbrMat_.albedo.color = Color{ 244, 238, 228, 255 };
    terrainPbrMat_.uvScale = Vector2{ 1.0f, 1.0f };

    // Forward-lite mode uses vertex-colored rlMesh; skip uploading 2D PBR ground maps
    if (settings_.forwardLowSpec || texDir.empty()) {
        return;
    }

    std::error_code ec;
    fs::path searchDir(texDir);
    const fs::path coastSubdir = searchDir / "coast_sand_rocks_02";
    if (fs::exists(coastSubdir, ec) && fs::is_directory(coastSubdir, ec)) {
        searchDir = coastSubdir;
    } else if (!fs::exists(searchDir, ec) || !fs::is_directory(searchDir, ec)) {
        return;
    }

    std::string albedo512, albedoFull;
    std::string orm512, ormFull;
    std::string normal512, normalFull;

    try {
        std::vector<fs::path> files;
        for (const fs::directory_entry& entry : fs::directory_iterator(searchDir, ec)) {
            if (entry.is_regular_file(ec)) {
                files.push_back(entry.path());
            }
        }
        std::sort(files.begin(), files.end());

        for (const fs::path& p : files) {
            const std::string lower = toLowerAscii(p.filename().string());
            const bool is512 = containsAscii(lower, "_512.");

            if (containsAscii(lower, "_diffuse") || containsAscii(lower, "_diff")) {
                if (is512 && albedo512.empty()) albedo512 = p.string();
                else if (!is512 && albedoFull.empty()) albedoFull = p.string();
            } else if (containsAscii(lower, "_arm")) {
                if (is512 && orm512.empty()) orm512 = p.string();
                else if (!is512 && ormFull.empty()) ormFull = p.string();
            } else if (containsAscii(lower, "_nor_gl")) {
                if (is512 && normal512.empty()) normal512 = p.string();
                else if (!is512 && normalFull.empty()) normalFull = p.string();
            }
        }
    } catch (const fs::filesystem_error&) {
        return;
    }

    const std::string& albedoPath = prefer512
        ? (!albedo512.empty() ? albedo512 : albedoFull)
        : (!albedoFull.empty() ? albedoFull : albedo512);
    const std::string& ormPath = prefer512
        ? (!orm512.empty() ? orm512 : ormFull)
        : (!ormFull.empty() ? ormFull : orm512);
    const std::string& normalPath = prefer512
        ? (!normal512.empty() ? normal512 : normalFull)
        : (!normalFull.empty() ? normalFull : normal512);

    R3D_SetTextureWrap(TEXTURE_WRAP_REPEAT);

    if (!albedoPath.empty()) {
        R3D_AlbedoMap alb = R3D_LoadAlbedoMap(albedoPath.c_str(), Color{ 236, 232, 224, 255 });
        if (alb.texture.id > 0) {
            SetTextureWrap(alb.texture, TEXTURE_WRAP_REPEAT);
            groundMat_.albedo = alb;
            groundHasCustomAlbedo_ = true;
        }
    }

    if (!ormPath.empty()) {
        R3D_OrmMap orm = R3D_LoadOrmMap(ormPath.c_str(), 1.0f, 1.0f, 1.0f, 0.42f);
        if (orm.texture.id > 0) {
            SetTextureWrap(orm.texture, TEXTURE_WRAP_REPEAT);
            groundMat_.orm = orm;
            groundHasCustomOrm_ = true;
        }
    }

    if (!normalPath.empty()) {
        R3D_NormalMap nor = R3D_LoadNormalMap(normalPath.c_str(), 1.0f);
        if (nor.texture.id > 0) {
            SetTextureWrap(nor.texture, TEXTURE_WRAP_REPEAT);
            groundMat_.normal = nor;
            groundHasCustomNormal_ = true;
        }
    }

    R3D_SetTextureWrap(TEXTURE_WRAP_CLAMP);

    groundMat_.uvScale = Vector2{ 24.0f, 24.0f };
    terrainPbrMat_ = groundMat_;
    terrainPbrMat_.albedo.color = Color{ 244, 238, 228, 255 };
    terrainPbrMat_.uvScale = Vector2{ 1.0f, 1.0f };
}

void RenderEngine::spawnBurstParticles(Vector3 pos, Color color, int count, float speed, float size, float life)
{
    if (count <= 0 || life <= 0.0f) {
        return;
    }

    std::uniform_real_distribution<float> distUnit(0.0f, 1.0f);
    std::uniform_real_distribution<float> distSigned(-1.0f, 1.0f);

    for (int i = 0; i < count; ++i) {
        Vector3 dir = { distSigned(rng_), distSigned(rng_) * 0.75f + 0.25f, distSigned(rng_) };
        const float lenSq = Vector3LengthSqr(dir);
        if (lenSq < 1e-4f) {
            dir = Vector3{ 0.0f, 1.0f, 0.0f };
        } else {
            dir = Vector3Scale(dir, 1.0f / std::sqrt(lenSq));
        }

        const float spd = speed * (0.35f + 0.85f * distUnit(rng_));
        const float pLife = life * (0.75f + 0.40f * distUnit(rng_));
        const float pSize = size * (0.70f + 0.60f * distUnit(rng_));

        Particle p{};
        p.pos = pos;
        p.vel = Vector3Scale(dir, spd);
        p.color = color;
        p.size = std::max(0.01f, pSize);
        p.life = pLife;
        p.maxLife = pLife;

        if (static_cast<int>(particles_.size()) < kMaxParticles) {
            particles_.push_back(p);
        } else {
            const size_t slot = static_cast<size_t>(rng_() % kMaxParticles);
            particles_[slot] = p;
        }
    }
}

void RenderEngine::updateParticles(float dt, Vector3 dronePos, Vector3 droneVel, bool armed, float rotorFactor, bool boosting, bool skimming)
{
    dt = std::clamp(dt, 0.0f, 0.1f);
    if (dt <= 0.0f) {
        return;
    }

    forwardRotorPhase_ += dt * (armed ? (8.0f + 30.0f * std::clamp(rotorFactor, 0.0f, 1.5f)) : 1.5f);
    if (forwardRotorPhase_ > 628.3f) {
        forwardRotorPhase_ -= 628.3f;
    }

    const float dragFactor = std::exp(-2.4f * dt);
    size_t writeIdx = 0;
    for (size_t i = 0; i < particles_.size(); ++i) {
        Particle p = particles_[i];
        p.life -= dt;
        if (p.life <= 0.0f) {
            continue;
        }

        p.vel.y -= 2.2f * dt;
        p.vel = Vector3Scale(p.vel, dragFactor);
        p.pos = Vector3Add(p.pos, Vector3Scale(p.vel, dt));

        if (p.pos.y < 0.03f) {
            p.pos.y = 0.03f;
            if (p.vel.y < 0.0f) {
                p.vel.y = -p.vel.y * 0.25f;
                p.vel.x *= 1.12f;
                p.vel.z *= 1.12f;
            }
        }

        particles_[writeIdx++] = p;
    }
    particles_.resize(writeIdx);

    if (!armed) {
        downwashAccum_ = 0.0f;
        trailAccum_ = 0.0f;
        skimAccum_ = 0.0f;
        return;
    }

    std::uniform_real_distribution<float> distUnit(0.0f, 1.0f);
    std::uniform_real_distribution<float> distAngle(0.0f, 2.0f * PI);

    const float clampedRotor = std::clamp(rotorFactor, 0.0f, 1.5f);

    // Low-altitude sea spray or coastal dust downwash
    if (dronePos.y < 3.4f && clampedRotor > 0.20f) {
        const float proximity = 1.0f - std::clamp(dronePos.y / 3.4f, 0.0f, 1.0f);
        downwashAccum_ += dt * (8.0f + 34.0f * clampedRotor * proximity);
        while (downwashAccum_ >= 1.0f) {
            downwashAccum_ -= 1.0f;
            const float angle = distAngle(rng_);
            const float radius = 0.30f + 0.55f * distUnit(rng_);
            const float speed = (1.8f + 3.2f * clampedRotor) * (0.5f + 0.5f * proximity);

            Particle p{};
            p.pos = Vector3{
                dronePos.x + std::cos(angle) * radius,
                std::max(0.04f, dronePos.y * 0.22f + 0.04f),
                dronePos.z + std::sin(angle) * radius
            };
            p.vel = Vector3{
                std::cos(angle) * speed,
                0.28f + 0.42f * distUnit(rng_),
                std::sin(angle) * speed
            };
            p.color = (dronePos.y < 1.35f)
                ? Color{ 210, 236, 248, 150 }
                : Color{ 212, 178, 134, 140 };
            p.size = 0.07f + 0.08f * distUnit(rng_);
            p.maxLife = 0.38f + 0.28f * distUnit(rng_);
            p.life = p.maxLife;

            if (static_cast<int>(particles_.size()) < kMaxParticles) {
                particles_.push_back(p);
            }
        }
    }

    // Skimming dust / sea spray wake trail behind low-flying drone
    if (skimming) {
        skimAccum_ += dt * 42.0f;
        while (skimAccum_ >= 1.0f) {
            skimAccum_ -= 1.0f;
            const float jx = (distUnit(rng_) - 0.5f) * 0.8f;
            const float jz = (distUnit(rng_) - 0.5f) * 0.8f;
            const bool overSea = (dronePos.y < 1.45f);

            Particle p{};
            p.pos = Vector3{
                dronePos.x + jx,
                std::max(0.05f, dronePos.y - 0.35f),
                dronePos.z + jz
            };
            p.vel = Vector3{
                -droneVel.x * 0.16f + jx * 2.2f,
                0.9f + 1.4f * distUnit(rng_),
                -droneVel.z * 0.16f + jz * 2.2f
            };
            p.color = overSea
                ? Color{ 220, 242, 252, 185 }
                : Color{ 218, 168, 118, 175 };
            p.size = 0.11f + 0.09f * distUnit(rng_);
            p.maxLife = 0.48f + 0.26f * distUnit(rng_);
            p.life = p.maxLife;

            if (static_cast<int>(particles_.size()) < kMaxParticles) {
                particles_.push_back(p);
            }
        }
    } else {
        skimAccum_ = 0.0f;
    }

    // Copper-gold thruster / boost exhaust trail
    if (boosting || clampedRotor > 0.85f) {
        trailAccum_ += dt * (boosting ? 55.0f : 16.0f);
        while (trailAccum_ >= 1.0f) {
            trailAccum_ -= 1.0f;
            const float jitterX = (distUnit(rng_) - 0.5f) * 0.45f;
            const float jitterY = (distUnit(rng_) - 0.5f) * 0.30f;
            const float jitterZ = (distUnit(rng_) - 0.5f) * 0.45f;

            Particle p{};
            p.pos = Vector3{
                dronePos.x + jitterX * 0.4f,
                dronePos.y + 0.08f + jitterY * 0.2f,
                dronePos.z + jitterZ * 0.4f
            };
            p.vel = Vector3{
                droneVel.x * 0.18f + jitterX * 1.4f,
                droneVel.y * 0.18f - 1.1f + jitterY,
                droneVel.z * 0.18f + jitterZ * 1.4f
            };
            p.color = boosting ? Color{ 255, 195, 75, 235 } : Color{ 235, 140, 55, 185 };
            p.size = boosting ? (0.068f + 0.045f * distUnit(rng_)) : 0.05f;
            p.maxLife = boosting ? 0.28f : 0.20f;
            p.life = p.maxLife;

            if (static_cast<int>(particles_.size()) < kMaxParticles) {
                particles_.push_back(p);
            }
        }
    }
}

void RenderEngine::addScreenShake(float amount)
{
    if (amount <= 0.0f) {
        return;
    }
    shakeAmount_ = std::min(1.0f, shakeAmount_ + amount);
}

void RenderEngine::updateCamera(CameraViewMode mode, const DroneState& drone, float dt, bool allowMouseOrbit, float boostFactor)
{
    dt = std::clamp(dt, 0.0001f, 0.1f);
    const float clampedBoost = std::clamp(boostFactor, 0.0f, 1.0f);

    const bool modeChanged = (!camInitialized_ || mode != lastCamMode_);
    if (modeChanged && mode == CameraViewMode::CHASE) {
        chaseOrbitYaw_ = 0.0f;
        chaseOrbitPitch_ = 0.28f;
    }

    const bool mouseDragging = allowMouseOrbit &&
        (IsMouseButtonDown(MOUSE_BUTTON_LEFT) || IsMouseButtonDown(MOUSE_BUTTON_RIGHT));
    const Vector2 mouseDelta = mouseDragging ? GetMouseDelta() : Vector2{ 0.0f, 0.0f };
    const float wheelMove = allowMouseOrbit ? GetMouseWheelMove() : 0.0f;

    Vector3 desiredPos = camera_.position;
    Vector3 desiredTarget = camera_.target;
    Vector3 desiredUp = Vector3{ 0.0f, 1.0f, 0.0f };
    float targetFovy = 62.0f;

    switch (mode) {
        case CameraViewMode::CHASE: {
            if (mouseDragging) {
                chaseOrbitYaw_ -= mouseDelta.x * 0.006f;
                chaseOrbitPitch_ = std::clamp(chaseOrbitPitch_ + mouseDelta.y * 0.006f, 0.05f, 1.25f);
            } else {
                const float horizSpeed = std::hypot(drone.velocity.x, drone.velocity.z);
                if (horizSpeed > 2.5f) {
                    chaseOrbitYaw_ *= std::exp(-1.8f * dt);
                }
            }
            if (wheelMove != 0.0f) {
                chaseDist_ = std::clamp(chaseDist_ - wheelMove * 0.35f, 1.8f, 12.0f);
            }

            const float effectiveYaw = drone.yaw + chaseOrbitYaw_;
            const float dynamicDist = chaseDist_ + 0.40f * clampedBoost;
            const Vector3 horizForward = { -std::sin(drone.yaw), 0.0f, -std::cos(drone.yaw) };

            desiredTarget = Vector3Add(drone.position, Vector3{ 0.0f, 0.25f, 0.0f });
            desiredTarget = Vector3Add(desiredTarget, Vector3Scale(horizForward, 0.65f));
            desiredPos = Vector3{
                desiredTarget.x + dynamicDist * std::cos(chaseOrbitPitch_) * std::sin(effectiveYaw),
                std::max(0.28f, desiredTarget.y + dynamicDist * std::sin(chaseOrbitPitch_)),
                desiredTarget.z + dynamicDist * std::cos(chaseOrbitPitch_) * std::cos(effectiveYaw)
            };

            const float alphaPos = modeChanged ? 1.0f : (1.0f - std::exp(-9.5f * dt));
            const float alphaTgt = modeChanged ? 1.0f : (1.0f - std::exp(-13.5f * dt));
            smoothCamPos_ = Vector3Lerp(smoothCamPos_, desiredPos, alphaPos);
            smoothCamTarget_ = Vector3Lerp(smoothCamTarget_, desiredTarget, alphaTgt);
            desiredPos = smoothCamPos_;
            desiredTarget = smoothCamTarget_;
            // RAGE-style FOV surge: 62 -> 75 deg on boost / overdrive
            targetFovy = 62.0f + 13.0f * clampedBoost;
            break;
        }

        case CameraViewMode::FPV_COCKPIT: {
            const Vector3 noseOffset = Vector3RotateByQuaternion(Vector3{ 0.0f, 0.24f, -0.46f }, drone.orientation);
            desiredPos = Vector3Add(drone.position, noseOffset);

            const Quaternion uptilt = QuaternionFromAxisAngle(Vector3{ 1.0f, 0.0f, 0.0f }, 0.10f);
            const Quaternion fpvRot = QuaternionMultiply(drone.orientation, uptilt);
            const Vector3 forward = Vector3RotateByQuaternion(Vector3{ 0.0f, 0.0f, -1.0f }, fpvRot);
            desiredUp = Vector3RotateByQuaternion(Vector3{ 0.0f, 1.0f, 0.0f }, fpvRot);
            desiredTarget = Vector3Add(desiredPos, Vector3Scale(forward, 12.0f));

            smoothCamPos_ = desiredPos;
            smoothCamTarget_ = desiredTarget;
            targetFovy = 80.0f + 12.0f * clampedBoost;
            break;
        }

        case CameraViewMode::FREE_ORBIT: {
            if (mouseDragging) {
                freeOrbitYaw_ -= mouseDelta.x * 0.007f;
                freeOrbitPitch_ = std::clamp(freeOrbitPitch_ + mouseDelta.y * 0.007f, -0.04f, 1.45f);
            }
            if (wheelMove != 0.0f) {
                freeOrbitDist_ = std::clamp(freeOrbitDist_ - wheelMove * 0.50f, 1.5f, 28.0f);
            }

            desiredTarget = Vector3Add(drone.position, Vector3{ 0.0f, 0.22f, 0.0f });
            desiredPos = Vector3{
                desiredTarget.x + freeOrbitDist_ * std::cos(freeOrbitPitch_) * std::sin(freeOrbitYaw_),
                std::max(0.25f, desiredTarget.y + freeOrbitDist_ * std::sin(freeOrbitPitch_)),
                desiredTarget.z + freeOrbitDist_ * std::cos(freeOrbitPitch_) * std::cos(freeOrbitYaw_)
            };

            const float alpha = modeChanged ? 1.0f : (1.0f - std::exp(-14.0f * dt));
            smoothCamPos_ = Vector3Lerp(smoothCamPos_, desiredPos, alpha);
            smoothCamTarget_ = Vector3Lerp(smoothCamTarget_, desiredTarget, alpha);
            desiredPos = smoothCamPos_;
            desiredTarget = smoothCamTarget_;
            targetFovy = 52.0f + 8.0f * clampedBoost;
            break;
        }

        case CameraViewMode::SHOWCASE: {
            showcaseTime_ += dt;
            showcaseYaw_ += dt * 0.34f;
            if (mouseDragging) {
                showcaseYaw_ -= mouseDelta.x * 0.006f;
            }

            const float dist = 2.65f + 0.20f * std::sin(showcaseTime_ * 0.65f);
            const float pitch = 0.28f + 0.06f * std::sin(showcaseTime_ * 0.85f);

            desiredTarget = Vector3{ drone.position.x, drone.position.y + 0.20f, drone.position.z };
            desiredPos = Vector3{
                desiredTarget.x + dist * std::cos(pitch) * std::sin(showcaseYaw_),
                std::max(0.32f, desiredTarget.y + dist * std::sin(pitch)),
                desiredTarget.z + dist * std::cos(pitch) * std::cos(showcaseYaw_)
            };

            const float alpha = modeChanged ? 1.0f : (1.0f - std::exp(-6.5f * dt));
            smoothCamPos_ = Vector3Lerp(smoothCamPos_, desiredPos, alpha);
            smoothCamTarget_ = Vector3Lerp(smoothCamTarget_, desiredTarget, alpha);
            desiredPos = smoothCamPos_;
            desiredTarget = smoothCamTarget_;
            targetFovy = 46.0f;
            break;
        }
    }

    shakePhase_ += dt * 44.0f;
    shakeAmount_ = std::max(0.0f, shakeAmount_ - dt * 2.5f);
    if (shakeAmount_ > 0.001f) {
        const float mag = shakeAmount_ * shakeAmount_ * 0.36f;
        const Vector3 shakeOffset = {
            std::sin(shakePhase_ * 1.37f) * mag,
            std::cos(shakePhase_ * 1.93f) * mag * 0.85f,
            std::sin(shakePhase_ * 2.41f + 1.1f) * mag
        };
        desiredPos = Vector3Add(desiredPos, shakeOffset);
        desiredTarget = Vector3Add(desiredTarget, Vector3Scale(shakeOffset, 0.45f));
    }

    camera_.position = desiredPos;
    camera_.target = desiredTarget;
    camera_.up = desiredUp;
    camera_.fovy += (targetFovy - camera_.fovy) * (modeChanged ? 1.0f : std::min(1.0f, 8.5f * dt));
    camera_.projection = CAMERA_PERSPECTIVE;

    lastCamMode_ = mode;
    camInitialized_ = true;
}

void RenderEngine::updateFrustumCache()
{
    if (!settings_.forwardLowSpec) {
        frustum_ = R3D_GetFrustum();
        return;
    }

    const int sw = std::max(1, GetScreenWidth());
    const int sh = std::max(1, GetScreenHeight());
    const double aspect = static_cast<double>(sw) / static_cast<double>(sh);

    const Matrix view = MatrixLookAt(camera_.position, camera_.target, camera_.up);
    const Matrix proj = MatrixPerspective(camera_.fovy * DEG2RAD, aspect, 0.1, settings_.drawDistance + 60.0);
    const Matrix viewProj = MatrixMultiply(view, proj);
    frustum_ = R3D_ComputeFrustum(viewProj);
}

bool RenderEngine::isSphereInFrustum(Vector3 center, float radius) const
{
    const float maxDist = settings_.drawDistance + radius;
    if (Vector3DistanceSqr(camera_.position, center) > maxDist * maxDist) {
        return false;
    }
    return R3D_FrustumIntersectsSphere(&frustum_, center, radius + 1.5f);
}

bool RenderEngine::isBoxInFrustum(const BoundingBox& aabb) const
{
    const Vector3 center = Vector3Scale(Vector3Add(aabb.min, aabb.max), 0.5f);
    const float radius = Vector3Distance(aabb.min, aabb.max) * 0.5f;
    const float maxDist = settings_.drawDistance + radius;
    if (Vector3DistanceSqr(camera_.position, center) > maxDist * maxDist) {
        return false;
    }
    return R3D_FrustumIntersectsBoundingBox(&frustum_, aabb);
}

void RenderEngine::beginScene(const DroneState& player)
{
    if (!initialized_) {
        return;
    }

    ++frameIdx_;
    dynamicLightCount_ = 0;
    visiblePropsCount_ = 0;
    culledPropsCount_ = 0;
    instancedBatchCount_ = 0;

    if (settings_.forwardLowSpec) {
        ClearBackground(forwardSkyColorForTheme(settings_.skyTheme));
        if (terrainRlMatLoaded_) {
            updateForwardTerrainCamPos(terrainRlMat_.shader, camera_.position);
        }
        BeginMode3D(camera_);
        updateFrustumCache();
        return;
    }

    R3D_Begin(camera_);
    updateFrustumCache();

    const bool updateDirShadow = settings_.enableShadows &&
        (settings_.shadowCadence <= 1 || (frameIdx_ % static_cast<uint64_t>(settings_.shadowCadence) == 0));

    if (settings_.enableShadows && R3D_IsShadowMapValid(keyShadow_)) {
        R3D_PushLightEx(keyLight_, keyShadow_, updateDirShadow);
    } else {
        R3D_PushLight(keyLight_);
    }
    R3D_PushLight(rimLight_);

    if (player.spotlightOn) {
        const Vector3 spotPos = Vector3Add(
            player.position,
            Vector3RotateByQuaternion(Vector3{ 0.0f, 0.16f, -0.45f }, player.orientation)
        );
        const Vector3 localDir = Vector3Normalize(Vector3{ 0.0f, -0.22f, -1.0f });
        const Vector3 spotDir = Vector3Normalize(Vector3RotateByQuaternion(localDir, player.orientation));

        spotLight_.position = spotPos;
        spotLight_.direction = spotDir;

        if (settings_.enableShadows &&
            settings_.qualityPreset == QualityPreset::HIGH_PBR &&
            R3D_IsShadowMapValid(spotShadow_)) {
            R3D_PushLightEx(spotLight_, spotShadow_, updateDirShadow);
        } else {
            R3D_PushLight(spotLight_);
        }
    }
}

void RenderEngine::pushDynamicOmniLight(Vector3 pos, float range, Color color, float energy)
{
    if (settings_.forwardLowSpec || dynamicLightCount_ >= kMaxDynamicLights) {
        return;
    }
    R3D_Light light = R3D_CreateOmniLight(pos, range, color, energy);
    R3D_PushLight(light);
    ++dynamicLightCount_;
}

void RenderEngine::drawForwardProxyProp(const LoadedModelAsset* asset, const PropInstance& inst)
{
    Vector3 extents = { 1.4f * inst.scale.x, 2.0f * inst.scale.y, 1.4f * inst.scale.z };
    Vector3 center = { inst.position.x, inst.position.y + extents.y * 0.5f, inst.position.z };

    if (asset && asset->valid) {
        const Vector3 sz = Vector3Subtract(asset->localAabb.max, asset->localAabb.min);
        extents = {
            std::max(0.35f, sz.x * inst.scale.x),
            std::max(0.35f, sz.y * inst.scale.y),
            std::max(0.35f, sz.z * inst.scale.z)
        };
        const Vector3 localMid = Vector3Scale(Vector3Add(asset->localAabb.min, asset->localAabb.max), 0.5f);
        const Vector3 scaledMid = { localMid.x * inst.scale.x, localMid.y * inst.scale.y, localMid.z * inst.scale.z };
        center = Vector3Add(inst.position, Vector3RotateByQuaternion(scaledMid, inst.rotation));
    }

    const std::string& id = inst.modelId;
    if (containsAsciiInsensitive(id, "palm")) {
        const float trunkH = extents.y * 0.78f;
        const float r = std::max(0.16f, std::min(extents.x, extents.z) * 0.14f);
        DrawCylinder(Vector3{ inst.position.x, inst.position.y, inst.position.z }, r * 0.75f, r, trunkH, 6, Color{ 142, 100, 62, 255 });
        const float crownR = std::max(0.9f, extents.x * 0.42f);
        const Vector3 crownPos = { inst.position.x, inst.position.y + trunkH, inst.position.z };
        DrawSphere(crownPos, crownR, Color{ 98, 144, 62, 255 });
        DrawSphere(Vector3{ crownPos.x + crownR * 0.14f, crownPos.y + crownR * 0.25f, crownPos.z + crownR * 0.12f },
                   crownR * 0.72f, Color{ 128, 174, 78, 255 });
    } else if (containsAsciiInsensitive(id, "scrub")) {
        const float r = std::max(0.45f, extents.x * 0.45f);
        DrawSphere(center, r, Color{ 108, 138, 66, 255 });
    } else if (containsAsciiInsensitive(id, "villa")) {
        const float wallH = extents.y * 0.78f;
        const Vector3 wallPos = { center.x, inst.position.y + wallH * 0.5f, center.z };
        DrawCubeV(wallPos, Vector3{ extents.x, wallH, extents.z }, Color{ 246, 240, 228, 255 });
        const Vector3 roofPos = { center.x, inst.position.y + wallH + extents.y * 0.12f, center.z };
        DrawCubeV(roofPos, Vector3{ extents.x * 1.06f, extents.y * 0.22f, extents.z * 1.06f }, Color{ 196, 92, 56, 255 });
    } else if (containsAsciiInsensitive(id, "lighthouse")) {
        const float rad = std::max(0.8f, extents.x * 0.36f);
        DrawCylinder(inst.position, rad * 0.72f, rad, extents.y * 0.86f, 8, Color{ 246, 242, 234, 255 });
        DrawSphere(Vector3{ inst.position.x, inst.position.y + extents.y * 0.90f, inst.position.z }, rad * 0.65f, Color{ 242, 154, 52, 255 });
    } else if (containsAsciiInsensitive(id, "helipad")) {
        const float rad = std::max(1.2f, std::max(extents.x, extents.z) * 0.48f);
        DrawCylinder(inst.position, rad, rad, std::max(0.08f, extents.y), 10, Color{ 78, 86, 72, 255 });
        DrawCircle3D(Vector3{ inst.position.x, inst.position.y + 0.10f, inst.position.z }, rad * 0.78f,
                     Vector3{ 1.0f, 0.0f, 0.0f }, 90.0f, Color{ 217, 119, 54, 255 });
    } else if (containsAsciiInsensitive(id, "barrel")) {
        const float rad = std::max(0.32f, std::max(extents.x, extents.z) * 0.45f);
        DrawCylinder(inst.position, rad, rad, extents.y, 8, Color{ 192, 92, 50, 255 });
    } else if (containsAsciiInsensitive(id, "cliff")) {
        // Two-tone ridge silhouette: basalt base + sunlit limestone crown
        const Vector3 lowPos = { center.x, center.y - extents.y * 0.18f, center.z };
        DrawCubeV(lowPos, Vector3{ extents.x, extents.y * 0.64f, extents.z }, Color{ 116, 98, 84, 255 });
        const Vector3 topPos = { center.x, center.y + extents.y * 0.24f, center.z };
        DrawCubeV(topPos, Vector3{ extents.x * 0.86f, extents.y * 0.44f, extents.z * 0.82f }, Color{ 190, 164, 130, 255 });
    } else if (containsAsciiInsensitive(id, "rock") || containsAsciiInsensitive(id, "boulder")) {
        const float r = std::max(0.55f, std::max({ extents.x, extents.y, extents.z }) * 0.46f);
        DrawSphere(center, r, Color{ 126, 110, 96, 255 });
        DrawSphere(Vector3{ center.x + r * 0.12f, center.y + r * 0.24f, center.z + r * 0.10f },
                   r * 0.76f, Color{ 182, 158, 128, 255 });
    } else if (containsAsciiInsensitive(id, "boat") || containsAsciiInsensitive(id, "trawler")) {
        DrawCubeV(Vector3{ center.x, center.y - extents.y * 0.18f, center.z },
                  Vector3{ extents.x, extents.y * 0.56f, extents.z }, Color{ 62, 86, 112, 255 });
        DrawCubeV(Vector3{ center.x, center.y + extents.y * 0.22f, center.z },
                  Vector3{ extents.x * 0.65f, extents.y * 0.36f, extents.z * 0.55f }, Color{ 238, 232, 220, 255 });
    } else if (containsAsciiInsensitive(id, "relay")) {
        DrawCylinder(inst.position, 0.25f, 0.35f, extents.y * 0.7f, 6, Color{ 132, 140, 150, 255 });
        DrawSphere(Vector3{ center.x, inst.position.y + extents.y * 0.8f, center.z }, 0.75f, Color{ 225, 126, 56, 255 });
    } else if (containsAsciiInsensitive(id, "barrier")) {
        DrawCubeV(center, extents, Color{ 204, 196, 182, 255 });
        DrawCubeV(Vector3{ center.x, center.y + extents.y * 0.28f, center.z },
                  Vector3{ extents.x * 1.02f, extents.y * 0.18f, extents.z * 1.02f }, Color{ 217, 119, 54, 255 });
    } else if (containsAsciiInsensitive(id, "gate")) {
        const float archR = std::max(1.4f, std::min(extents.x, extents.y) * 0.45f);
        DrawCircle3D(center, archR, Vector3{ 0.0f, 1.0f, 0.0f }, 0.0f, Color{ 225, 126, 56, 255 });
    } else if (containsAsciiInsensitive(id, "ammo")) {
        DrawCubeV(center, extents, Color{ 98, 116, 74, 255 });
    } else {
        DrawCubeV(center, extents, Color{ 176, 134, 88, 255 });
    }
}

void RenderEngine::drawWorldAndProps(const std::vector<TerrainChunk>& chunks,
                                       const ModelLoader& loader,
                                       float timeSec,
                                       const PropAnimator* propAnimator)
{
    if (!initialized_) {
        return;
    }

    timeSec_ = timeSec;

    // Infinite Mediterranean sea plane at y = 0.0f snapped near camera
    const float seaX = std::floor(camera_.position.x / 16.0f) * 16.0f;
    const float seaZ = std::floor(camera_.position.z / 16.0f) * 16.0f;

    if (settings_.forwardLowSpec) {
        DrawPlane(Vector3{ seaX, 0.0f, seaZ }, Vector2{ 340.0f, 340.0f }, Color{ 24, 104, 142, 255 });
    } else {
        seaMat_.uvOffset = Vector2{ timeSec * 0.012f, timeSec * 0.008f };
        R3D_DrawMesh(seaMesh_, seaMat_, Vector3{ seaX, 0.0f, seaZ }, 1.0f);
    }

    // Draw visible terrain chunks
    for (const TerrainChunk& chunk : chunks) {
        BoundingBox chunkBox = chunk.aabb;
        if (chunkBox.max.x <= chunkBox.min.x && chunkBox.max.z <= chunkBox.min.z) {
            chunkBox.min = Vector3{ chunk.centerWorld.x - 32.0f, -15.0f, chunk.centerWorld.z - 32.0f };
            chunkBox.max = Vector3{ chunk.centerWorld.x + 32.0f,  55.0f, chunk.centerWorld.z + 32.0f };
        }
        if (!isBoxInFrustum(chunkBox)) {
            continue;
        }

        if (settings_.forwardLowSpec) {
            if (chunk.rlLoaded && chunk.rlMesh.vertexCount > 0) {
                DrawMesh(chunk.rlMesh, terrainRlMat_, MatrixIdentity());
            }
        } else {
            if (chunk.r3dLoaded && R3D_IsMeshValid(chunk.r3dMesh)) {
                R3D_DrawMesh(chunk.r3dMesh, terrainPbrMat_, Vector3{ 0.0f, 0.0f, 0.0f }, 1.0f);
            }
        }
    }

    // Collect, frustum-cull, and batch world props without clearing outer vector capacities
    size_t activeGroupCount = 0;
    const float chunkCullDistSq = (settings_.drawDistance + 64.0f) * (settings_.drawDistance + 64.0f);
    const bool useAnimatedProps = (!settings_.forwardLowSpec && propAnimator && propAnimator->isReady());

    for (const TerrainChunk& chunk : chunks) {
        if (Vector3DistanceSqr(camera_.position, chunk.centerWorld) > chunkCullDistSq) {
            culledPropsCount_ += static_cast<int>(chunk.props.size());
            continue;
        }

        for (const PropInstance& p : chunk.props) {
            float propRad = p.boundingRadius;
            if (propRad > 0.05f && !isSphereInFrustum(p.position, propRad)) {
                ++culledPropsCount_;
                continue;
            }

            const LoadedModelAsset* asset = loader.findById(p.modelId);
            if (propRad <= 0.05f) {
                if (asset && asset->valid) {
                    const float maxS = std::max({ p.scale.x, p.scale.y, p.scale.z });
                    propRad = std::max(1.0f, Vector3Distance(asset->localAabb.min, asset->localAabb.max) * 0.5f * maxS);
                } else {
                    propRad = 2.5f;
                }
                if (!isSphereInFrustum(p.position, propRad)) {
                    ++culledPropsCount_;
                    continue;
                }
            }
            ++visiblePropsCount_;

            if (settings_.forwardLowSpec) {
                drawForwardProxyProp(asset, p);
                continue;
            }

            if (!asset || !asset->valid) {
                continue;
            }

            R3D_AnimationPlayer* batchAnimPlayer = nullptr;
            if (useAnimatedProps && asset->hasAnimations && asset->hasSkeleton) {
                const int varKey = static_cast<int>(std::llround(p.position.x * 0.5f + p.position.z * 0.7f));
                if (containsAsciiInsensitive(asset->id, "coastal_palm")) {
                    R3D_AnimationPlayer* palmPlayer = propAnimator->getPropPlayer("coastal_palm", varKey, false);
                    if (palmPlayer && R3D_IsAnimationPlayerValid(*palmPlayer)) {
                        batchAnimPlayer = palmPlayer;
                    }
                } else {
                    R3D_AnimationPlayer* heroPlayer = propAnimator->getPropPlayer(asset->id, varKey, false);
                    if (heroPlayer && R3D_IsAnimationPlayerValid(*heroPlayer)) {
                        R3D_DrawAnimatedModelEx(asset->model, *heroPlayer, p.position, p.rotation, p.scale);
                        continue;
                    }
                }
            }

            if (!p.castsShadow && batchAnimPlayer == nullptr) {
                drawProp(asset, p);
                continue;
            }

            PropBatchGroup* found = nullptr;
            for (size_t gi = 0; gi < activeGroupCount; ++gi) {
                if (propGroups_[gi].asset == asset && propGroups_[gi].animPlayer == batchAnimPlayer) {
                    found = &propGroups_[gi];
                    break;
                }
            }
            if (!found) {
                if (activeGroupCount < propGroups_.size()) {
                    found = &propGroups_[activeGroupCount++];
                    found->asset = asset;
                    found->animPlayer = batchAnimPlayer;
                    found->instances.clear();
                } else {
                    propGroups_.emplace_back();
                    found = &propGroups_.back();
                    found->asset = asset;
                    found->animPlayer = batchAnimPlayer;
                    found->instances.reserve(32);
                    ++activeGroupCount;
                }
            }
            found->instances.push_back(&p);
        }
    }

    if (settings_.forwardLowSpec || activeGroupCount == 0) {
        return;
    }

    // Pack multi-instance groups into propInstanceBuf_ and draw singletons directly
    batchedPos_.clear();
    batchedRot_.clear();
    batchedScale_.clear();
    propBatches_.clear();

    auto drawSingleProp = [](const LoadedModelAsset* asset, R3D_AnimationPlayer* animPlayer, const PropInstance& inst) {
        if (animPlayer && R3D_IsAnimationPlayerValid(*animPlayer)) {
            R3D_DrawAnimatedModelEx(asset->model, *animPlayer, inst.position, inst.rotation, inst.scale);
        } else {
            R3D_DrawModelEx(asset->model, inst.position, inst.rotation, inst.scale);
        }
    };

    for (size_t gi = 0; gi < activeGroupCount; ++gi) {
        PropBatchGroup& group = propGroups_[gi];
        const size_t n = group.instances.size();
        if (n == 1) {
            drawSingleProp(group.asset, group.animPlayer, *group.instances[0]);
        } else if (n > 1) {
            const int remainingCapacity = kMaxPropInstances - static_cast<int>(batchedPos_.size());
            const int batchCount = std::min(static_cast<int>(n), remainingCapacity);

            if (batchCount >= 2) {
                const int offset = static_cast<int>(batchedPos_.size());
                for (int i = 0; i < batchCount; ++i) {
                    const PropInstance& inst = *group.instances[static_cast<size_t>(i)];
                    batchedPos_.push_back(inst.position);
                    batchedRot_.push_back(inst.rotation);
                    batchedScale_.push_back(inst.scale);
                }
                propBatches_.push_back(DrawBatch{ group.asset, group.animPlayer, offset, batchCount });
            } else {
                for (int i = 0; i < batchCount; ++i) {
                    drawSingleProp(group.asset, group.animPlayer, *group.instances[static_cast<size_t>(i)]);
                }
            }

            // Draw any overflow instances individually if > 512 total batched props in view
            for (size_t i = static_cast<size_t>(batchCount); i < n; ++i) {
                drawSingleProp(group.asset, group.animPlayer, *group.instances[i]);
            }
        }

        // Release slot references while preserving allocated vector buffers for next frame
        group.asset = nullptr;
        group.animPlayer = nullptr;
        group.instances.clear();
    }

    if (!propBatches_.empty()) {
        const int total = static_cast<int>(batchedPos_.size());
        Vector3* gpuPos = static_cast<Vector3*>(R3D_MapInstances(propInstanceBuf_, R3D_INSTANCE_POSITION, true));
        Quaternion* gpuRot = static_cast<Quaternion*>(R3D_MapInstances(propInstanceBuf_, R3D_INSTANCE_ROTATION, true));
        Vector3* gpuScale = static_cast<Vector3*>(R3D_MapInstances(propInstanceBuf_, R3D_INSTANCE_SCALE, true));

        if (gpuPos && gpuRot && gpuScale) {
            std::memcpy(gpuPos, batchedPos_.data(), static_cast<size_t>(total) * sizeof(Vector3));
            std::memcpy(gpuRot, batchedRot_.data(), static_cast<size_t>(total) * sizeof(Quaternion));
            std::memcpy(gpuScale, batchedScale_.data(), static_cast<size_t>(total) * sizeof(Vector3));
        }

        R3D_UnmapInstances(propInstanceBuf_, R3D_INSTANCE_POSITION | R3D_INSTANCE_ROTATION | R3D_INSTANCE_SCALE);

        if (gpuPos && gpuRot && gpuScale) {
            for (const DrawBatch& b : propBatches_) {
                if (b.animPlayer && R3D_IsAnimationPlayerValid(*b.animPlayer)) {
                    if (b.offset == 0 && b.count == total) {
                        R3D_DrawAnimatedModelInstanced(b.asset->model, *b.animPlayer, propInstanceBuf_, b.count);
                    } else {
                        R3D_DrawAnimatedModelInstancedEx(b.asset->model, *b.animPlayer, propInstanceBuf_, b.offset, b.count);
                    }
                } else {
                    if (b.offset == 0 && b.count == total) {
                        R3D_DrawModelInstanced(b.asset->model, propInstanceBuf_, b.count);
                    } else {
                        R3D_DrawModelInstancedEx(b.asset->model, propInstanceBuf_, b.offset, b.count);
                    }
                }
                ++instancedBatchCount_;
            }
        }
    }
}

void RenderEngine::drawEncountersAndWinds(const std::vector<WorldEncounter>& encounters,
                                          const std::vector<WindVolume>& winds,
                                          const ModelLoader& loader,
                                          float timeSec,
                                          const PropAnimator* propAnimator)
{
    if (!initialized_) {
        return;
    }

    // --------------------------------------------------------
    // 1. Dynamic Wind Volumes (Thermals, Ridge Lift, Venturi)
    // --------------------------------------------------------
    for (const WindVolume& w : winds) {
        const Vector3 mid = Vector3Add(w.origin, Vector3Scale(w.dir, w.height * 0.5f));
        const float boundRad = std::max(w.radius, w.height * 0.5f) + 2.0f;
        if (!isSphereInFrustum(mid, boundRad)) {
            continue;
        }

        if (w.kind == WindVolumeKind::THERMAL_COLUMN) {
            constexpr int kRings = 5;
            for (int r = 0; r < kRings; ++r) {
                const float phase = std::fmod(timeSec * 0.36f + static_cast<float>(r) / static_cast<float>(kRings), 1.0f);
                const float y = w.origin.y + phase * w.height;
                const float ringRad = w.radius * (0.55f + 0.45f * phase);
                const float fade = std::sin(phase * PI);
                const Vector3 ringPos = {
                    w.origin.x + std::cos(timeSec * 1.4f + r) * 0.45f,
                    y,
                    w.origin.z + std::sin(timeSec * 1.4f + r) * 0.45f
                };

                if (settings_.forwardLowSpec) {
                    const Color c = Color{ 245, 200, 108, static_cast<unsigned char>(175.0f * fade) };
                    DrawCircle3D(ringPos, ringRad, Vector3{ 1.0f, 0.0f, 0.0f }, 90.0f, c);
                } else {
                    const R3D_Material m = makeEmissiveMaterial(
                        Color{ 245, 202, 110, 255 },
                        Color{ 245, 195, 92, 255 },
                        0.45f + 1.15f * fade,
                        0.3f,
                        0.0f
                    );
                    const Quaternion spinRot = QuaternionFromEuler(0.0f, timeSec * 1.2f + r, 0.0f);
                    R3D_DrawMeshEx(windRingMesh_, m, ringPos, spinRot, Vector3{ ringRad, 0.65f, ringRad });
                }
            }
        } else if (w.kind == WindVolumeKind::RIDGE_LIFT) {
            const Vector3 flowDir = (Vector3LengthSqr(w.dir) > 1e-4f) ? Vector3Normalize(w.dir) : Vector3{ 0.0f, 1.0f, 0.0f };
            const Quaternion tiltRot = rotationFromUpToDir(flowDir);
            constexpr int kChevrons = 4;
            for (int cIdx = 0; cIdx < kChevrons; ++cIdx) {
                const float phase = std::fmod(timeSec * 0.45f + static_cast<float>(cIdx) / static_cast<float>(kChevrons), 1.0f);
                const float fade = std::sin(phase * PI);
                const Vector3 pos = Vector3Add(w.origin, Vector3Scale(flowDir, phase * w.height));
                const float span = w.radius * 0.72f;

                if (settings_.forwardLowSpec) {
                    DrawCircle3D(pos, span, Vector3{ 1.0f, 0.0f, 0.0f }, 68.0f, Color{ 235, 172, 82, 180 });
                } else {
                    const R3D_Material m = makeEmissiveMaterial(
                        Color{ 235, 175, 86, 255 },
                        Color{ 235, 168, 72, 255 },
                        0.5f + 1.1f * fade
                    );
                    R3D_DrawMeshEx(windRingMesh_, m, pos, tiltRot, Vector3{ span, 0.5f, span * 0.65f });
                }
            }
        } else {
            // CANYON_VENTURI: horizontal tunnel streaks
            const Vector3 flowDir = (Vector3LengthSqr(w.dir) > 1e-4f) ? Vector3Normalize(w.dir) : Vector3{ 0.0f, 0.0f, -1.0f };
            const Quaternion dirRot = rotationFromUpToDir(flowDir);
            const Vector3 perp = Vector3Normalize(Vector3CrossProduct(flowDir, Vector3{ 0.0f, 1.0f, 0.0f }));
            const float tunnelLen = std::max(12.0f, w.height);

            constexpr int kStreaks = 6;
            for (int sIdx = 0; sIdx < kStreaks; ++sIdx) {
                const float phase = std::fmod(timeSec * 0.85f + static_cast<float>(sIdx) / static_cast<float>(kStreaks), 1.0f);
                const float lane = (static_cast<float>(sIdx % 3) - 1.0f) * (w.radius * 0.42f);
                const float yOff = ((sIdx / 3) - 0.5f) * (w.radius * 0.35f);
                const Vector3 pos = Vector3Add(
                    Vector3Add(w.origin, Vector3Scale(flowDir, (phase - 0.5f) * tunnelLen)),
                    Vector3{ perp.x * lane, yOff, perp.z * lane }
                );
                const float streakLen = 3.2f + 1.5f * std::sin(phase * PI);

                if (settings_.forwardLowSpec) {
                    const Vector3 pEnd = Vector3Add(pos, Vector3Scale(flowDir, streakLen));
                    DrawLine3D(pos, pEnd, Color{ 242, 206, 146, 195 });
                } else {
                    const R3D_Material m = makeEmissiveMaterial(
                        Color{ 242, 206, 146, 255 },
                        Color{ 235, 188, 110, 255 },
                        1.0f * std::sin(phase * PI)
                    );
                    R3D_DrawMeshEx(windStreakMesh_, m, pos, dirRot, Vector3{ 0.85f, streakLen, 0.85f });
                }
            }
        }
    }

    // --------------------------------------------------------
    // 2. Costa de Cobre World Encounters
    // --------------------------------------------------------
    const LoadedModelAsset* relayAsset = (!settings_.forwardLowSpec && !encounters.empty()) ? loader.findById("rf_relay_dish") : nullptr;
    const LoadedModelAsset* crateAsset = (!settings_.forwardLowSpec && !encounters.empty()) ? loader.findById("wooden_crate_01") : nullptr;
    const LoadedModelAsset* helipadAsset = (!settings_.forwardLowSpec && !encounters.empty()) ? loader.findById("helipad") : nullptr;
    const LoadedModelAsset* gateAsset = (!settings_.forwardLowSpec && !encounters.empty()) ? loader.findById("race_gate") : nullptr;

    for (const WorldEncounter& enc : encounters) {
        if (!enc.active) {
            continue;
        }
        if (!isSphereInFrustum(enc.position, enc.radius + 4.0f)) {
            continue;
        }

        const float pulse = 0.5f + 0.5f * std::sin(timeSec * 4.5f + static_cast<float>(enc.id));
        const Color copperColor = Color{ 217, 119, 54, 255 };
        const Color terracottaColor = Color{ 184, 90, 58, 255 };
        const Color oliveColor = Color{ 107, 142, 78, 255 };
        const Color goldColor = Color{ 234, 179, 8, 255 };

        switch (enc.kind) {
            case EncounterKind::RF_RELAY_HACK: {
                const float prog = std::clamp(enc.progress, 0.0f, 1.0f);
                const Color ringCol = ColorLerp(copperColor, oliveColor, prog);
                const Quaternion dishRot = QuaternionFromEuler(0.0f, timeSec * (0.9f + 2.5f * prog), 0.0f);

                if (settings_.forwardLowSpec) {
                    DrawCylinder(enc.position, 0.55f, 0.75f, 1.8f, 8, Color{ 120, 128, 136, 255 });
                    DrawSphere(Vector3{ enc.position.x, enc.position.y + 2.1f, enc.position.z }, 0.65f, copperColor);
                    DrawCircle3D(Vector3{ enc.position.x, enc.position.y + 0.3f, enc.position.z }, enc.radius, Vector3{ 1.0f, 0.0f, 0.0f }, 90.0f, ringCol);
                } else {
                    if (relayAsset && relayAsset->valid) {
                        const float s = (relayAsset->recommendedScale > 0.0f) ? relayAsset->recommendedScale : 1.0f;
                        const Vector3 drawPos = { enc.position.x, enc.position.y - relayAsset->localAabb.min.y * s, enc.position.z };
                        R3D_AnimationPlayer* relayPlayer = (propAnimator && propAnimator->isReady())
                            ? propAnimator->getEncounterPlayer(enc.id, "rf_relay_dish")
                            : nullptr;
                        if (!relayPlayer && propAnimator && propAnimator->isReady()) {
                            relayPlayer = propAnimator->getPropPlayer("rf_relay_dish", enc.id, enc.progress > 0.0f || enc.completed);
                        }
                        if (relayPlayer && relayAsset->hasAnimations && R3D_IsAnimationPlayerValid(*relayPlayer)) {
                            const Quaternion baseRot = QuaternionFromEuler(0.0f, 0.35f * static_cast<float>(enc.id), 0.0f);
                            R3D_DrawAnimatedModelEx(relayAsset->model, *relayPlayer, drawPos, baseRot, Vector3{ s, s, s });
                        } else {
                            R3D_DrawModelEx(relayAsset->model, drawPos, dishRot, Vector3{ s, s, s });
                        }
                    } else {
                        const R3D_Material dishMat = makeEmissiveMaterial(copperColor, copperColor, 0.6f, 0.35f, 0.75f);
                        R3D_DrawMeshEx(relayDishMesh_, dishMat, Vector3{ enc.position.x, enc.position.y + 1.8f, enc.position.z }, dishRot, Vector3{ 1.2f, 1.2f, 1.2f });
                    }

                    // Expanding RF telemetry ring + glowing core pulse
                    const float ringExpand = 0.55f + 0.45f * std::fmod(timeSec * (0.75f + prog * 1.4f), 1.0f);
                    const R3D_Material ringMat = makeEmissiveMaterial(ringCol, ringCol, 1.6f + 1.4f * pulse);
                    R3D_DrawMeshEx(windRingMesh_, ringMat, Vector3{ enc.position.x, enc.position.y + 0.45f, enc.position.z }, QuaternionIdentity(), Vector3{ enc.radius * ringExpand, 0.9f, enc.radius * ringExpand });

                    const R3D_Material orbMat = makeEmissiveMaterial(ringCol, ringCol, 2.2f + 1.6f * pulse);
                    R3D_DrawMesh(gateBeaconMesh_, orbMat, Vector3{ enc.position.x, enc.position.y + 3.1f, enc.position.z }, 1.15f + 0.25f * pulse);
                    pushDynamicOmniLight(Vector3{ enc.position.x, enc.position.y + 2.5f, enc.position.z }, 9.0f, ringCol, 1.8f);
                }
                break;
            }

            case EncounterKind::CARGO_PICKUP: {
                const Quaternion crateRot = QuaternionFromEuler(0.0f, 0.35f * static_cast<float>(enc.id), 0.0f);
                if (settings_.forwardLowSpec) {
                    DrawCubeV(Vector3{ enc.position.x, enc.position.y + 0.55f, enc.position.z }, Vector3{ 1.2f, 1.1f, 1.2f }, Color{ 168, 118, 68, 255 });
                    DrawCircle3D(Vector3{ enc.position.x, enc.position.y + 0.2f, enc.position.z }, enc.radius * 0.65f, Vector3{ 1.0f, 0.0f, 0.0f }, 90.0f, goldColor);
                    DrawLine3D(enc.position, Vector3{ enc.position.x, enc.position.y + 8.0f, enc.position.z }, terracottaColor);
                } else {
                    if (crateAsset && crateAsset->valid) {
                        const float s = (crateAsset->recommendedScale > 0.0f) ? crateAsset->recommendedScale : 1.0f;
                        const Vector3 drawPos = { enc.position.x, enc.position.y - crateAsset->localAabb.min.y * s, enc.position.z };
                        R3D_DrawModelEx(crateAsset->model, drawPos, crateRot, Vector3{ s, s, s });
                    } else {
                        const R3D_Material crateMat = makeEmissiveMaterial(Color{ 165, 114, 66, 255 }, copperColor, 0.35f, 0.8f, 0.05f);
                        R3D_DrawMesh(batteryMesh_, crateMat, Vector3{ enc.position.x, enc.position.y + 0.55f, enc.position.z }, 2.0f);
                    }
                    // Amber flare beacon + pickup halo
                    const R3D_Material haloMat = makeEmissiveMaterial(goldColor, copperColor, 1.8f + 1.2f * pulse);
                    R3D_DrawMeshEx(windRingMesh_, haloMat, Vector3{ enc.position.x, enc.position.y + 0.35f + 0.15f * pulse, enc.position.z }, QuaternionIdentity(), Vector3{ 2.1f, 0.8f, 2.1f });
                    R3D_DrawMeshEx(windStreakMesh_, haloMat, Vector3{ enc.position.x, enc.position.y + 3.2f, enc.position.z }, QuaternionIdentity(), Vector3{ 1.2f, 5.5f, 1.2f });
                    pushDynamicOmniLight(Vector3{ enc.position.x, enc.position.y + 1.5f, enc.position.z }, 7.5f, goldColor, 1.6f);
                }
                break;
            }

            case EncounterKind::CARGO_DELIVER_PAD: {
                if (settings_.forwardLowSpec) {
                    DrawCylinder(enc.position, 2.6f, 2.8f, 0.16f, 12, Color{ 82, 102, 68, 255 });
                    DrawCircle3D(Vector3{ enc.position.x, enc.position.y + 0.25f, enc.position.z }, enc.radius * 0.7f, Vector3{ 1.0f, 0.0f, 0.0f }, 90.0f, oliveColor);
                } else {
                    if (helipadAsset && helipadAsset->valid) {
                        const float s = (helipadAsset->recommendedScale > 0.0f) ? helipadAsset->recommendedScale : 1.0f;
                        const float yOff = (helipadAsset->localAabb.min.y >= -0.001f) ? (-helipadAsset->localAabb.min.y * s + 0.01f) : 0.02f;
                        R3D_DrawModel(helipadAsset->model, Vector3{ enc.position.x, enc.position.y + yOff, enc.position.z }, s);
                    } else {
                        R3D_Material padMat = R3D_GetDefaultMaterial();
                        padMat.albedo.color = Color{ 76, 94, 62, 255 };
                        padMat.orm.roughness = 0.72f;
                        R3D_DrawMesh(padBaseMesh_, padMat, enc.position, 1.2f);
                    }
                    const R3D_Material zoneMat = makeEmissiveMaterial(oliveColor, copperColor, 1.6f + 1.3f * pulse);
                    R3D_DrawMeshEx(windRingMesh_, zoneMat, Vector3{ enc.position.x, enc.position.y + 0.25f, enc.position.z }, QuaternionIdentity(), Vector3{ enc.radius * 0.65f, 1.2f, enc.radius * 0.65f });
                    pushDynamicOmniLight(Vector3{ enc.position.x, enc.position.y + 1.8f, enc.position.z }, 8.0f, oliveColor, 1.5f);
                }
                break;
            }

            case EncounterKind::CORNICE_SPRINT_GATE: {
                const float gateYaw = std::atan2(enc.velocity.x, enc.velocity.z);
                const Quaternion gateRot = QuaternionFromEuler(0.0f, gateYaw, 0.0f);
                if (settings_.forwardLowSpec) {
                    DrawCircle3D(enc.position, enc.radius * 0.75f, Vector3{ 0.0f, 1.0f, 0.0f }, gateYaw * RAD2DEG, terracottaColor);
                } else {
                    if (gateAsset && gateAsset->valid) {
                        const float s = (gateAsset->recommendedScale > 0.0f) ? gateAsset->recommendedScale : 1.0f;
                        const float midY = (gateAsset->localAabb.min.y + gateAsset->localAabb.max.y) * 0.5f * s;
                        const Vector3 drawPos = { enc.position.x, enc.position.y - midY, enc.position.z };
                        R3D_AnimationPlayer* gatePlayer = (propAnimator && propAnimator->isReady())
                            ? propAnimator->getPropPlayer("race_gate", enc.id, enc.completed)
                            : nullptr;
                        if (gatePlayer && gateAsset->hasAnimations && R3D_IsAnimationPlayerValid(*gatePlayer)) {
                            R3D_DrawAnimatedModelEx(gateAsset->model, *gatePlayer, drawPos, gateRot, Vector3{ s, s, s });
                        } else {
                            R3D_DrawModelEx(gateAsset->model, drawPos, gateRot, Vector3{ s, s, s });
                        }
                    }
                    const R3D_Material archMat = makeEmissiveMaterial(terracottaColor, copperColor, 1.8f + 1.4f * pulse);
                    const Quaternion upright = QuaternionFromEuler(PI * 0.5f, gateYaw, 0.0f);
                    R3D_DrawMeshEx(gateTorusMesh_, archMat, enc.position, upright, Vector3{ 1.1f, 1.1f, 1.1f });
                    pushDynamicOmniLight(enc.position, 8.0f, copperColor, 1.6f);
                }
                break;
            }

            case EncounterKind::RECON_SCAN: {
                const float prog = std::clamp(enc.progress, 0.0f, 1.0f);
                const Color scanCol = ColorLerp(goldColor, oliveColor, prog);
                const Quaternion rot = QuaternionFromEuler(0.25f, timeSec * 1.8f, 0.0f);
                if (settings_.forwardLowSpec) {
                    DrawCircle3D(enc.position, enc.radius * 0.65f, Vector3{ 1.0f, 0.0f, 0.0f }, 90.0f, scanCol);
                    DrawSphere(enc.position, 0.65f, scanCol);
                } else {
                    const R3D_Material ringMat = makeEmissiveMaterial(scanCol, scanCol, 1.9f + 1.2f * pulse);
                    R3D_DrawMeshEx(windRingMesh_, ringMat, enc.position, rot, Vector3{ enc.radius * 0.55f, 1.0f, enc.radius * 0.55f });
                    R3D_DrawMesh(orbMesh_, ringMat, Vector3{ enc.position.x, enc.position.y + 0.25f * std::sin(timeSec * 3.0f), enc.position.z }, 1.25f);
                    pushDynamicOmniLight(enc.position, 7.5f, scanCol, 1.7f);
                }
                break;
            }

            case EncounterKind::RIVAL_INTERCEPT: {
                const Color alertCol = Color{ 215, 72, 48, 255 };
                const Quaternion rot = QuaternionFromEuler(0.0f, -timeSec * 2.6f, 0.0f);
                if (settings_.forwardLowSpec) {
                    DrawCircle3D(enc.position, 1.65f, Vector3{ 1.0f, 0.0f, 0.0f }, 90.0f, alertCol);
                } else {
                    const R3D_Material alertMat = makeEmissiveMaterial(alertCol, alertCol, 2.1f + 1.5f * pulse);
                    R3D_DrawMeshEx(windRingMesh_, alertMat, enc.position, rot, Vector3{ 1.55f, 1.1f, 1.55f });
                    R3D_DrawMesh(gateBeaconMesh_, alertMat, Vector3{ enc.position.x, enc.position.y + 0.9f, enc.position.z }, 0.85f);
                }
                break;
            }
        }
    }
}

void RenderEngine::drawProp(const LoadedModelAsset* asset, const PropInstance& inst)
{
    if (!initialized_) {
        return;
    }

    if (settings_.forwardLowSpec) {
        drawForwardProxyProp(asset, inst);
        return;
    }

    if (!asset || !asset->valid) {
        return;
    }

    if (inst.castsShadow) {
        R3D_DrawModelEx(asset->model, inst.position, inst.rotation, inst.scale);
        return;
    }

    if (asset->model.meshes && asset->model.materials && asset->model.meshMaterials) {
        for (int i = 0; i < asset->model.meshCount; ++i) {
            R3D_Mesh meshCopy = asset->model.meshes[i];
            if (!R3D_IsMeshValid(meshCopy)) {
                continue;
            }
            meshCopy.shadowCastMode = R3D_SHADOW_CAST_DISABLED;
            const int matIdx = (asset->model.materialCount > 0)
                ? std::clamp(asset->model.meshMaterials[i], 0, asset->model.materialCount - 1)
                : 0;
            const R3D_Material mat = (asset->model.materialCount > 0)
                ? asset->model.materials[matIdx]
                : R3D_GetDefaultMaterial();
            R3D_DrawMeshEx(meshCopy, mat, inst.position, inst.rotation, inst.scale);
        }
    }
}

void RenderEngine::drawForwardLowSpecDrone(const DroneState& state, float scale)
{
    const float s = (scale > 0.0f) ? (scale * 0.085f) : 0.85f;
    const Vector3 bodyForward = Vector3RotateByQuaternion(Vector3{ 0.0f, 0.0f, -0.34f * s }, state.orientation);
    const Vector3 bodyBack = Vector3RotateByQuaternion(Vector3{ 0.0f, 0.0f, 0.34f * s }, state.orientation);
    const Vector3 upVec = Vector3RotateByQuaternion(Vector3{ 0.0f, 1.0f, 0.0f }, state.orientation);

    // Central fuselage + bright copper nose LED
    DrawCylinderEx(
        Vector3Add(state.position, bodyBack),
        Vector3Add(state.position, bodyForward),
        0.11f * s,
        0.09f * s,
        8,
        Color{ 46, 52, 60, 255 }
    );
    DrawSphere(Vector3Add(state.position, Vector3Scale(bodyForward, 1.15f)), 0.07f * s, Color{ 235, 130, 45, 255 });

    // Four X-frame arms and spinning rotor discs
    const std::array<Vector3, 4> motorOffsets = {{
        {  0.52f * s, 0.06f * s, -0.52f * s },
        { -0.52f * s, 0.06f * s, -0.52f * s },
        { -0.52f * s, 0.06f * s,  0.52f * s },
        {  0.52f * s, 0.06f * s,  0.52f * s }
    }};

    for (size_t i = 0; i < motorOffsets.size(); ++i) {
        const Vector3 motorPos = Vector3Add(state.position, Vector3RotateByQuaternion(motorOffsets[i], state.orientation));
        DrawCylinderEx(state.position, motorPos, 0.035f * s, 0.03f * s, 6, Color{ 78, 84, 94, 255 });
        DrawCylinderEx(
            motorPos,
            Vector3Add(motorPos, Vector3Scale(upVec, 0.045f * s)),
            0.055f * s,
            0.055f * s,
            8,
            Color{ 217, 119, 54, 255 }
        );

        // Rotor disc + spinning blade cross
        const Vector3 discTop = Vector3Add(motorPos, Vector3Scale(upVec, 0.06f * s));
        const Color discColor = state.armed ? Color{ 235, 175, 95, 145 } : Color{ 95, 102, 112, 180 };
        DrawCylinderEx(
            Vector3Add(motorPos, Vector3Scale(upVec, 0.045f * s)),
            discTop,
            0.29f * s,
            0.29f * s,
            10,
            discColor
        );

        const float sign = (i % 2 == 0) ? 1.0f : -1.0f;
        const float ang = forwardRotorPhase_ * sign + static_cast<float>(i) * 0.7f;
        const Vector3 localBlade = { std::cos(ang) * 0.30f * s, 0.065f * s, std::sin(ang) * 0.30f * s };
        const Vector3 bA = Vector3Add(motorPos, Vector3RotateByQuaternion(localBlade, state.orientation));
        const Vector3 bB = Vector3Add(motorPos, Vector3RotateByQuaternion(Vector3Negate(localBlade), state.orientation));
        DrawLine3D(bA, bB, Color{ 245, 240, 232, 255 });
    }
}

void RenderEngine::drawFallbackDrone(const DroneState& state, float scale)
{
    const float s = (scale > 0.0f) ? (scale * 0.1f) : 1.0f;
    R3D_Material bodyMat = R3D_GetDefaultMaterial();
    bodyMat.albedo.color = Color{ 45, 52, 64, 255 };
    bodyMat.orm.roughness = 0.35f;
    bodyMat.orm.metalness = 0.65f;

    const R3D_Material rotorMat = makeEmissiveMaterial(
        Color{ 217, 119, 54, 255 },
        Color{ 217, 119, 54, 255 },
        state.armed ? 1.2f : 0.15f
    );

    R3D_DrawMeshEx(
        droneFallbackBodyMesh_,
        bodyMat,
        state.position,
        state.orientation,
        Vector3{ s, s, s }
    );

    const std::array<Vector3, 4> offsets = {{
        {  0.45f * s, 0.08f * s, -0.45f * s },
        { -0.45f * s, 0.08f * s, -0.45f * s },
        { -0.45f * s, 0.08f * s,  0.45f * s },
        {  0.45f * s, 0.08f * s,  0.45f * s }
    }};
    for (const Vector3& off : offsets) {
        const Vector3 worldOff = Vector3Add(state.position, Vector3RotateByQuaternion(off, state.orientation));
        R3D_DrawMeshEx(
            droneFallbackRotorMesh_,
            rotorMat,
            worldOff,
            state.orientation,
            Vector3{ s, s, s }
        );
    }
}

void RenderEngine::drawAnimatedDrone(const LoadedModelAsset* asset, R3D_AnimationPlayer* player, const DroneState& state, float scale)
{
    if (!initialized_) {
        return;
    }

    if (settings_.forwardLowSpec) {
        drawForwardLowSpecDrone(state, scale);
        return;
    }

    if (!asset || !asset->valid) {
        drawFallbackDrone(state, scale);
        return;
    }

    const float s = (scale > 0.0f) ? scale : ((asset->recommendedScale > 0.0f) ? asset->recommendedScale : 1.0f);
    const Vector3 scaleVec = { s, s, s };

    if (player && asset->hasAnimations && R3D_IsAnimationPlayerValid(*player)) {
        R3D_DrawAnimatedModelEx(asset->model, *player, state.position, state.orientation, scaleVec);
    } else {
        R3D_DrawModelEx(asset->model, state.position, state.orientation, scaleVec);
    }
}

void RenderEngine::drawRaceGates(const std::vector<RaceGate>& gates,
                                 int activeGateIdx,
                                 const LoadedModelAsset* gateAsset,
                                 float timeSec,
                                 const PropAnimator* propAnimator)
{
    if (!initialized_ || gates.empty()) {
        return;
    }

    const R3D_Material pylonMat = settings_.forwardLowSpec
        ? R3D_Material{}
        : []() {
            R3D_Material m = R3D_GetDefaultMaterial();
            m.albedo.color = Color{ 94, 82, 72, 255 };
            m.orm.roughness = 0.55f;
            m.orm.metalness = 0.45f;
            return m;
        }();

    for (size_t i = 0; i < gates.size(); ++i) {
        const RaceGate& gate = gates[i];
        if (!isSphereInFrustum(gate.position, gate.passRadius + 4.0f)) {
            continue;
        }

        const bool isActive = (static_cast<int>(i) == activeGateIdx);
        const bool isPassed = gate.passed;

        // Sun-bleached Costa de Cobre palette: active copper-gold, passed olive-jade, queued terracotta
        const float pulseWave = 0.5f + 0.5f * std::sin(timeSec * 5.5f);
        const Color statusColor = isActive
            ? Color{ 245, 165, 48, 255 }
            : (isPassed ? Color{ 107, 168, 92, 255 } : Color{ 196, 102, 58, 255 });
        const float glowEnergy = isActive ? (2.0f + 1.6f * pulseWave) : (isPassed ? 0.55f : 0.40f);
        const Quaternion gateRot = QuaternionFromEuler(0.0f, gate.yawDeg * DEG2RAD, 0.0f);

        if (settings_.forwardLowSpec) {
            DrawCircle3D(gate.position, gate.passRadius * 0.9f, Vector3{ 0.0f, 1.0f, 0.0f }, gate.yawDeg, statusColor);
            if (isActive) {
                DrawSphere(Vector3{ gate.position.x, gate.position.y + gate.passRadius + 0.4f, gate.position.z }, 0.30f, Color{ 255, 200, 60, 255 });
            }
            continue;
        }

        if (isActive) {
            pushDynamicOmniLight(gate.position, 8.5f, statusColor, 1.9f + 0.9f * pulseWave);
        }

        if (gateAsset && gateAsset->valid) {
            const float baseScale = (gateAsset->recommendedScale > 0.0f) ? gateAsset->recommendedScale : 1.0f;
            const float pulseScale = isActive ? (1.0f + 0.025f * std::sin(timeSec * 5.0f)) : 1.0f;
            const float s = baseScale * pulseScale;

            const float localMidY = (gateAsset->localAabb.min.y + gateAsset->localAabb.max.y) * 0.5f * s;
            const float localBottomY = gateAsset->localAabb.min.y * s;
            const float localTopY = gateAsset->localAabb.max.y * s;

            const Vector3 drawPos = { gate.position.x, gate.position.y - localMidY, gate.position.z };
            R3D_AnimationPlayer* gatePlayer = (propAnimator && propAnimator->isReady())
                ? propAnimator->getPropPlayer("race_gate", static_cast<int>(i), isPassed)
                : nullptr;
            if (gatePlayer && gateAsset->hasAnimations && R3D_IsAnimationPlayerValid(*gatePlayer)) {
                R3D_DrawAnimatedModelEx(gateAsset->model, *gatePlayer, drawPos, gateRot, Vector3{ s, s, s });
            } else {
                R3D_DrawModelEx(gateAsset->model, drawPos, gateRot, Vector3{ s, s, s });
            }

            const float worldBottomY = drawPos.y + localBottomY;
            if (worldBottomY > 0.14f) {
                const float halfSpanX = std::max(0.8f, (gateAsset->localAabb.max.x - gateAsset->localAabb.min.x) * 0.44f * s);
                for (float side : { -1.0f, 1.0f }) {
                    const Vector3 footOff = Vector3RotateByQuaternion(Vector3{ side * halfSpanX, 0.0f, 0.0f }, gateRot);
                    const Vector3 strutPos = {
                        drawPos.x + footOff.x,
                        worldBottomY * 0.5f,
                        drawPos.z + footOff.z
                    };
                    R3D_DrawMeshEx(gatePylonMesh_, pylonMat, strutPos, QuaternionIdentity(), Vector3{ 1.0f, worldBottomY, 1.0f });
                }
            }

            const R3D_Material beaconMat = makeEmissiveMaterial(statusColor, statusColor, glowEnergy, 0.25f, 0.1f);
            const float beaconScale = isActive ? (1.15f + 0.25f * pulseWave) : 0.72f;
            const Vector3 beaconPos = { gate.position.x, drawPos.y + localTopY + 0.34f, gate.position.z };
            R3D_DrawMesh(gateBeaconMesh_, beaconMat, beaconPos, beaconScale);
        } else {
            const R3D_Material ringMat = makeEmissiveMaterial(statusColor, statusColor, glowEnergy, 0.25f, 0.15f);
            const Quaternion uprightRot = QuaternionFromEuler(PI * 0.5f, gate.yawDeg * DEG2RAD, 0.0f);
            const float ringScale = std::max(0.5f, gate.passRadius / 1.65f);
            R3D_DrawMeshEx(gateTorusMesh_, ringMat, gate.position, uprightRot, Vector3{ ringScale, ringScale, ringScale });

            const float pylonHeight = std::max(0.1f, gate.position.y - gate.passRadius * 0.9f);
            if (pylonHeight > 0.12f) {
                R3D_DrawMeshEx(
                    gatePylonMesh_,
                    pylonMat,
                    Vector3{ gate.position.x, pylonHeight * 0.5f, gate.position.z },
                    QuaternionIdentity(),
                    Vector3{ 1.0f, pylonHeight, 1.0f }
                );
            }
        }
    }
}

void RenderEngine::drawPickups(const std::vector<PickupItem>& pickups, const LoadedModelAsset* orbAsset, const LoadedModelAsset* batteryAsset, float timeSec)
{
    if (!initialized_) {
        return;
    }

    for (const PickupItem& item : pickups) {
        if (!item.active) {
            continue;
        }
        if (!isSphereInFrustum(item.position, item.radius + 1.5f)) {
            continue;
        }

        const float bob = 0.16f * std::sin(timeSec * 2.8f + item.bobPhase);
        const float spin = timeSec * 1.9f + item.bobPhase;
        const float tilt = 0.16f * std::sin(timeSec * 1.6f + item.bobPhase);
        const Vector3 targetPos = { item.position.x, item.position.y + bob, item.position.z };
        const Quaternion rot = QuaternionFromEuler(tilt, spin, 0.0f);

        const bool isOrb = (item.kind == PickupKind::DATA_ORB);
        const Color glowColor = isOrb ? Color{ 234, 179, 28, 255 } : Color{ 107, 172, 82, 255 };

        if (settings_.forwardLowSpec) {
            if (isOrb) {
                DrawSphere(targetPos, 0.42f, glowColor);
            } else {
                DrawCubeV(targetPos, Vector3{ 0.48f, 0.68f, 0.36f }, glowColor);
            }
            continue;
        }

        pushDynamicOmniLight(targetPos, 3.4f, glowColor, 1.35f);

        const LoadedModelAsset* asset = isOrb ? orbAsset : batteryAsset;
        if (asset && asset->valid) {
            const float s = (asset->recommendedScale > 0.0f) ? asset->recommendedScale : 1.0f;
            const Vector3 localCenter = {
                (asset->localAabb.min.x + asset->localAabb.max.x) * 0.5f * s,
                (asset->localAabb.min.y + asset->localAabb.max.y) * 0.5f * s,
                (asset->localAabb.min.z + asset->localAabb.max.z) * 0.5f * s
            };
            const Vector3 rotatedCenter = Vector3RotateByQuaternion(localCenter, rot);
            const Vector3 drawPos = Vector3Subtract(targetPos, rotatedCenter);
            R3D_DrawModelEx(asset->model, drawPos, rot, Vector3{ s, s, s });
        } else {
            const R3D_Material mat = makeEmissiveMaterial(glowColor, glowColor, 2.0f, 0.22f, 0.2f);
            const R3D_Mesh& mesh = isOrb ? orbMesh_ : batteryMesh_;
            R3D_DrawMeshEx(mesh, mat, targetPos, rot, Vector3{ 1.0f, 1.0f, 1.0f });
        }
    }
}

void RenderEngine::drawParticles()
{
    if (!initialized_ || particles_.empty()) {
        return;
    }

    if (settings_.forwardLowSpec) {
        const int maxForward = std::min(static_cast<int>(particles_.size()), 96);
        for (int i = 0; i < maxForward; ++i) {
            const Particle& p = particles_[static_cast<size_t>(i)];
            const float ratio = std::clamp(p.life / std::max(0.001f, p.maxLife), 0.0f, 1.0f);
            const float s = p.size * (0.35f + 0.65f * ratio);
            const Color col = Color{
                p.color.r,
                p.color.g,
                p.color.b,
                static_cast<unsigned char>(static_cast<float>(p.color.a) * ratio)
            };
            DrawCubeV(p.pos, Vector3{ s, s, s }, col);
        }
        return;
    }

    const int count = std::min(static_cast<int>(particles_.size()), kMaxParticles);
    if (count <= 0) {
        return;
    }

    Vector3* positions = static_cast<Vector3*>(R3D_MapInstances(particleInstances_, R3D_INSTANCE_POSITION, true));
    Vector3* scales = static_cast<Vector3*>(R3D_MapInstances(particleInstances_, R3D_INSTANCE_SCALE, true));
    Color* colors = static_cast<Color*>(R3D_MapInstances(particleInstances_, R3D_INSTANCE_COLOR, true));

    if (positions && scales && colors) {
        for (int i = 0; i < count; ++i) {
            const Particle& p = particles_[static_cast<size_t>(i)];
            const float ratio = std::clamp(p.life / std::max(0.001f, p.maxLife), 0.0f, 1.0f);
            const float s = p.size * (0.25f + 0.75f * ratio);

            positions[i] = p.pos;
            scales[i] = Vector3{ s, s, s };
            colors[i] = Color{
                p.color.r,
                p.color.g,
                p.color.b,
                static_cast<unsigned char>(static_cast<float>(p.color.a) * ratio)
            };
        }
    }

    R3D_UnmapInstances(particleInstances_, R3D_INSTANCE_POSITION | R3D_INSTANCE_SCALE | R3D_INSTANCE_COLOR);

    if (positions && scales && colors) {
        R3D_DrawMeshInstanced(particleMesh_, particleMat_, particleInstances_, count);
    }
}

void RenderEngine::endScene()
{
    if (!initialized_) {
        return;
    }

    if (settings_.forwardLowSpec) {
        EndMode3D();
    } else {
        R3D_End();
    }
}

Camera3D RenderEngine::getCamera() const
{
    return camera_;
}

int RenderEngine::getLastVisibleProps() const
{
    return visiblePropsCount_;
}

int RenderEngine::getLastCulledProps() const
{
    return culledPropsCount_;
}

int RenderEngine::getLastInstancedBatches() const
{
    return instancedBatchCount_;
}

} // namespace quad

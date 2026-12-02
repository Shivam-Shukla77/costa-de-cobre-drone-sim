#include "engine/model_loader.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

namespace quad {

namespace {

constexpr float kTargetDroneSpanMeters = 1.70f;

std::string toLowerAscii(std::string s) {
    for (char& ch : s) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return s;
}

std::string trimAscii(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) {
        --end;
    }
    return s.substr(start, end - start);
}

std::string prettifyStem(const std::string& stem) {
    std::string out;
    out.reserve(stem.size());
    bool capNext = true;
    for (char ch : stem) {
        if (ch == '_' || ch == '-') {
            out.push_back(' ');
            capNext = true;
        } else if (capNext) {
            out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
            capNext = false;
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

bool hasExtension(const fs::path& p, bool allowGltf) {
    const std::string ext = toLowerAscii(p.extension().string());
    if (ext == ".glb") {
        return true;
    }
    if (allowGltf && ext == ".gltf") {
        return true;
    }
    return false;
}

std::string normalizePathKey(const fs::path& p) {
    std::error_code ec;
    fs::path canon = fs::weakly_canonical(p, ec);
    if (ec) {
        canon = p.lexically_normal();
    }
    std::string key = canon.generic_string();
#ifdef _WIN32
    key = toLowerAscii(std::move(key));
#endif
    return key;
}

std::vector<fs::path> collectFilesRecursive(const fs::path& dir, bool allowGltf) {
    std::vector<fs::path> files;
    std::error_code ec;
    if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) {
        return files;
    }
    fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec);
    fs::recursive_directory_iterator end;
    while (it != end) {
        if (!ec && it->is_regular_file(ec) && hasExtension(it->path(), allowGltf)) {
            files.push_back(it->path());
        }
        it.increment(ec);
    }
    std::sort(files.begin(), files.end(), [](const fs::path& a, const fs::path& b) {
        return a.generic_string() < b.generic_string();
    });
    return files;
}

std::vector<fs::path> collectTopLevelGlb(const fs::path& dir) {
    std::vector<fs::path> files;
    std::error_code ec;
    if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) {
        return files;
    }
    fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec);
    fs::directory_iterator end;
    while (it != end) {
        if (!ec && it->is_regular_file(ec) && hasExtension(it->path(), false)) {
            files.push_back(it->path());
        }
        it.increment(ec);
    }
    std::sort(files.begin(), files.end(), [](const fs::path& a, const fs::path& b) {
        return a.generic_string() < b.generic_string();
    });
    return files;
}

AssetCategory classifyPropCategory(const std::string& id) {
    const std::string lower = toLowerAscii(id);
    if (lower.find("gate") != std::string::npos) {
        return AssetCategory::GATE;
    }
    if (lower.find("orb") != std::string::npos ||
        lower.find("battery") != std::string::npos ||
        lower.find("pickup") != std::string::npos) {
        return AssetCategory::PICKUP;
    }
    return AssetCategory::PROP;
}

float parseFloatOrDefault(const std::string& s, float fallback) {
    if (s.empty()) {
        return fallback;
    }
    char* endPtr = nullptr;
    const float v = std::strtof(s.c_str(), &endPtr);
    if (endPtr == s.c_str() || !std::isfinite(v)) {
        return fallback;
    }
    return v;
}

Color parseAccentColor(const std::string& s, Color fallback) {
    std::stringstream ss(s);
    std::string part;
    int channels[4] = { fallback.r, fallback.g, fallback.b, fallback.a };
    int idx = 0;
    while (idx < 4 && std::getline(ss, part, ',')) {
        const std::string trimmed = trimAscii(part);
        if (trimmed.empty()) {
            return fallback;
        }
        char* endPtr = nullptr;
        const long val = std::strtol(trimmed.c_str(), &endPtr, 10);
        if (endPtr == trimmed.c_str()) {
            return fallback;
        }
        channels[idx] = std::clamp(static_cast<int>(val), 0, 255);
        ++idx;
    }
    if (idx < 3) {
        return fallback;
    }
    return Color{
        static_cast<unsigned char>(channels[0]),
        static_cast<unsigned char>(channels[1]),
        static_cast<unsigned char>(channels[2]),
        static_cast<unsigned char>(idx >= 4 ? channels[3] : 255)
    };
}

void parseDroneSidecarCfg(const fs::path& cfgPath, LoadedModelAsset& asset) {
    std::ifstream file(cfgPath);
    if (!file.is_open()) {
        return;
    }

    std::string line;
    while (std::getline(file, line)) {
        const std::string trimmed = trimAscii(line);
        if (trimmed.empty() || trimmed[0] == '#' || trimmed[0] == ';') {
            continue;
        }
        const size_t eqPos = trimmed.find('=');
        if (eqPos == std::string::npos) {
            continue;
        }

        const std::string key = toLowerAscii(trimAscii(trimmed.substr(0, eqPos)));
        const std::string val = trimAscii(trimmed.substr(eqPos + 1));
        if (key.empty() || val.empty()) {
            continue;
        }

        if (key == "name") {
            asset.name = val;
            asset.droneSpec.displayName = val;
        } else if (key == "description") {
            asset.droneSpec.description = val;
        } else if (key == "mass") {
            asset.droneSpec.massKg = std::clamp(parseFloatOrDefault(val, asset.droneSpec.massKg), 0.01f, 50.0f);
        } else if (key == "thrust_ratio") {
            asset.droneSpec.maxThrustRatio = std::clamp(parseFloatOrDefault(val, asset.droneSpec.maxThrustRatio), 1.0f, 10.0f);
        } else if (key == "max_speed") {
            asset.droneSpec.maxSpeedMps = std::clamp(parseFloatOrDefault(val, asset.droneSpec.maxSpeedMps), 1.0f, 100.0f);
        } else if (key == "agility") {
            asset.droneSpec.agility = std::clamp(parseFloatOrDefault(val, asset.droneSpec.agility), 0.1f, 5.0f);
        } else if (key == "drag") {
            asset.droneSpec.dragCoeff = std::clamp(parseFloatOrDefault(val, asset.droneSpec.dragCoeff), 0.01f, 5.0f);
        } else if (key == "battery_drain") {
            asset.droneSpec.batteryDrainPerSec = std::clamp(parseFloatOrDefault(val, asset.droneSpec.batteryDrainPerSec), 0.0f, 20.0f);
        } else if (key == "accent") {
            asset.droneSpec.accentColor = parseAccentColor(val, asset.droneSpec.accentColor);
        } else if (key == "visual_scale" || key == "scale") {
            const float customScale = std::clamp(parseFloatOrDefault(val, asset.recommendedScale), 0.05f, 100.0f);
            asset.recommendedScale = customScale;
            asset.droneSpec.visualScale = customScale;
        }
    }
}

const char* categoryTag(AssetCategory cat) {
    switch (cat) {
        case AssetCategory::DRONE:  return "DRONE";
        case AssetCategory::PROP:   return "PROP";
        case AssetCategory::PICKUP: return "PICKUP";
        case AssetCategory::GATE:   return "GATE";
    }
    return "ASSET";
}

std::string formatClipList(const LoadedModelAsset& asset) {
    if (!asset.hasAnimations || !asset.animLib.animations || asset.animLib.count <= 0) {
        return {};
    }
    std::string clips;
    for (int i = 0; i < asset.animLib.count; ++i) {
        if (i > 0) {
            clips += ',';
        }
        const char* clipName = asset.animLib.animations[i].name;
        clips += (clipName && clipName[0] != '\0') ? clipName : "<unnamed>";
    }
    return clips;
}

size_t computeAssetMemoryBytes(const LoadedModelAsset& asset, std::unordered_set<unsigned int>* seenTextures) {
    if (!asset.valid) {
        return 0;
    }

    size_t totalBytes = sizeof(LoadedModelAsset);

    auto addTextureBytes = [&](const Texture2D& tex) {
        if (tex.id == 0 || tex.width <= 0 || tex.height <= 0) {
            return;
        }
        if (seenTextures && !seenTextures->insert(tex.id).second) {
            return;
        }
        int baseBytes = GetPixelDataSize(tex.width, tex.height, tex.format);
        if (baseBytes <= 0) {
            baseBytes = tex.width * tex.height * 4;
        }
        size_t texBytes = static_cast<size_t>(baseBytes);
        if (tex.mipmaps > 1) {
            texBytes += texBytes / 3;
        }
        totalBytes += texBytes;
    };

    const R3D_Model& m = asset.model;
    if (m.meshes && m.meshCount > 0) {
        totalBytes += static_cast<size_t>(m.meshCount) * sizeof(R3D_Mesh);
        for (int i = 0; i < m.meshCount; ++i) {
            const int vCount = std::max(m.meshes[i].vertexCount, m.meshes[i].vertexCapacity);
            const int iCount = std::max(m.meshes[i].indexCount, m.meshes[i].indexCapacity);
            if (vCount > 0) {
                totalBytes += static_cast<size_t>(vCount) * sizeof(R3D_Vertex);
            }
            if (iCount > 0) {
                totalBytes += static_cast<size_t>(iCount) * sizeof(uint32_t);
            }
        }
    }

    if (m.meshData && m.meshCount > 0) {
        totalBytes += static_cast<size_t>(m.meshCount) * sizeof(R3D_MeshData);
        for (int i = 0; i < m.meshCount; ++i) {
            if (m.meshData[i].vertexCount > 0) {
                totalBytes += static_cast<size_t>(m.meshData[i].vertexCount) * sizeof(R3D_Vertex);
            }
            if (m.meshData[i].indexCount > 0) {
                totalBytes += static_cast<size_t>(m.meshData[i].indexCount) * sizeof(uint32_t);
            }
        }
    }

    if (m.materials && m.materialCount > 0) {
        totalBytes += static_cast<size_t>(m.materialCount) * sizeof(R3D_Material);
        for (int i = 0; i < m.materialCount; ++i) {
            addTextureBytes(m.materials[i].albedo.texture);
            addTextureBytes(m.materials[i].emission.texture);
            addTextureBytes(m.materials[i].normal.texture);
            addTextureBytes(m.materials[i].orm.texture);
        }
    }

    if (m.skeleton.boneCount > 0) {
        const size_t bones = static_cast<size_t>(m.skeleton.boneCount);
        totalBytes += bones * (sizeof(R3D_BoneInfo) + 3 * sizeof(Matrix) + 32);
    }

    if (asset.hasAnimations && asset.animLib.animations && asset.animLib.count > 0) {
        totalBytes += static_cast<size_t>(asset.animLib.count) * sizeof(R3D_Animation);
        for (int a = 0; a < asset.animLib.count; ++a) {
            const R3D_Animation& anim = asset.animLib.animations[a];
            if (!anim.channels || anim.channelCount <= 0) {
                continue;
            }
            totalBytes += static_cast<size_t>(anim.channelCount) * sizeof(R3D_AnimationChannel);
            for (int c = 0; c < anim.channelCount; ++c) {
                const R3D_AnimationChannel& ch = anim.channels[c];
                if (ch.translation.count > 0) {
                    totalBytes += static_cast<size_t>(ch.translation.count) * (sizeof(float) + sizeof(Vector3));
                }
                if (ch.rotation.count > 0) {
                    totalBytes += static_cast<size_t>(ch.rotation.count) * (sizeof(float) + sizeof(Quaternion));
                }
                if (ch.scale.count > 0) {
                    totalBytes += static_cast<size_t>(ch.scale.count) * (sizeof(float) + sizeof(Vector3));
                }
            }
        }
    }

    return totalBytes;
}

} // namespace

ModelLoader::~ModelLoader() {
    unloadAll();
}

void ModelLoader::scanAndLoadDirectory(const std::string& rootAssetsDir, CommEngine* comm) {
    unloadAll();
    scanAndLoadInternal(rootAssetsDir, comm);

    if (comm != nullptr && !assets_.empty()) {
        struct AssetMemEntry {
            const LoadedModelAsset* asset;
            size_t kb;
        };
        std::vector<AssetMemEntry> entries;
        entries.reserve(assets_.size());
        for (const auto& a : assets_) {
            if (!a || !a->valid) {
                continue;
            }
            std::unordered_set<unsigned int> localTex;
            const size_t kb = (computeAssetMemoryBytes(*a, &localTex) + 1023) / 1024;
            entries.push_back({ a.get(), kb });
        }
        std::sort(entries.begin(), entries.end(), [](const AssetMemEntry& lhs, const AssetMemEntry& rhs) {
            if (lhs.kb != rhs.kb) {
                return lhs.kb > rhs.kb;
            }
            return lhs.asset->id < rhs.asset->id;
        });

        const size_t totalKb = getEstimatedMemoryKb();
        std::string summary = "Memory Total=" + std::to_string(totalKb) + "KB Top5: ";
        const size_t topN = std::min<size_t>(5, entries.size());
        for (size_t i = 0; i < topN; ++i) {
            if (i > 0) {
                summary += ", ";
            }
            summary += entries[i].asset->id + "=" + std::to_string(entries[i].kb) + "KB";
        }
        comm->publish(CommTopic::MODEL_LOADED, "ModelLoader", summary, static_cast<float>(totalKb));
    }
}

bool ModelLoader::rescanNewAssets(const std::string& rootAssetsDir, CommEngine* comm) {
    return scanAndLoadInternal(rootAssetsDir, comm) > 0;
}

size_t ModelLoader::scanAndLoadInternal(const std::string& rootAssetsDir, CommEngine* comm) {
    if (rootAssetsDir.empty()) {
        return 0;
    }

    std::error_code ec;
    const fs::path root(rootAssetsDir);
    if (!fs::exists(root, ec) || !fs::is_directory(root, ec)) {
        return 0;
    }

    size_t newlyLoaded = 0;

    // 1. Scan rootAssetsDir/drones recursively (*.glb, *.gltf)
    for (const fs::path& file : collectFilesRecursive(root / "drones", true)) {
        const std::string pathKey = normalizePathKey(file);
        const std::string idKey = toLowerAscii(file.stem().string());
        if (loadedPaths_.find(pathKey) != loadedPaths_.end() ||
            loadedIds_.find(idKey) != loadedIds_.end()) {
            continue;
        }
        if (loadAssetFile(file.generic_string(), AssetCategory::DRONE, false, comm)) {
            ++newlyLoaded;
        }
    }

    // 2. Scan rootAssetsDir/props recursively (*.glb, *.gltf)
    for (const fs::path& file : collectFilesRecursive(root / "props", true)) {
        const std::string pathKey = normalizePathKey(file);
        const std::string idKey = toLowerAscii(file.stem().string());
        if (loadedPaths_.find(pathKey) != loadedPaths_.end() ||
            loadedIds_.find(idKey) != loadedIds_.end()) {
            continue;
        }
        const AssetCategory cat = classifyPropCategory(file.stem().string());
        if (loadAssetFile(file.generic_string(), cat, false, comm)) {
            ++newlyLoaded;
        }
    }

    // 3. Scan top-level rootAssetsDir (*.glb) if unique by both path and asset id
    for (const fs::path& file : collectTopLevelGlb(root)) {
        const std::string pathKey = normalizePathKey(file);
        const std::string idKey = toLowerAscii(file.stem().string());
        if (loadedPaths_.find(pathKey) != loadedPaths_.end() ||
            loadedIds_.find(idKey) != loadedIds_.end()) {
            continue;
        }
        const AssetCategory cat = classifyPropCategory(file.stem().string());
        if (loadAssetFile(file.generic_string(), cat, true, comm)) {
            ++newlyLoaded;
        }
    }

    return newlyLoaded;
}

bool ModelLoader::loadAssetFile(const std::string& filePath, AssetCategory categoryHint, bool inferDroneIfTopLevel, CommEngine* comm) {
    const fs::path p(filePath);
    const std::string pathKey = normalizePathKey(p);
    const std::string stem = p.stem().string();
    if (stem.empty()) {
        return false;
    }

    R3D_Model model = R3D_LoadModel(filePath.c_str());
    if (model.meshCount <= 0 || model.meshes == nullptr) {
        R3D_UnloadModel(model, true);
        return false;
    }

    auto asset = std::make_unique<LoadedModelAsset>();
    asset->id = stem;
    asset->name = prettifyStem(stem);
    asset->filePath = p.generic_string();
    asset->model = model;
    asset->valid = true;
    asset->meshCount = model.meshCount;
    asset->materialCount = model.materialCount;
    asset->boneCount = model.skeleton.boneCount;
    asset->hasSkeleton = (model.skeleton.boneCount > 0);
    asset->localAabb = model.aabb;

    if (asset->hasSkeleton) {
        asset->animLib = R3D_LoadAnimationLib(filePath.c_str());
        if (asset->animLib.count > 0 && asset->animLib.animations != nullptr) {
            asset->hasAnimations = true;
        } else {
            R3D_UnloadAnimationLib(asset->animLib);
            asset->animLib = R3D_AnimationLib{};
            asset->hasAnimations = false;
        }
    }

    std::error_code ec;
    fs::path cfgPath = p;
    cfgPath.replace_extension(".cfg");
    const bool hasCfg = fs::exists(cfgPath, ec) && fs::is_regular_file(cfgPath, ec);

    AssetCategory finalCategory = categoryHint;
    if (inferDroneIfTopLevel && (hasCfg || asset->hasSkeleton)) {
        finalCategory = AssetCategory::DRONE;
    }
    asset->category = finalCategory;

    const float spanX = std::fabs(asset->localAabb.max.x - asset->localAabb.min.x);
    const float spanZ = std::fabs(asset->localAabb.max.z - asset->localAabb.min.z);
    const float widthXZ = std::max(spanX, spanZ);

    const bool isDroneSized = (finalCategory == AssetCategory::DRONE) ||
                              (toLowerAscii(stem) == "rival_drone");
    if (isDroneSized) {
        if (widthXZ > 1e-4f && std::isfinite(widthXZ)) {
            asset->recommendedScale = std::clamp(kTargetDroneSpanMeters / widthXZ, 0.05f, 50.0f);
        } else {
            asset->recommendedScale = 10.0f;
        }
    } else {
        asset->recommendedScale = 1.0f;
    }

    if (finalCategory == AssetCategory::DRONE) {
        asset->droneSpec.id = asset->id;
        asset->droneSpec.displayName = asset->name;
        asset->droneSpec.description = "Custom dynamically loaded quadcopter";
        asset->droneSpec.modelPath = asset->filePath;
        asset->droneSpec.visualScale = asset->recommendedScale;
        const float scaledSpan = (widthXZ > 1e-4f && std::isfinite(widthXZ))
            ? (widthXZ * asset->recommendedScale)
            : kTargetDroneSpanMeters;
        asset->droneSpec.collisionRadius = std::clamp(0.5f * scaledSpan, 0.45f, 1.5f);

        if (hasCfg) {
            parseDroneSidecarCfg(cfgPath, *asset);
        }
    }

    const LoadedModelAsset* rawPtr = asset.get();
    loadedPaths_.insert(pathKey);
    loadedIds_.insert(toLowerAscii(asset->id));

    if (finalCategory == AssetCategory::DRONE) {
        dronePtrs_.push_back(rawPtr);
    }
    assets_.push_back(std::move(asset));

    if (comm != nullptr) {
        char buf[384]{};
        const std::string clips = formatClipList(*rawPtr);
        if (!clips.empty()) {
            std::snprintf(
                buf, sizeof(buf),
                "[%s] %s (%s) meshes=%d bones=%d anims=%d clips=[%s] scale=%.2f",
                categoryTag(rawPtr->category),
                rawPtr->name.c_str(),
                rawPtr->id.c_str(),
                rawPtr->meshCount,
                rawPtr->boneCount,
                rawPtr->animLib.count,
                clips.c_str(),
                rawPtr->recommendedScale);
        } else {
            std::snprintf(
                buf, sizeof(buf),
                "[%s] %s (%s) meshes=%d bones=%d anims=%d scale=%.2f",
                categoryTag(rawPtr->category),
                rawPtr->name.c_str(),
                rawPtr->id.c_str(),
                rawPtr->meshCount,
                rawPtr->boneCount,
                rawPtr->animLib.count,
                rawPtr->recommendedScale);
        }
        comm->publish(CommTopic::MODEL_LOADED, "ModelLoader", buf, rawPtr->recommendedScale);
    }

    return true;
}

void ModelLoader::unloadAll() {
    dronePtrs_.clear();
    loadedPaths_.clear();
    loadedIds_.clear();

    for (auto it = assets_.rbegin(); it != assets_.rend(); ++it) {
        LoadedModelAsset* asset = it->get();
        if (!asset) {
            continue;
        }
        if (asset->hasAnimations || asset->animLib.animations != nullptr) {
            R3D_UnloadAnimationLib(asset->animLib);
            asset->animLib = R3D_AnimationLib{};
            asset->hasAnimations = false;
        }
        if (asset->valid || asset->model.meshes != nullptr || asset->model.meshCount > 0) {
            R3D_UnloadModel(asset->model, true);
            asset->model = R3D_Model{};
            asset->valid = false;
        }
    }
    assets_.clear();
}

const std::vector<const LoadedModelAsset*>& ModelLoader::getDrones() const {
    return dronePtrs_;
}

const LoadedModelAsset* ModelLoader::findById(const std::string& id) const {
    for (const auto& asset : assets_) {
        if (asset && asset->id == id) {
            return asset.get();
        }
    }
    // Case-insensitive exact match (e.g. "Barrel_01" -> "barrel_01")
    const std::string lowerId = toLowerAscii(id);
    for (const auto& asset : assets_) {
        if (asset && toLowerAscii(asset->id) == lowerId) {
            return asset.get();
        }
    }
    // Convenience fallback for Poly Haven 1k suffixed assets (e.g. "ammo_box" -> "ammo_box_1k")
    const std::string lowerWith1k = lowerId + "_1k";
    for (const auto& asset : assets_) {
        if (asset && toLowerAscii(asset->id) == lowerWith1k) {
            return asset.get();
        }
    }
    return nullptr;
}

const LoadedModelAsset* ModelLoader::getDroneByIndex(int idx) const {
    if (idx < 0 || idx >= static_cast<int>(dronePtrs_.size())) {
        return nullptr;
    }
    return dronePtrs_[static_cast<size_t>(idx)];
}

std::vector<std::string> ModelLoader::getAssetSummaries() const {
    std::vector<std::string> summaries;
    summaries.reserve(assets_.size());
    for (const auto& asset : assets_) {
        if (!asset) {
            continue;
        }
        char buf[256]{};
        std::snprintf(
            buf, sizeof(buf),
            "[%s] %s | id=%s | meshes=%d bones=%d anims=%d scale=%.2f",
            categoryTag(asset->category),
            asset->name.c_str(),
            asset->id.c_str(),
            asset->meshCount,
            asset->boneCount,
            asset->animLib.count,
            asset->recommendedScale);
        summaries.emplace_back(buf);
    }
    return summaries;
}

size_t ModelLoader::getEstimatedMemoryKb() const {
    size_t totalBytes = 0;
    std::unordered_set<unsigned int> countedTextures;
    for (const auto& asset : assets_) {
        if (asset) {
            totalBytes += computeAssetMemoryBytes(*asset, &countedTextures);
        }
    }
    return (totalBytes + 1023) / 1024;
}

size_t ModelLoader::getAssetEstimatedMemoryKb(const std::string& id) const {
    const LoadedModelAsset* asset = findById(id);
    if (!asset || !asset->valid) {
        return 0;
    }
    std::unordered_set<unsigned int> assetTextures;
    const size_t bytes = computeAssetMemoryBytes(*asset, &assetTextures);
    return (bytes + 1023) / 1024;
}

int ModelLoader::findAnimationIndex(const LoadedModelAsset* asset, const char* clipName) const {
    if (!asset || !asset->valid || !asset->hasAnimations ||
        !asset->animLib.animations || asset->animLib.count <= 0 ||
        !clipName || clipName[0] == '\0') {
        return -1;
    }
    const int exactIdx = R3D_GetAnimationIndex(asset->animLib, clipName);
    if (exactIdx >= 0 && exactIdx < asset->animLib.count) {
        return exactIdx;
    }
    const std::string target = toLowerAscii(clipName);
    for (int i = 0; i < asset->animLib.count; ++i) {
        if (toLowerAscii(asset->animLib.animations[i].name) == target) {
            return i;
        }
    }
    return -1;
}

const char* ModelLoader::getAnimationName(const LoadedModelAsset* asset, int index) const {
    if (!asset || !asset->valid || !asset->hasAnimations || !asset->animLib.animations) {
        return nullptr;
    }
    if (index < 0 || index >= asset->animLib.count) {
        return nullptr;
    }
    return asset->animLib.animations[index].name;
}

} // namespace quad

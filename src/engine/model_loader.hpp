#pragma once

#include "core/types.hpp"
#include "engine/comm_engine.hpp"
#include <cstddef>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

namespace quad {

/**
 * @brief Dynamically discovers, loads, scales, and manages .glb/.gltf models and drone .cfg sidecars.
 */
class ModelLoader {
public:
    ModelLoader() = default;
    ~ModelLoader();

    ModelLoader(const ModelLoader&) = delete;
    ModelLoader& operator=(const ModelLoader&) = delete;

    /**
     * Clears any currently loaded models and scans rootAssetsDir/drones,
     * rootAssetsDir/props, and unique top-level *.glb files.
     */
    void scanAndLoadDirectory(const std::string& rootAssetsDir, CommEngine* comm = nullptr);

    /**
     * Incrementally scans rootAssetsDir for newly added models not yet loaded.
     * Returns true if at least one new valid model was loaded.
     */
    bool rescanNewAssets(const std::string& rootAssetsDir, CommEngine* comm = nullptr);

    /** Unloads all R3D models and animation libraries managed by this loader. */
    void unloadAll();

    /** Returns stable pointers to all loaded playable drone assets. */
    const std::vector<const LoadedModelAsset*>& getDrones() const;

    /** Looks up any loaded asset (drone, prop, pickup, or gate) by id (file stem). */
    const LoadedModelAsset* findById(const std::string& id) const;

    /** Returns the drone asset at idx, or nullptr if out of range. */
    const LoadedModelAsset* getDroneByIndex(int idx) const;

    /** Returns human-readable summary strings for every loaded asset. */
    std::vector<std::string> getAssetSummaries() const;

    /** Returns approximate GPU/CPU memory usage (in KiB) across all loaded models, textures, skeletons, and animations. */
    size_t getEstimatedMemoryKb() const;

    /** Returns approximate GPU/CPU memory usage (in KiB) for a single loaded asset id, or 0 if not found. */
    size_t getAssetEstimatedMemoryKb(const std::string& id) const;

    /**
     * Looks up an animation clip index by name on a loaded asset (wraps R3D_GetAnimationIndex
     * with null/bounds safety and case-insensitive fallback). Returns -1 if not found.
     */
    int findAnimationIndex(const LoadedModelAsset* asset, const char* clipName) const;

    /**
     * Returns the null-terminated name of animation clip at index on a loaded asset,
     * or nullptr if the asset has no animations or index is out of bounds.
     */
    const char* getAnimationName(const LoadedModelAsset* asset, int index) const;

private:
    size_t scanAndLoadInternal(const std::string& rootAssetsDir, CommEngine* comm);
    bool loadAssetFile(const std::string& filePath, AssetCategory categoryHint, bool inferDroneIfTopLevel, CommEngine* comm);

    std::vector<std::unique_ptr<LoadedModelAsset>> assets_;
    std::vector<const LoadedModelAsset*> dronePtrs_;
    std::unordered_set<std::string> loadedPaths_;
    std::unordered_set<std::string> loadedIds_;
};

} // namespace quad

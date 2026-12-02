#include "engine/prop_animator.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>

namespace quad {

namespace {

std::string toLowerAscii(std::string s) {
    for (char& ch : s) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return s;
}

bool isRiggedAsset(const LoadedModelAsset* asset) {
    return asset != nullptr &&
           asset->valid &&
           asset->hasSkeleton &&
           asset->hasAnimations &&
           asset->model.skeleton.boneCount > 0 &&
           asset->animLib.count > 0 &&
           asset->animLib.animations != nullptr;
}

bool isSameAssetBacking(const LoadedModelAsset* asset, const R3D_AnimationPlayer& player) {
    return isRiggedAsset(asset) &&
           R3D_IsAnimationPlayerValid(player) &&
           asset->animLib.animations == player.animLib.animations &&
           asset->animLib.count == player.animLib.count &&
           asset->model.skeleton.boneCount == player.skeleton.boneCount;
}

int resolveClip(const ModelLoader& loader,
                const LoadedModelAsset* asset,
                const char* clipName,
                int fallbackClip) {
    const int idx = loader.findAnimationIndex(asset, clipName);
    if (idx >= 0) {
        return idx;
    }
    if (fallbackClip >= 0 && asset && fallbackClip < asset->animLib.count) {
        return fallbackClip;
    }
    return (asset && asset->animLib.count > 0) ? 0 : -1;
}

float getLibClipDurationSec(const R3D_AnimationLib& animLib, int clipIndex) {
    if (!animLib.animations || clipIndex < 0 || clipIndex >= animLib.count) {
        return 0.0f;
    }
    const R3D_Animation& anim = animLib.animations[clipIndex];
    if (!std::isfinite(anim.duration) || anim.duration <= 0.0f ||
        !std::isfinite(anim.ticksPerSecond) || anim.ticksPerSecond <= 0.0f) {
        return 0.0f;
    }
    return anim.duration / anim.ticksPerSecond;
}

float smoothTowards(float current, float target, float dt, float rate = 8.0f) {
    if (dt <= 0.0f) {
        return current;
    }
    const float alpha = 1.0f - std::exp(-rate * dt);
    return current + (target - current) * alpha;
}

bool createConfiguredPlayer(const LoadedModelAsset* asset,
                            int initialClip,
                            bool loop,
                            float initialSpeed,
                            float phaseFraction,
                            R3D_AnimationPlayer& outPlayer) {
    outPlayer = R3D_AnimationPlayer{};
    if (!isRiggedAsset(asset) || initialClip < 0 || initialClip >= asset->animLib.count) {
        return false;
    }

    R3D_AnimationPlayer created = R3D_LoadAnimationPlayer(asset->model.skeleton, asset->animLib);
    if (!R3D_IsAnimationPlayerValid(created)) {
        R3D_UnloadAnimationPlayer(created);
        return false;
    }

    R3D_SetAnimationLoop(&created, initialClip, loop);
    R3D_PlayAnimation(&created, initialClip);
    R3D_SetAnimationSpeed(&created, initialClip, initialSpeed);

    const float durationSec = getLibClipDurationSec(asset->animLib, initialClip);
    if (durationSec > 0.0f && phaseFraction > 0.0f) {
        R3D_SetAnimationTime(&created, initialClip, phaseFraction * durationSec);
    }

    R3D_ComputeAnimationPose(&created);
    R3D_UploadAnimationPose(&created);

    outPlayer = created;
    return true;
}

void unloadPlayerSlot(R3D_AnimationPlayer& player, bool& validFlag) {
    if (validFlag || R3D_IsAnimationPlayerValid(player) ||
        player.states != nullptr || player.localPose != nullptr ||
        player.modelPose != nullptr || player.skinBuffer != nullptr) {
        R3D_UnloadAnimationPlayer(player);
    }
    player = R3D_AnimationPlayer{};
    validFlag = false;
}

} // namespace

PropAnimator::~PropAnimator() {
    shutdown();
}

bool PropAnimator::init(const ModelLoader& loader) {
    shutdown();

    // 1. Lighthouse tower ("beacon_sweep", looping)
    if (const LoadedModelAsset* lhAsset = loader.findById("lighthouse_tower"); isRiggedAsset(lhAsset)) {
        lighthouseClipSweep_ = resolveClip(loader, lhAsset, "beacon_sweep", 0);
        if (lighthouseClipSweep_ >= 0 &&
            createConfiguredPlayer(lhAsset, lighthouseClipSweep_, true, 1.0f, 0.0f, lighthousePlayer_.player)) {
            lighthousePlayer_.valid = true;
            lighthousePlayer_.activeClip = lighthouseClipSweep_;
            lighthousePlayer_.currentSpeed = 1.0f;
        }
    }

    // 2. Coastal palm ("breeze_sway", 2 out-of-phase instancing buckets)
    if (const LoadedModelAsset* palmAsset = loader.findById("coastal_palm"); isRiggedAsset(palmAsset)) {
        palmClipSway_ = resolveClip(loader, palmAsset, "breeze_sway", 0);
        if (palmClipSway_ >= 0) {
            if (createConfiguredPlayer(palmAsset, palmClipSway_, true, 1.0f, 0.0f, palmCalmPlayer_.player)) {
                palmCalmPlayer_.valid = true;
                palmCalmPlayer_.activeClip = palmClipSway_;
                palmCalmPlayer_.currentSpeed = 1.0f;
            }
            if (createConfiguredPlayer(palmAsset, palmClipSway_, true, 1.15f, 0.37f, palmGustPlayer_.player)) {
                palmGustPlayer_.valid = true;
                palmGustPlayer_.activeClip = palmClipSway_;
                palmGustPlayer_.currentSpeed = 1.15f;
            }
        }
    }

    // 3. Race gate ("gate_idle_wind" + burst "gate_cleared")
    if (const LoadedModelAsset* gateAsset = loader.findById("race_gate"); isRiggedAsset(gateAsset)) {
        gateClipIdle_ = resolveClip(loader, gateAsset, "gate_idle_wind", 0);
        gateClipCleared_ = resolveClip(loader, gateAsset, "gate_cleared", gateClipIdle_);
        if (gateClipIdle_ >= 0 &&
            createConfiguredPlayer(gateAsset, gateClipIdle_, true, 1.0f, 0.0f, gateIdlePlayer_.player)) {
            gateIdlePlayer_.valid = true;
            gateIdlePlayer_.activeClip = gateClipIdle_;
            gateIdlePlayer_.currentSpeed = 1.0f;
        }
        if (gateClipCleared_ >= 0) {
            const float dur = getLibClipDurationSec(gateAsset->animLib, gateClipCleared_);
            gateClearedDurationSec_ = (dur > 0.05f) ? dur : 0.6f;
            if (createConfiguredPlayer(gateAsset, gateClipCleared_, false, 1.0f, 0.0f, gateBurstPlayer_.player)) {
                R3D_PauseAnimation(&gateBurstPlayer_.player);
                gateBurstPlayer_.valid = true;
                gateBurstPlayer_.activeClip = gateClipCleared_;
                gateBurstPlayer_.currentSpeed = 1.0f;
            }
        }
    }

    // 4. RF relay dish pool ("relay_scan", "relay_lock", "relay_hacked")
    if (const LoadedModelAsset* relayAsset = loader.findById("rf_relay_dish"); isRiggedAsset(relayAsset)) {
        relayClipScan_ = resolveClip(loader, relayAsset, "relay_scan", 0);
        relayClipLock_ = resolveClip(loader, relayAsset, "relay_lock", relayClipScan_);
        relayClipHacked_ = resolveClip(loader, relayAsset, "relay_hacked", relayClipScan_);

        if (relayClipScan_ >= 0) {
            for (int i = 0; i < kMaxRelayPlayers; ++i) {
                EncounterPlayerSlot& slot = relayPlayers_[static_cast<size_t>(i)];
                const float phase = static_cast<float>(i) * 0.23f;
                if (createConfiguredPlayer(relayAsset, relayClipScan_, true, 1.0f, phase, slot.player)) {
                    slot.valid = true;
                    slot.encounterId = -1;
                    slot.activeClip = relayClipScan_;
                    slot.currentSpeed = 1.0f;
                }
            }
        }
    }

    // 5. Trawler boat pool ("sea_cruise", "alert_evade")
    if (const LoadedModelAsset* boatAsset = loader.findById("trawler_boat"); isRiggedAsset(boatAsset)) {
        boatClipCruise_ = resolveClip(loader, boatAsset, "sea_cruise", 0);
        boatClipEvade_ = resolveClip(loader, boatAsset, "alert_evade", boatClipCruise_);

        if (boatClipCruise_ >= 0) {
            constexpr std::array<float, kMaxBoatPlayers> kBoatPhases = { 0.0f, 0.43f, 0.17f };
            for (int i = 0; i < kMaxBoatPlayers; ++i) {
                EncounterPlayerSlot& slot = boatPlayers_[static_cast<size_t>(i)];
                const bool defaultEvadeSlot = (i == kMaxBoatPlayers - 1) && (boatClipEvade_ >= 0);
                const int initialClip = defaultEvadeSlot ? boatClipEvade_ : boatClipCruise_;
                if (createConfiguredPlayer(boatAsset, initialClip, true, 1.0f, kBoatPhases[static_cast<size_t>(i)], slot.player)) {
                    slot.valid = true;
                    slot.encounterId = -1;
                    slot.activeClip = initialClip;
                    slot.currentSpeed = 1.0f;
                }
            }
        }
    }

    initialized_ = true;
    return true;
}

void PropAnimator::shutdown() {
    unloadPlayerSlot(lighthousePlayer_.player, lighthousePlayer_.valid);
    lighthousePlayer_.activeClip = -1;
    lighthousePlayer_.currentSpeed = 1.0f;
    lighthouseClipSweep_ = -1;

    unloadPlayerSlot(palmCalmPlayer_.player, palmCalmPlayer_.valid);
    palmCalmPlayer_.activeClip = -1;
    palmCalmPlayer_.currentSpeed = 1.0f;
    unloadPlayerSlot(palmGustPlayer_.player, palmGustPlayer_.valid);
    palmGustPlayer_.activeClip = -1;
    palmGustPlayer_.currentSpeed = 1.0f;
    palmClipSway_ = -1;

    unloadPlayerSlot(gateIdlePlayer_.player, gateIdlePlayer_.valid);
    gateIdlePlayer_.activeClip = -1;
    gateIdlePlayer_.currentSpeed = 1.0f;
    unloadPlayerSlot(gateBurstPlayer_.player, gateBurstPlayer_.valid);
    gateBurstPlayer_.activeClip = -1;
    gateBurstPlayer_.currentSpeed = 1.0f;
    gateClipIdle_ = -1;
    gateClipCleared_ = -1;
    gateClearedDurationSec_ = 0.6f;
    gateBurstTimer_ = 0.0f;

    for (EncounterPlayerSlot& slot : relayPlayers_) {
        unloadPlayerSlot(slot.player, slot.valid);
        slot.encounterId = -1;
        slot.activeClip = -1;
        slot.currentSpeed = 1.0f;
        slot.completed = false;
        slot.activelyEngaged = false;
        slot.lastSeenFrame = 0;
    }
    relayClipScan_ = -1;
    relayClipLock_ = -1;
    relayClipHacked_ = -1;

    for (EncounterPlayerSlot& slot : boatPlayers_) {
        unloadPlayerSlot(slot.player, slot.valid);
        slot.encounterId = -1;
        slot.activeClip = -1;
        slot.currentSpeed = 1.0f;
        slot.completed = false;
        slot.activelyEngaged = false;
        slot.lastSeenFrame = 0;
    }
    boatClipCruise_ = -1;
    boatClipEvade_ = -1;

    frameCounter_ = 0;
    initialized_ = false;
}

void PropAnimator::update(float dt,
                          float windSpeedMps,
                          SkyTheme skyTheme,
                          bool cargoNearLighthouse,
                          const std::vector<WorldEncounter>& encounters,
                          const ModelLoader& loader) {
    if (!initialized_) {
        return;
    }

    const float safeDt = (std::isfinite(dt) && dt > 0.0f) ? dt : 0.0f;
    const float safeWind = (std::isfinite(windSpeedMps) && windSpeedMps > 0.0f) ? windSpeedMps : 0.0f;
    ++frameCounter_;

    updateLighthouse(safeDt, skyTheme, cargoNearLighthouse, loader);
    updatePalms(safeDt, safeWind, loader);
    updateRaceGates(safeDt, safeWind, loader);
    updateRelayPool(safeDt, encounters, loader);
    updateBoatPool(safeDt, safeWind, encounters, loader);
}

void PropAnimator::updateLighthouse(float dt,
                                    SkyTheme skyTheme,
                                    bool cargoNearLighthouse,
                                    const ModelLoader& loader) {
    if (!lighthousePlayer_.valid || lighthouseClipSweep_ < 0) {
        return;
    }
    const LoadedModelAsset* asset = loader.findById("lighthouse_tower");
    if (!isSameAssetBacking(asset, lighthousePlayer_.player)) {
        return;
    }

    float targetSpeed = 1.0f;
    if (cargoNearLighthouse) {
        targetSpeed = 2.0f;
    } else if (skyTheme == SkyTheme::OUTDOOR_GOLDEN) {
        targetSpeed = 1.35f;
    }

    lighthousePlayer_.currentSpeed = smoothTowards(lighthousePlayer_.currentSpeed, targetSpeed, dt);
    R3D_SetAnimationSpeed(&lighthousePlayer_.player, lighthouseClipSweep_, lighthousePlayer_.currentSpeed);
    R3D_UpdateAnimationPlayer(&lighthousePlayer_.player, dt);
}

void PropAnimator::updatePalms(float dt, float safeWindMps, const ModelLoader& loader) {
    if ((!palmCalmPlayer_.valid && !palmGustPlayer_.valid) || palmClipSway_ < 0) {
        return;
    }
    const LoadedModelAsset* asset = loader.findById("coastal_palm");
    if (!isRiggedAsset(asset)) {
        return;
    }

    const float targetCalmSpeed = std::clamp(0.75f + safeWindMps * 0.11f, 0.75f, 2.4f);
    const float targetGustSpeed = std::clamp(0.90f + safeWindMps * 0.135f, 0.75f, 2.4f);

    if (palmCalmPlayer_.valid && isSameAssetBacking(asset, palmCalmPlayer_.player)) {
        palmCalmPlayer_.currentSpeed = std::clamp(
            smoothTowards(palmCalmPlayer_.currentSpeed, targetCalmSpeed, dt), 0.75f, 2.4f);
        R3D_SetAnimationSpeed(&palmCalmPlayer_.player, palmClipSway_, palmCalmPlayer_.currentSpeed);
        R3D_UpdateAnimationPlayer(&palmCalmPlayer_.player, dt);
    }

    if (palmGustPlayer_.valid && isSameAssetBacking(asset, palmGustPlayer_.player)) {
        palmGustPlayer_.currentSpeed = std::clamp(
            smoothTowards(palmGustPlayer_.currentSpeed, targetGustSpeed, dt), 0.75f, 2.4f);
        R3D_SetAnimationSpeed(&palmGustPlayer_.player, palmClipSway_, palmGustPlayer_.currentSpeed);
        R3D_UpdateAnimationPlayer(&palmGustPlayer_.player, dt);
    }
}

void PropAnimator::updateRaceGates(float dt, float safeWindMps, const ModelLoader& loader) {
    if (!gateIdlePlayer_.valid && !gateBurstPlayer_.valid) {
        return;
    }
    const LoadedModelAsset* asset = loader.findById("race_gate");
    if (!isRiggedAsset(asset)) {
        return;
    }

    if (gateIdlePlayer_.valid && gateClipIdle_ >= 0 && isSameAssetBacking(asset, gateIdlePlayer_.player)) {
        const float targetSpeed = std::clamp(0.85f + safeWindMps * 0.11f, 0.75f, 2.2f);
        gateIdlePlayer_.currentSpeed = smoothTowards(gateIdlePlayer_.currentSpeed, targetSpeed, dt);
        R3D_SetAnimationSpeed(&gateIdlePlayer_.player, gateClipIdle_, gateIdlePlayer_.currentSpeed);
        R3D_UpdateAnimationPlayer(&gateIdlePlayer_.player, dt);
    }

    if (gateBurstTimer_ > 0.0f) {
        gateBurstTimer_ = std::max(0.0f, gateBurstTimer_ - dt);
        if (gateBurstPlayer_.valid && gateClipCleared_ >= 0 && isSameAssetBacking(asset, gateBurstPlayer_.player)) {
            R3D_UpdateAnimationPlayer(&gateBurstPlayer_.player, dt);
        }
    }
}

void PropAnimator::updateRelayPool(float dt,
                                   const std::vector<WorldEncounter>& encounters,
                                   const ModelLoader& loader) {
    const LoadedModelAsset* asset = loader.findById("rf_relay_dish");
    if (!isRiggedAsset(asset) || relayClipScan_ < 0) {
        return;
    }

    auto findEncounterById = [&](int id) -> const WorldEncounter* {
        if (id < 0) {
            return nullptr;
        }
        for (const WorldEncounter& enc : encounters) {
            if (enc.kind == EncounterKind::RF_RELAY_HACK && enc.id == id) {
                return &enc;
            }
        }
        return nullptr;
    };

    // 1. Release slots whose encounters have been evicted
    for (EncounterPlayerSlot& slot : relayPlayers_) {
        if (slot.encounterId >= 0 && findEncounterById(slot.encounterId) == nullptr) {
            slot.encounterId = -1;
            slot.completed = false;
            slot.activelyEngaged = false;
        }
    }

    // 2. Bind active / relevant RF relay encounters into the fixed-size pool
    for (const WorldEncounter& enc : encounters) {
        if (enc.kind != EncounterKind::RF_RELAY_HACK || enc.id < 0) {
            continue;
        }

        EncounterPlayerSlot* existing = nullptr;
        EncounterPlayerSlot* freeSlot = nullptr;
        for (EncounterPlayerSlot& slot : relayPlayers_) {
            if (!slot.valid) {
                continue;
            }
            if (slot.encounterId == enc.id) {
                existing = &slot;
                break;
            }
            if (slot.encounterId < 0 && freeSlot == nullptr) {
                freeSlot = &slot;
            }
        }

        if (existing != nullptr) {
            existing->lastSeenFrame = frameCounter_;
            continue;
        }

        EncounterPlayerSlot* chosen = freeSlot;
        if (chosen == nullptr && enc.active && !enc.completed) {
            // Evict a completed or idle LRU slot when an active relay needs animation
            uint64_t oldestFrame = std::numeric_limits<uint64_t>::max();
            for (EncounterPlayerSlot& slot : relayPlayers_) {
                if (!slot.valid) {
                    continue;
                }
                const bool preferEvict = slot.completed || (!slot.activelyEngaged && enc.progress > 0.0f);
                if (preferEvict && slot.lastSeenFrame < oldestFrame) {
                    oldestFrame = slot.lastSeenFrame;
                    chosen = &slot;
                }
            }
            if (chosen == nullptr) {
                for (EncounterPlayerSlot& slot : relayPlayers_) {
                    if (slot.valid && !slot.activelyEngaged && slot.lastSeenFrame < oldestFrame) {
                        oldestFrame = slot.lastSeenFrame;
                        chosen = &slot;
                    }
                }
            }
        }

        if (chosen != nullptr) {
            chosen->encounterId = enc.id;
            chosen->activeClip = -1; // Force clean initialization of the target clip
            chosen->currentSpeed = 1.0f;
            chosen->lastSeenFrame = frameCounter_;
        }
    }

    // 3. Advance clip state, speed, and pose for assigned relay slots
    bool anyAssigned = false;
    for (EncounterPlayerSlot& slot : relayPlayers_) {
        if (!slot.valid || slot.encounterId < 0 || !isSameAssetBacking(asset, slot.player)) {
            continue;
        }
        const WorldEncounter* enc = findEncounterById(slot.encounterId);
        if (!enc) {
            continue;
        }
        anyAssigned = true;

        const float prog = std::clamp(enc->progress, 0.0f, 1.0f);
        const bool isHacked = enc->completed || prog >= 1.0f;
        const bool isLocking = !isHacked && (prog > 0.0f);

        slot.completed = isHacked;
        slot.activelyEngaged = isLocking;

        int targetClip = relayClipScan_;
        bool shouldLoop = true;
        float targetSpeed = 1.0f;

        if (isHacked) {
            targetClip = (relayClipHacked_ >= 0) ? relayClipHacked_ : relayClipScan_;
            shouldLoop = true;
            targetSpeed = 1.0f;
        } else if (isLocking) {
            targetClip = (relayClipLock_ >= 0) ? relayClipLock_ : relayClipScan_;
            shouldLoop = false;
            targetSpeed = 1.0f + 1.4f * prog;
        }

        if (slot.activeClip != targetClip) {
            R3D_SetAnimationLoop(&slot.player, targetClip, shouldLoop);
            R3D_SetAnimationTime(&slot.player, targetClip, 0.0f);
            R3D_PlayAnimation(&slot.player, targetClip);
            slot.activeClip = targetClip;
            slot.currentSpeed = targetSpeed;
        } else {
            slot.currentSpeed = smoothTowards(slot.currentSpeed, targetSpeed, dt, 10.0f);
        }

        R3D_SetAnimationSpeed(&slot.player, targetClip, slot.currentSpeed);
        R3D_UpdateAnimationPlayer(&slot.player, dt);
    }

    // Keep slot 0 scanning smoothly when no relay encounters are currently active
    if (!anyAssigned && relayPlayers_[0].valid && isSameAssetBacking(asset, relayPlayers_[0].player)) {
        EncounterPlayerSlot& fallbackSlot = relayPlayers_[0];
        if (fallbackSlot.activeClip != relayClipScan_) {
            R3D_SetAnimationLoop(&fallbackSlot.player, relayClipScan_, true);
            R3D_SetAnimationTime(&fallbackSlot.player, relayClipScan_, 0.0f);
            R3D_PlayAnimation(&fallbackSlot.player, relayClipScan_);
            fallbackSlot.activeClip = relayClipScan_;
        }
        fallbackSlot.currentSpeed = smoothTowards(fallbackSlot.currentSpeed, 1.0f, dt, 10.0f);
        R3D_SetAnimationSpeed(&fallbackSlot.player, relayClipScan_, fallbackSlot.currentSpeed);
        R3D_UpdateAnimationPlayer(&fallbackSlot.player, dt);
    }
}

void PropAnimator::updateBoatPool(float dt,
                                  float safeWindMps,
                                  const std::vector<WorldEncounter>& encounters,
                                  const ModelLoader& loader) {
    const LoadedModelAsset* asset = loader.findById("trawler_boat");
    if (!isRiggedAsset(asset) || boatClipCruise_ < 0) {
        return;
    }

    auto findReconById = [&](int id) -> const WorldEncounter* {
        if (id < 0) {
            return nullptr;
        }
        for (const WorldEncounter& enc : encounters) {
            if (enc.kind == EncounterKind::RECON_SCAN && enc.id == id) {
                return &enc;
            }
        }
        return nullptr;
    };

    // 1. Release boat encounter bindings that are gone
    for (EncounterPlayerSlot& slot : boatPlayers_) {
        if (slot.encounterId >= 0 && findReconById(slot.encounterId) == nullptr) {
            slot.encounterId = -1;
            slot.completed = false;
            slot.activelyEngaged = false;
        }
    }

    // 2. Bind relevant RECON_SCAN encounters (prioritizing active scans & sea-level trawlers)
    std::vector<const WorldEncounter*> reconList;
    reconList.reserve(encounters.size());
    for (const WorldEncounter& enc : encounters) {
        if (enc.kind == EncounterKind::RECON_SCAN && enc.id >= 0) {
            reconList.push_back(&enc);
        }
    }
    std::stable_sort(reconList.begin(), reconList.end(), [](const WorldEncounter* a, const WorldEncounter* b) {
        const bool aEngaged = a->active && !a->completed && a->progress > 0.0f;
        const bool bEngaged = b->active && !b->completed && b->progress > 0.0f;
        if (aEngaged != bEngaged) {
            return aEngaged > bEngaged;
        }
        const bool aSea = a->position.y <= 7.5f;
        const bool bSea = b->position.y <= 7.5f;
        if (aSea != bSea) {
            return aSea > bSea;
        }
        return (a->active && !a->completed) > (b->active && !b->completed);
    });

    for (const WorldEncounter* enc : reconList) {
        EncounterPlayerSlot* existing = nullptr;
        EncounterPlayerSlot* freeSlot = nullptr;
        for (size_t i = 0; i < boatPlayers_.size(); ++i) {
            EncounterPlayerSlot& slot = boatPlayers_[i];
            if (!slot.valid) {
                continue;
            }
            if (slot.encounterId == enc->id) {
                existing = &slot;
                break;
            }
            if (slot.encounterId < 0) {
                // Keep the final slot free as the alert_evade template unless needed
                if (freeSlot == nullptr || freeSlot == &boatPlayers_.back()) {
                    freeSlot = &slot;
                }
            }
        }

        if (existing != nullptr) {
            existing->lastSeenFrame = frameCounter_;
            continue;
        }

        EncounterPlayerSlot* chosen = freeSlot;
        if (chosen == nullptr && enc->active && !enc->completed && enc->progress > 0.0f) {
            uint64_t oldestFrame = std::numeric_limits<uint64_t>::max();
            for (EncounterPlayerSlot& slot : boatPlayers_) {
                if (slot.valid && !slot.activelyEngaged && slot.lastSeenFrame < oldestFrame) {
                    oldestFrame = slot.lastSeenFrame;
                    chosen = &slot;
                }
            }
        }

        if (chosen != nullptr) {
            chosen->encounterId = enc->id;
            chosen->lastSeenFrame = frameCounter_;
        }
    }

    // 3. Advance all boat pool slots (so seed-keyed sea props always animate smoothly)
    const float cruiseWindSpeed = std::clamp(0.85f + safeWindMps * 0.06f, 0.85f, 1.45f);
    const float evadeBaseSpeed = std::clamp(1.0f + safeWindMps * 0.05f, 1.0f, 1.45f);

    for (size_t i = 0; i < boatPlayers_.size(); ++i) {
        EncounterPlayerSlot& slot = boatPlayers_[i];
        if (!slot.valid || !isSameAssetBacking(asset, slot.player)) {
            continue;
        }

        int targetClip = boatClipCruise_;
        float targetSpeed = cruiseWindSpeed;

        if (slot.encounterId >= 0) {
            const WorldEncounter* enc = findReconById(slot.encounterId);
            if (enc) {
                const float prog = std::clamp(enc->progress, 0.0f, 1.0f);
                const bool evade = enc->active && !enc->completed && prog > 0.0f;
                slot.completed = enc->completed;
                slot.activelyEngaged = evade;
                if (evade && boatClipEvade_ >= 0) {
                    targetClip = boatClipEvade_;
                    targetSpeed = evadeBaseSpeed + 0.35f * prog;
                }
            }
        } else {
            slot.completed = false;
            slot.activelyEngaged = false;
            if (i == boatPlayers_.size() - 1 && boatClipEvade_ >= 0) {
                targetClip = boatClipEvade_;
                targetSpeed = evadeBaseSpeed;
            }
        }

        if (slot.activeClip != targetClip) {
            float phaseFrac = 0.0f;
            if (slot.activeClip >= 0) {
                const float prevDur = getLibClipDurationSec(slot.player.animLib, slot.activeClip);
                if (prevDur > 0.0f) {
                    phaseFrac = std::clamp(R3D_GetAnimationTime(slot.player, slot.activeClip) / prevDur, 0.0f, 1.0f);
                }
            }
            R3D_SetAnimationLoop(&slot.player, targetClip, true);
            R3D_PlayAnimation(&slot.player, targetClip);
            const float newDur = getLibClipDurationSec(slot.player.animLib, targetClip);
            if (newDur > 0.0f) {
                R3D_SetAnimationTime(&slot.player, targetClip, phaseFrac * newDur);
            }
            slot.activeClip = targetClip;
        }

        slot.currentSpeed = smoothTowards(slot.currentSpeed, targetSpeed, dt);
        R3D_SetAnimationSpeed(&slot.player, targetClip, slot.currentSpeed);
        R3D_UpdateAnimationPlayer(&slot.player, dt);
    }
}

void PropAnimator::triggerGateCleared() {
    if (!initialized_) {
        return;
    }
    gateBurstTimer_ = std::max(0.75f, gateClearedDurationSec_);
    if (gateBurstPlayer_.valid && gateClipCleared_ >= 0) {
        R3D_SetAnimationLoop(&gateBurstPlayer_.player, gateClipCleared_, false);
        R3D_SetAnimationTime(&gateBurstPlayer_.player, gateClipCleared_, 0.0f);
        R3D_SetAnimationSpeed(&gateBurstPlayer_.player, gateClipCleared_, 1.0f);
        R3D_PlayAnimation(&gateBurstPlayer_.player, gateClipCleared_);
        R3D_ComputeAnimationPose(&gateBurstPlayer_.player);
    }
}

R3D_AnimationPlayer* PropAnimator::getPropPlayer(const std::string& modelId,
                                                 int variantKey,
                                                 bool preferGustOrAlert) const {
    if (!initialized_ || modelId.empty()) {
        return nullptr;
    }

    const std::string id = toLowerAscii(modelId);
    const unsigned int key = static_cast<unsigned int>(variantKey);

    if (id == "lighthouse_tower") {
        return lighthousePlayer_.valid ? &lighthousePlayer_.player : nullptr;
    }

    if (id == "coastal_palm") {
        if (!palmCalmPlayer_.valid && !palmGustPlayer_.valid) {
            return nullptr;
        }
        const bool wantGust = preferGustOrAlert || ((key & 1u) != 0u);
        if (wantGust) {
            return palmGustPlayer_.valid ? &palmGustPlayer_.player : &palmCalmPlayer_.player;
        }
        return palmCalmPlayer_.valid ? &palmCalmPlayer_.player : &palmGustPlayer_.player;
    }

    if (id == "race_gate") {
        if (preferGustOrAlert && gateBurstTimer_ > 0.0f && gateBurstPlayer_.valid) {
            return &gateBurstPlayer_.player;
        }
        if (gateIdlePlayer_.valid) {
            return &gateIdlePlayer_.player;
        }
        return gateBurstPlayer_.valid ? &gateBurstPlayer_.player : nullptr;
    }

    if (id == "rf_relay_dish") {
        std::array<int, kMaxRelayPlayers> allValid{};
        int allCount = 0;
        std::array<int, kMaxRelayPlayers> alertValid{};
        int alertCount = 0;

        for (int i = 0; i < kMaxRelayPlayers; ++i) {
            const EncounterPlayerSlot& slot = relayPlayers_[static_cast<size_t>(i)];
            if (!slot.valid) {
                continue;
            }
            allValid[static_cast<size_t>(allCount++)] = i;
            if (slot.activeClip == relayClipLock_ || slot.activeClip == relayClipHacked_) {
                alertValid[static_cast<size_t>(alertCount++)] = i;
            }
        }
        if (allCount == 0) {
            return nullptr;
        }
        if (preferGustOrAlert && alertCount > 0) {
            const int idx = alertValid[key % static_cast<unsigned int>(alertCount)];
            return &relayPlayers_[static_cast<size_t>(idx)].player;
        }
        const int idx = allValid[key % static_cast<unsigned int>(allCount)];
        return &relayPlayers_[static_cast<size_t>(idx)].player;
    }

    if (id == "trawler_boat") {
        std::array<int, kMaxBoatPlayers> allValid{};
        int allCount = 0;
        std::array<int, kMaxBoatPlayers> preferredValid{};
        int preferredCount = 0;

        const int desiredClip = preferGustOrAlert ? boatClipEvade_ : boatClipCruise_;
        for (int i = 0; i < kMaxBoatPlayers; ++i) {
            const EncounterPlayerSlot& slot = boatPlayers_[static_cast<size_t>(i)];
            if (!slot.valid) {
                continue;
            }
            allValid[static_cast<size_t>(allCount++)] = i;
            if (slot.activeClip == desiredClip) {
                preferredValid[static_cast<size_t>(preferredCount++)] = i;
            }
        }
        if (allCount == 0) {
            return nullptr;
        }
        if (preferredCount > 0) {
            const int idx = preferredValid[key % static_cast<unsigned int>(preferredCount)];
            return &boatPlayers_[static_cast<size_t>(idx)].player;
        }
        const int idx = allValid[key % static_cast<unsigned int>(allCount)];
        return &boatPlayers_[static_cast<size_t>(idx)].player;
    }

    return nullptr;
}

R3D_AnimationPlayer* PropAnimator::getEncounterPlayer(int encounterId,
                                                      const std::string& modelId) const {
    if (!initialized_ || encounterId < 0 || modelId.empty()) {
        return nullptr;
    }

    const std::string id = toLowerAscii(modelId);

    if (id == "rf_relay_dish") {
        for (const EncounterPlayerSlot& slot : relayPlayers_) {
            if (slot.valid && slot.encounterId == encounterId) {
                return &slot.player;
            }
        }
        return nullptr;
    }

    if (id == "trawler_boat") {
        for (const EncounterPlayerSlot& slot : boatPlayers_) {
            if (slot.valid && slot.encounterId == encounterId) {
                return &slot.player;
            }
        }
        return nullptr;
    }

    if (id == "race_gate") {
        if (gateBurstTimer_ > 0.0f && gateBurstPlayer_.valid) {
            return &gateBurstPlayer_.player;
        }
        if (gateIdlePlayer_.valid) {
            return &gateIdlePlayer_.player;
        }
        return gateBurstPlayer_.valid ? &gateBurstPlayer_.player : nullptr;
    }

    return nullptr;
}

bool PropAnimator::isReady() const {
    return initialized_;
}

int PropAnimator::getActivePlayerCount() const {
    if (!initialized_) {
        return 0;
    }

    int count = 0;
    if (lighthousePlayer_.valid) ++count;
    if (palmCalmPlayer_.valid) ++count;
    if (palmGustPlayer_.valid) ++count;
    if (gateIdlePlayer_.valid) ++count;
    if (gateBurstPlayer_.valid) ++count;
    for (const EncounterPlayerSlot& slot : relayPlayers_) {
        if (slot.valid) ++count;
    }
    for (const EncounterPlayerSlot& slot : boatPlayers_) {
        if (slot.valid) ++count;
    }
    return count;
}

} // namespace quad

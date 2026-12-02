#include "engine/audio_engine.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace quad {
namespace {

constexpr float kTwoPi = 6.28318530717958647692f;

int16_t floatToPcm16(float sample)
{
    const float clamped = std::clamp(sample, -1.0f, 1.0f);
    return static_cast<int16_t>(clamped * 32767.0f);
}

// Fast deterministic hash-based white noise in [-1, 1]
float pseudoNoise(uint32_t idx)
{
    uint32_t x = idx * 747796405u + 2891336453u;
    x = ((x >> ((x >> 28u) + 4u)) ^ x) * 277803737u;
    x = (x >> 22u) ^ x;
    return (static_cast<float>(x) / 2147483647.5f) - 1.0f;
}

} // namespace

AudioEngine::~AudioEngine()
{
    shutdown();
}

Sound AudioEngine::synthesizeSoundFromPcm(const std::vector<int16_t>& samples) const
{
    if (samples.empty()) {
        return Sound{};
    }

    Wave wave{};
    wave.frameCount = static_cast<unsigned int>(samples.size());
    wave.sampleRate = kSampleRate;
    wave.sampleSize = 16;
    wave.channels = 1;
    wave.data = MemAlloc(static_cast<unsigned int>(samples.size() * sizeof(int16_t)));
    if (!wave.data) {
        return Sound{};
    }

    std::memcpy(wave.data, samples.data(), samples.size() * sizeof(int16_t));
    Sound sound = LoadSoundFromWave(wave);
    UnloadWave(wave);
    return sound;
}

Sound AudioEngine::buildRotorHumSound() const
{
    // 4.0s buffer with exact integer-cycle harmonics for seamless loop boundary
    constexpr float kDurationSec = 4.0f;
    const int frames = static_cast<int>(kSampleRate * kDurationSec);
    std::vector<int16_t> pcm(static_cast<size_t>(frames));

    constexpr float f0 = 96.0f;
    float lpNoise = 0.0f;

    for (int i = 0; i < frames; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float mod = 1.0f + 0.08f * std::sin(kTwoPi * 7.0f * t);

        float tone = 0.0f;
        tone += 0.42f * std::sin(kTwoPi * f0 * t);
        tone += 0.28f * std::sin(kTwoPi * (f0 * 2.0f) * t);
        tone += 0.16f * std::sin(kTwoPi * (f0 * 3.0f) * t);
        tone += 0.09f * std::sin(kTwoPi * (f0 * 4.0f) * t);
        tone += 0.04f * std::sin(kTwoPi * (f0 * 6.0f) * t);

        const float white = pseudoNoise(static_cast<uint32_t>(i));
        lpNoise += (white - lpNoise) * 0.06f;
        const float edgeFade = std::min({ 1.0f, t / 0.04f, (kDurationSec - t) / 0.04f });

        const float mixed = (tone * mod * 0.62f + lpNoise * 0.16f * edgeFade);
        pcm[static_cast<size_t>(i)] = floatToPcm16(mixed);
    }

    return synthesizeSoundFromPcm(pcm);
}

Sound AudioEngine::buildSkimWhooshSound() const
{
    // 2.0s aerodynamic ground-effect rushing wind loop
    constexpr float kDurationSec = 2.0f;
    const int frames = static_cast<int>(kSampleRate * kDurationSec);
    std::vector<int16_t> pcm(static_cast<size_t>(frames));

    float lp1 = 0.0f;
    float lp2 = 0.0f;

    for (int i = 0; i < frames; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float white = pseudoNoise(static_cast<uint32_t>(i) + 42421u);
        lp1 += (white - lp1) * 0.16f;
        lp2 += (lp1 - lp2) * 0.05f;
        const float bandAir = lp1 - lp2 * 0.65f;
        const float swell = 0.85f + 0.15f * std::sin(kTwoPi * 3.0f * t);
        const float edgeFade = std::min({ 1.0f, t / 0.05f, (kDurationSec - t) / 0.05f });

        pcm[static_cast<size_t>(i)] = floatToPcm16(bandAir * swell * edgeFade * 0.95f);
    }

    return synthesizeSoundFromPcm(pcm);
}

Sound AudioEngine::buildGateChimeSound() const
{
    constexpr float kDurationSec = 0.46f;
    const int frames = static_cast<int>(kSampleRate * kDurationSec);
    std::vector<int16_t> pcm(static_cast<size_t>(frames));

    for (int i = 0; i < frames; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float attack = std::min(1.0f, t / 0.006f);
        const float tail = std::exp(-7.5f * t);

        const float note1 = std::sin(kTwoPi * 659.25f * t) * std::exp(-12.0f * t);
        const float t2 = std::max(0.0f, t - 0.065f);
        const float note2Env = (t >= 0.065f) ? std::min(1.0f, t2 / 0.005f) * std::exp(-8.5f * t2) : 0.0f;
        const float note2 = (0.75f * std::sin(kTwoPi * 987.77f * t2) +
                             0.25f * std::sin(kTwoPi * 1975.53f * t2)) * note2Env;

        const float sample = attack * (0.50f * note1 * tail + 0.68f * note2);
        pcm[static_cast<size_t>(i)] = floatToPcm16(sample);
    }

    return synthesizeSoundFromPcm(pcm);
}

Sound AudioEngine::buildOrbPickupSound() const
{
    constexpr float kDurationSec = 0.36f;
    const int frames = static_cast<int>(kSampleRate * kDurationSec);
    std::vector<int16_t> pcm(static_cast<size_t>(frames));

    for (int i = 0; i < frames; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float env = std::min(1.0f, t / 0.005f) * std::exp(-10.5f * t);
        const float shimmer = 0.85f + 0.15f * std::sin(kTwoPi * 18.0f * t);

        const float s1 = std::sin(kTwoPi * 880.0f * t);
        const float s2 = 0.55f * std::sin(kTwoPi * 1318.5f * t);
        const float s3 = 0.30f * std::sin(kTwoPi * 1760.0f * t);

        const float sample = env * shimmer * 0.48f * (s1 + s2 + s3);
        pcm[static_cast<size_t>(i)] = floatToPcm16(sample);
    }

    return synthesizeSoundFromPcm(pcm);
}

Sound AudioEngine::buildBatteryPickupSound() const
{
    constexpr float kDurationSec = 0.38f;
    const int frames = static_cast<int>(kSampleRate * kDurationSec);
    std::vector<int16_t> pcm(static_cast<size_t>(frames));

    float phase = 0.0f;
    for (int i = 0; i < frames; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float u = t / kDurationSec;
        const float env = std::min(1.0f, t / 0.008f) * std::min(1.0f, (kDurationSec - t) / 0.04f);

        const float freq = 340.0f + 680.0f * (u * u);
        phase += kTwoPi * freq / static_cast<float>(kSampleRate);

        const float wave = 0.65f * std::sin(phase) + 0.25f * std::sin(phase * 2.0f);
        pcm[static_cast<size_t>(i)] = floatToPcm16(env * 0.65f * wave);
    }

    return synthesizeSoundFromPcm(pcm);
}

Sound AudioEngine::buildCollisionCrunchSound() const
{
    constexpr float kDurationSec = 0.30f;
    const int frames = static_cast<int>(kSampleRate * kDurationSec);
    std::vector<int16_t> pcm(static_cast<size_t>(frames));

    float lpNoise = 0.0f;
    float thudPhase = 0.0f;

    for (int i = 0; i < frames; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float env = std::min(1.0f, t / 0.002f) * std::exp(-15.5f * t);

        const float thudFreq = 120.0f * std::exp(-14.0f * t) + 38.0f;
        thudPhase += kTwoPi * thudFreq / static_cast<float>(kSampleRate);
        const float thud = std::sin(thudPhase) * std::exp(-18.0f * t);

        const float white = pseudoNoise(static_cast<uint32_t>(i) + 91823u);
        lpNoise += (white - lpNoise) * 0.28f;
        const float crunch = (white * 0.45f + lpNoise * 0.55f);

        const float sample = env * (0.55f * thud + 0.60f * crunch);
        pcm[static_cast<size_t>(i)] = floatToPcm16(sample);
    }

    return synthesizeSoundFromPcm(pcm);
}

Sound AudioEngine::buildLowBatteryBeepSound() const
{
    constexpr float kDurationSec = 0.18f;
    const int frames = static_cast<int>(kSampleRate * kDurationSec);
    std::vector<int16_t> pcm(static_cast<size_t>(frames));

    for (int i = 0; i < frames; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        float env = 0.0f;
        if (t < 0.065f) {
            env = std::min({ 1.0f, t / 0.005f, (0.065f - t) / 0.008f });
        } else if (t >= 0.095f) {
            const float t2 = t - 0.095f;
            env = std::min({ 1.0f, t2 / 0.005f, (kDurationSec - t) / 0.010f });
        }

        const float tone = 0.78f * std::sin(kTwoPi * 1850.0f * t) + 0.18f * std::sin(kTwoPi * 3700.0f * t);
        pcm[static_cast<size_t>(i)] = floatToPcm16(env * 0.60f * tone);
    }

    return synthesizeSoundFromPcm(pcm);
}

Sound AudioEngine::buildMissionClearFanfareSound() const
{
    constexpr float kDurationSec = 1.45f;
    const int frames = static_cast<int>(kSampleRate * kDurationSec);
    std::vector<int16_t> pcm(static_cast<size_t>(frames));

    struct Note {
        float start;
        float freq;
        float decay;
        float amp;
    };

    const Note notes[4] = {
        { 0.00f,  523.25f, 4.5f, 0.34f },
        { 0.11f,  659.25f, 4.2f, 0.36f },
        { 0.22f,  783.99f, 3.8f, 0.38f },
        { 0.34f, 1046.50f, 2.2f, 0.48f },
    };

    for (int i = 0; i < frames; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        float sum = 0.0f;

        for (const Note& n : notes) {
            if (t >= n.start) {
                const float nt = t - n.start;
                const float env = std::min(1.0f, nt / 0.008f) * std::exp(-n.decay * nt);
                const float s = std::sin(kTwoPi * n.freq * nt)
                              + 0.35f * std::sin(kTwoPi * (n.freq * 2.0f) * nt) * std::exp(-4.0f * nt);
                sum += n.amp * env * s;
            }
        }

        const float endFade = std::min(1.0f, (kDurationSec - t) / 0.08f);
        pcm[static_cast<size_t>(i)] = floatToPcm16(sum * endFade * 0.72f);
    }

    return synthesizeSoundFromPcm(pcm);
}

Sound AudioEngine::buildSkimTickSound() const
{
    // Warm D4 base (293.66 Hz) acoustic bell chime for D-major pentatonic combo pitching
    constexpr float kDurationSec = 0.32f;
    const int frames = static_cast<int>(kSampleRate * kDurationSec);
    std::vector<int16_t> pcm(static_cast<size_t>(frames));

    constexpr float fBase = 293.6648f; // D4
    for (int i = 0; i < frames; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float env = std::min(1.0f, t / 0.004f) * std::exp(-11.0f * t);
        const float tone = 0.68f * std::sin(kTwoPi * fBase * t)
                         + 0.28f * std::sin(kTwoPi * (fBase * 2.0f) * t) * std::exp(-6.0f * t)
                         + 0.14f * std::sin(kTwoPi * (fBase * 3.0f) * t) * std::exp(-14.0f * t);
        pcm[static_cast<size_t>(i)] = floatToPcm16(env * tone * 0.68f);
    }

    return synthesizeSoundFromPcm(pcm);
}

Sound AudioEngine::buildOverdriveIgniteSound() const
{
    // Rich brassy harmonic swell (D3 + A3 + D4 + rising filter)
    constexpr float kDurationSec = 0.68f;
    const int frames = static_cast<int>(kSampleRate * kDurationSec);
    std::vector<int16_t> pcm(static_cast<size_t>(frames));

    for (int i = 0; i < frames; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float attack = std::min(1.0f, t / 0.055f);
        const float swell = std::sin(std::min(1.0f, t / 0.25f) * 1.5707963f);
        const float decay = std::exp(-2.8f * std::max(0.0f, t - 0.16f));
        const float endFade = std::min(1.0f, (kDurationSec - t) / 0.06f);
        const float env = attack * decay * endFade;

        float brass = 0.0f;
        const float freqs[3] = { 146.83f, 220.00f, 293.66f };
        for (float f : freqs) {
            for (int h = 1; h <= 5; ++h) {
                const float hAmp = (1.0f / static_cast<float>(h)) * (h <= 2 ? 1.0f : swell);
                brass += hAmp * std::sin(kTwoPi * f * static_cast<float>(h) * t);
            }
        }
        const float subPunch = std::sin(kTwoPi * 73.42f * t) * std::exp(-9.0f * t);
        pcm[static_cast<size_t>(i)] = floatToPcm16(env * (0.20f * brass + 0.32f * subPunch));
    }

    return synthesizeSoundFromPcm(pcm);
}

Sound AudioEngine::buildRelayTickSound() const
{
    // Crisp mechanical RF relay click + tiny carrier blip
    constexpr float kDurationSec = 0.075f;
    const int frames = static_cast<int>(kSampleRate * kDurationSec);
    std::vector<int16_t> pcm(static_cast<size_t>(frames));

    for (int i = 0; i < frames; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        const float clickEnv = std::exp(-180.0f * t);
        const float pingEnv = std::min(1.0f, t / 0.002f) * std::exp(-48.0f * t);
        const float noiseClick = pseudoNoise(static_cast<uint32_t>(i) + 7719u) * clickEnv;
        const float rfPing = std::sin(kTwoPi * 1480.0f * t) * pingEnv;
        pcm[static_cast<size_t>(i)] = floatToPcm16(0.45f * noiseClick + 0.55f * rfPing);
    }

    return synthesizeSoundFromPcm(pcm);
}

Sound AudioEngine::buildUpgradeInstallSound() const
{
    // Double metallic ratchet click + bright confirmation ping
    constexpr float kDurationSec = 0.44f;
    const int frames = static_cast<int>(kSampleRate * kDurationSec);
    std::vector<int16_t> pcm(static_cast<size_t>(frames));

    for (int i = 0; i < frames; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kSampleRate);
        float s = 0.0f;

        // Ratchet click 1 & 2
        if (t < 0.045f) {
            s += 0.48f * pseudoNoise(static_cast<uint32_t>(i) + 111u) * std::exp(-140.0f * t);
            s += 0.35f * std::sin(kTwoPi * 520.0f * t) * std::exp(-95.0f * t);
        }
        if (t >= 0.075f && t < 0.125f) {
            const float t1 = t - 0.075f;
            s += 0.50f * pseudoNoise(static_cast<uint32_t>(i) + 222u) * std::exp(-140.0f * t1);
            s += 0.38f * std::sin(kTwoPi * 660.0f * t1) * std::exp(-95.0f * t1);
        }

        // Confirmation titanium ping at t = 0.16s
        if (t >= 0.16f) {
            const float t2 = t - 0.16f;
            const float env = std::min(1.0f, t2 / 0.003f) * std::exp(-9.5f * t2);
            s += env * (0.55f * std::sin(kTwoPi * 1174.66f * t2) + 0.30f * std::sin(kTwoPi * 1760.00f * t2));
        }

        pcm[static_cast<size_t>(i)] = floatToPcm16(s);
    }

    return synthesizeSoundFromPcm(pcm);
}

bool AudioEngine::init()
{
    if (initialized_) {
        return ready_;
    }
    initialized_ = true;

    InitAudioDevice();
    if (!IsAudioDeviceReady()) {
        TraceLog(LOG_WARNING, "AudioEngine: InitAudioDevice failed; running muted/silent");
        ready_ = false;
        return false;
    }

    rotorHumSound_ = buildRotorHumSound();
    skimWhooshSound_ = buildSkimWhooshSound();
    gateChimeSound_ = buildGateChimeSound();
    orbPickupSound_ = buildOrbPickupSound();
    batteryPickupSound_ = buildBatteryPickupSound();
    collisionCrunchSound_ = buildCollisionCrunchSound();
    lowBatteryBeepSound_ = buildLowBatteryBeepSound();
    missionClearFanfareSound_ = buildMissionClearFanfareSound();
    skimTickSound_ = buildSkimTickSound();
    overdriveIgniteSound_ = buildOverdriveIgniteSound();
    relayTickSound_ = buildRelayTickSound();
    upgradeInstallSound_ = buildUpgradeInstallSound();

    ready_ = true;
    return true;
}

void AudioEngine::unloadSoundSafe(Sound& sound)
{
    if (IsSoundValid(sound)) {
        if (IsSoundPlaying(sound)) {
            StopSound(sound);
        }
        UnloadSound(sound);
    }
    sound = Sound{};
}

void AudioEngine::shutdown()
{
    if (!initialized_) {
        return;
    }

    if (IsAudioDeviceReady()) {
        unloadSoundSafe(upgradeInstallSound_);
        unloadSoundSafe(relayTickSound_);
        unloadSoundSafe(overdriveIgniteSound_);
        unloadSoundSafe(skimTickSound_);
        unloadSoundSafe(missionClearFanfareSound_);
        unloadSoundSafe(lowBatteryBeepSound_);
        unloadSoundSafe(collisionCrunchSound_);
        unloadSoundSafe(batteryPickupSound_);
        unloadSoundSafe(orbPickupSound_);
        unloadSoundSafe(gateChimeSound_);
        unloadSoundSafe(skimWhooshSound_);
        unloadSoundSafe(rotorHumSound_);
        CloseAudioDevice();
    }

    ready_ = false;
    initialized_ = false;
}

void AudioEngine::setMuted(bool muted)
{
    muted_ = muted;
    if (muted_ && ready_) {
        if (IsSoundValid(rotorHumSound_) && IsSoundPlaying(rotorHumSound_)) {
            StopSound(rotorHumSound_);
        }
        if (IsSoundValid(skimWhooshSound_) && IsSoundPlaying(skimWhooshSound_)) {
            StopSound(skimWhooshSound_);
        }
    }
}

bool AudioEngine::isMuted() const
{
    return muted_;
}

void AudioEngine::updateDroneAudio(bool armed, float rotorFactor, bool boosting, float batteryPct, float dt,
                                   bool skimming, bool overdrive)
{
    if (!ready_ || muted_) {
        if (ready_) {
            if (IsSoundValid(rotorHumSound_) && IsSoundPlaying(rotorHumSound_)) {
                StopSound(rotorHumSound_);
            }
            if (IsSoundValid(skimWhooshSound_) && IsSoundPlaying(skimWhooshSound_)) {
                StopSound(skimWhooshSound_);
            }
        }
        return;
    }

    dt = std::clamp(dt, 0.0f, 0.1f);
    const float targetRotor = armed ? std::clamp(rotorFactor, 0.0f, 1.5f) : 0.0f;
    smoothedRotor_ += (targetRotor - smoothedRotor_) * std::min(1.0f, 10.0f * dt);

    if (IsSoundValid(rotorHumSound_)) {
        if (armed || smoothedRotor_ > 0.02f) {
            const float overdriveBoost = overdrive ? 0.18f : 0.0f;
            const float pitch = std::clamp(
                0.58f + 0.92f * smoothedRotor_ + (boosting ? 0.28f : 0.0f) + overdriveBoost,
                0.45f,
                2.35f
            );
            const float volume = std::clamp(
                0.12f + 0.42f * smoothedRotor_ + (boosting ? 0.12f : 0.0f) + (overdrive ? 0.08f : 0.0f),
                0.0f,
                0.70f
            );
            SetSoundPitch(rotorHumSound_, pitch);
            SetSoundVolume(rotorHumSound_, volume);
            if (!IsSoundPlaying(rotorHumSound_)) {
                PlaySound(rotorHumSound_);
            }
        } else if (IsSoundPlaying(rotorHumSound_)) {
            StopSound(rotorHumSound_);
        }
    }

    // Ground-effect / sea-skim aerodynamic whoosh
    const float targetSkimVol = (armed && skimming) ? 0.42f : 0.0f;
    smoothedSkimVol_ += (targetSkimVol - smoothedSkimVol_) * std::min(1.0f, 9.0f * dt);
    if (IsSoundValid(skimWhooshSound_)) {
        if (smoothedSkimVol_ > 0.015f) {
            SetSoundPitch(skimWhooshSound_, 0.90f + 0.35f * std::min(1.0f, smoothedRotor_) + (overdrive ? 0.15f : 0.0f));
            SetSoundVolume(skimWhooshSound_, smoothedSkimVol_);
            if (!IsSoundPlaying(skimWhooshSound_)) {
                PlaySound(skimWhooshSound_);
            }
        } else if (IsSoundPlaying(skimWhooshSound_)) {
            StopSound(skimWhooshSound_);
        }
    }

    // Low-battery telemetry warning beep
    if (armed && batteryPct > 0.0f && batteryPct < 22.0f && IsSoundValid(lowBatteryBeepSound_)) {
        const float interval = (batteryPct < 10.0f) ? 0.65f : 1.35f;
        lowBatteryTimer_ -= dt;
        if (lowBatteryTimer_ <= 0.0f) {
            SetSoundPitch(lowBatteryBeepSound_, (batteryPct < 10.0f) ? 1.18f : 1.0f);
            SetSoundVolume(lowBatteryBeepSound_, 0.55f);
            PlaySound(lowBatteryBeepSound_);
            lowBatteryTimer_ = interval;
        }
    } else {
        lowBatteryTimer_ = 0.0f;
    }
}

void AudioEngine::playGatePass(int combo)
{
    if (!ready_ || muted_ || !IsSoundValid(gateChimeSound_)) {
        return;
    }
    const float pitch = std::clamp(1.0f + static_cast<float>(std::max(1, combo) - 1) * 0.07f, 1.0f, 1.65f);
    SetSoundPitch(gateChimeSound_, pitch);
    SetSoundVolume(gateChimeSound_, 0.65f);
    PlaySound(gateChimeSound_);
}

void AudioEngine::playPickup(PickupKind kind)
{
    if (!ready_ || muted_) {
        return;
    }
    if (kind == PickupKind::DATA_ORB && IsSoundValid(orbPickupSound_)) {
        SetSoundPitch(orbPickupSound_, 1.0f);
        SetSoundVolume(orbPickupSound_, 0.60f);
        PlaySound(orbPickupSound_);
    } else if (kind == PickupKind::BATTERY_CELL && IsSoundValid(batteryPickupSound_)) {
        SetSoundPitch(batteryPickupSound_, 1.0f);
        SetSoundVolume(batteryPickupSound_, 0.62f);
        PlaySound(batteryPickupSound_);
    }
}

void AudioEngine::playCollision(float impulse)
{
    if (!ready_ || muted_ || !IsSoundValid(collisionCrunchSound_) || impulse < 0.25f) {
        return;
    }
    const double now = GetTime();
    if ((now - lastCollisionTime_) < 0.08) {
        return;
    }
    lastCollisionTime_ = now;

    const float volume = std::clamp(impulse / 12.0f, 0.18f, 0.90f);
    const float pitch = std::clamp(0.86f + 0.03f * impulse, 0.86f, 1.25f);
    SetSoundPitch(collisionCrunchSound_, pitch);
    SetSoundVolume(collisionCrunchSound_, volume);
    PlaySound(collisionCrunchSound_);
}

void AudioEngine::playMissionClear()
{
    if (!ready_ || muted_ || !IsSoundValid(missionClearFanfareSound_)) {
        return;
    }
    SetSoundPitch(missionClearFanfareSound_, 1.0f);
    SetSoundVolume(missionClearFanfareSound_, 0.72f);
    PlaySound(missionClearFanfareSound_);
}

void AudioEngine::playSkimTick(int combo)
{
    if (!ready_ || muted_ || !IsSoundValid(skimTickSound_)) {
        return;
    }
    // D-major pentatonic scale semitone offsets for combo 0..8: D, E, F#, A, B, D', E', F#', A'
    static constexpr std::array<int, 9> kPentatonicSemis = { 0, 2, 4, 7, 9, 12, 14, 16, 19 };
    const int idx = std::clamp(combo, 0, static_cast<int>(kPentatonicSemis.size()) - 1);
    const float pitch = std::pow(2.0f, static_cast<float>(kPentatonicSemis[static_cast<size_t>(idx)]) / 12.0f);

    SetSoundPitch(skimTickSound_, pitch);
    SetSoundVolume(skimTickSound_, 0.56f);
    PlaySound(skimTickSound_);
}

void AudioEngine::playOverdriveIgnite()
{
    if (!ready_ || muted_ || !IsSoundValid(overdriveIgniteSound_)) {
        return;
    }
    SetSoundPitch(overdriveIgniteSound_, 1.0f);
    SetSoundVolume(overdriveIgniteSound_, 0.72f);
    PlaySound(overdriveIgniteSound_);
}

void AudioEngine::playRelayTick(float progress)
{
    if (!ready_ || muted_ || !IsSoundValid(relayTickSound_)) {
        return;
    }
    const double now = GetTime();
    if ((now - lastRelayTickTime_) < 0.09) {
        return;
    }
    lastRelayTickTime_ = now;

    const float p = std::clamp(progress, 0.0f, 1.0f);
    SetSoundPitch(relayTickSound_, 0.85f + 0.75f * p);
    SetSoundVolume(relayTickSound_, 0.45f + 0.15f * p);
    PlaySound(relayTickSound_);
}

void AudioEngine::playUpgradeInstall()
{
    if (!ready_ || muted_ || !IsSoundValid(upgradeInstallSound_)) {
        return;
    }
    SetSoundPitch(upgradeInstallSound_, 1.0f);
    SetSoundVolume(upgradeInstallSound_, 0.68f);
    PlaySound(upgradeInstallSound_);
}

} // namespace quad

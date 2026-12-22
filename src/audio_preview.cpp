#include "audio_preview.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace mb {

namespace {

double midiToHz(int note) {
    return 440.0 * std::pow(2.0, (static_cast<double>(note) - 69.0) / 12.0);
}

float polyBlep(float t, float dt) {
    if (dt <= 0.0f) return 0.0f;
    if (t < dt) {
        t /= dt;
        return t + t - t * t - 1.0f;
    }
    if (t > 1.0f - dt) {
        t = (t - 1.0f) / dt;
        return t * t + t + t + 1.0f;
    }
    return 0.0f;
}

}  // namespace

PreviewSynth::~PreviewSynth() {
    shutdown();
}

void PreviewSynth::init() {
    if (device_ != 0) return;
    const char* noAudio = std::getenv("BRUTESEQ_NO_AUDIO");
    if (noAudio != nullptr && noAudio[0] != '\0' && std::strcmp(noAudio, "0") != 0) {
        error_ = "Disabled by BRUTESEQ_NO_AUDIO";
        return;
    }
    if ((SDL_WasInit(SDL_INIT_AUDIO) & SDL_INIT_AUDIO) == 0) {
        if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
            error_ = SDL_GetError();
            return;
        }
        ownsAudioSubsystem_ = true;
    }

    SDL_AudioSpec want{};
    want.freq = 48000;
    want.format = AUDIO_S16SYS;
    want.channels = 1;
    want.samples = 512;
    want.callback = &PreviewSynth::sdlCallback;
    want.userdata = this;

    SDL_AudioSpec have{};
    device_ = SDL_OpenAudioDevice(nullptr, 0, &want, &have,
                                  SDL_AUDIO_ALLOW_FREQUENCY_CHANGE | SDL_AUDIO_ALLOW_SAMPLES_CHANGE);
    if (device_ == 0) {
        error_ = SDL_GetError();
        return;
    }
    sampleRate_ = have.freq > 0 ? have.freq : want.freq;
    SDL_PauseAudioDevice(device_, 0);
}

void PreviewSynth::shutdown() {
    if (device_ != 0) {
        SDL_CloseAudioDevice(device_);
        device_ = 0;
    }
    if (ownsAudioSubsystem_) {
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        ownsAudioSubsystem_ = false;
    }
}

void PreviewSynth::noteOn(int midiNote, float durationMs) {
    if (device_ == 0) return;
    midiNote = std::clamp(midiNote, 0, 127);
    const float hz = static_cast<float>(midiToHz(midiNote));
    pendingDurationMs_.store(std::clamp(static_cast<int>(durationMs), 30, 8000), std::memory_order_relaxed);
    pendingFrequency_.store(hz, std::memory_order_relaxed);
    trigger_.fetch_add(1, std::memory_order_release);
}

void PreviewSynth::silence() {
    silenceRequested_.store(true, std::memory_order_relaxed);
}

void PreviewSynth::sdlCallback(void* userdata, Uint8* stream, int len) {
    auto* self = static_cast<PreviewSynth*>(userdata);
    const int frames = len / static_cast<int>(sizeof(Sint16));
    self->render(reinterpret_cast<Sint16*>(stream), frames);
}

void PreviewSynth::render(Sint16* out, int frames) {
    if (silenceRequested_.exchange(false, std::memory_order_relaxed)) {
        // Fast fade is handled by the envelope branch below.
        gateSamples_ = 0;
        releasing_ = true;
        voiceActive_ = true;
    }

    const uint32_t trigger = trigger_.load(std::memory_order_acquire);
    if (trigger != lastTrigger_) {
        lastTrigger_ = trigger;
        frequency_ = std::max(20.0f, pendingFrequency_.load(std::memory_order_relaxed));
        const int ms = pendingDurationMs_.load(std::memory_order_relaxed);
        gateSamples_ = std::max(1, ms * sampleRate_ / 1000);
        phase_ = 0.0;
        subPhase_ = 0.0;
        envelope_ = 0.0f;
        lp1_ = 0.0f;
        lp2_ = 0.0f;
        releasing_ = false;
        voiceActive_ = true;
    }

    const float sr = static_cast<float>(sampleRate_);
    const float attackStep = 1.0f / (0.004f * sr);
    const float decayCoef = 1.0f - std::exp(-1.0f / (0.085f * sr));
    const float releaseCoef = std::exp(-1.0f / (0.035f * sr));
    const float cutoffCoef = 1.0f - std::exp(-2.0f * 3.14159265f * 1900.0f / sr);

    for (int i = 0; i < frames; ++i) {
        float sample = 0.0f;
        if (voiceActive_) {
            if (gateSamples_ > 0) {
                --gateSamples_;
                if (envelope_ < 0.82f) {
                    envelope_ = std::min(0.82f, envelope_ + attackStep);
                } else {
                    envelope_ += decayCoef * (0.68f - envelope_);
                }
                if (gateSamples_ == 0) releasing_ = true;
            } else if (releasing_) {
                envelope_ *= releaseCoef;
                if (envelope_ < 0.0006f) {
                    envelope_ = 0.0f;
                    releasing_ = false;
                    voiceActive_ = false;
                }
            }

            if (envelope_ > 0.0f) {
                const float dt = std::min(0.45f, frequency_ / sr);
                const float t = static_cast<float>(phase_);
                float saw = 2.0f * t - 1.0f - polyBlep(t, dt);
                phase_ += dt;
                if (phase_ >= 1.0) phase_ -= 1.0;

                const float subDt = dt * 0.5f;
                const float st = static_cast<float>(subPhase_);
                float square = st < 0.5f ? 1.0f : -1.0f;
                square += polyBlep(st, subDt);
                float flipped = st + 0.5f;
                if (flipped >= 1.0f) flipped -= 1.0f;
                square -= polyBlep(flipped, subDt);
                subPhase_ += subDt;
                if (subPhase_ >= 1.0) subPhase_ -= 1.0;

                const float raw = 0.58f * saw + 0.32f * square;
                lp1_ += cutoffCoef * (raw - lp1_);
                lp2_ += cutoffCoef * (lp1_ - lp2_);
                float shaped = std::tanh(lp2_ * envelope_ * 1.15f);
                sample = shaped * 0.30f;
            }
        }
        out[i] = static_cast<Sint16>(std::clamp(sample, -1.0f, 1.0f) * 32767.0f);
    }
}

}  // namespace mb

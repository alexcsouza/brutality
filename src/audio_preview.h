// Brutality — tiny optional SDL audio synth used only for auditioning patterns.
#pragma once

#include <SDL.h>

#include <atomic>
#include <cstdint>
#include <string>

namespace mb {

class PreviewSynth {
public:
    PreviewSynth() = default;
    ~PreviewSynth();

    PreviewSynth(const PreviewSynth&) = delete;
    PreviewSynth& operator=(const PreviewSynth&) = delete;

    // Opens the default audio device. Never fatal: without audio the sequencer
    // transport still drives the visual playhead, it just stays silent.
    void init();
    void shutdown();

    bool available() const { return device_ != 0; }
    const std::string& error() const { return error_; }

    // Auditions a MIDI note for durationMs. Safe to call from the main thread.
    void noteOn(int midiNote, float durationMs);
    // Immediately silences the current voice.
    void silence();

private:
    static void sdlCallback(void* userdata, Uint8* stream, int len);
    void render(Sint16* out, int frames);

    SDL_AudioDeviceID device_ = 0;
    int sampleRate_ = 48000;
    bool ownsAudioSubsystem_ = false;
    std::string error_;

    std::atomic<uint32_t> trigger_{0};
    std::atomic<float> pendingFrequency_{261.6256f};
    std::atomic<int> pendingDurationMs_{200};
    std::atomic<bool> silenceRequested_{false};

    // Audio-callback thread state only.
    uint32_t lastTrigger_ = 0;
    double phase_ = 0.0;
    double subPhase_ = 0.0;
    float frequency_ = 261.6256f;
    float envelope_ = 0.0f;
    float lp1_ = 0.0f;
    float lp2_ = 0.0f;
    int gateSamples_ = 0;
    bool releasing_ = false;
    bool voiceActive_ = false;
};

}  // namespace mb

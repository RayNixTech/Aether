#include "c_api.h"
#include "audio.hpp"

#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <limits>
#include <memory>
#include <string>
#include <vector>

struct AetherAlBufferOpaque {
    aetheral::AudioBuffer value;
};
typedef struct AetherAlBufferOpaque AetherAlBuffer;

namespace {
thread_local std::string g_last_error;
void set_error(const char* message) { g_last_error = message ? message : "unknown error"; }
void set_exception(const std::exception& error) { g_last_error = error.what(); }

AetherAlBuffer* wrap_buffer(aetheral::AudioBuffer value) {
    return new AetherAlBufferOpaque{std::move(value)};
}

// No C++ exception may cross the C boundary; every call goes through here.
template <class Result, class Function>
Result guarded(Result fallback, Function function) noexcept {
    g_last_error.clear();
    try { return function(); }
    catch (const std::exception& error) { try { set_exception(error); } catch (...) {} }
    catch (...) { try { set_error("unknown error"); } catch (...) {} }
    return fallback;
}

template <class Function>
AetherAlBuffer* transform(const AetherAlBuffer* input, Function function) noexcept {
    return guarded<AetherAlBuffer*>(nullptr, [&]() -> AetherAlBuffer* {
        if (!input) { set_error("buffer is null"); return nullptr; }
        return wrap_buffer(function(input->value));
    });
}

template <class Object, class Function>
void with(Object* object, const char* missing, Function function) noexcept {
    guarded(0, [&] { if (!object) set_error(missing); else function(*object); return 0; });
}
}

struct AetherAlMixerOpaque {
    aetheral::Mixer* value;
};
typedef struct AetherAlMixerOpaque AetherAlMixer;

struct AetherAlVoiceOpaque {
    aetheral::Voice value;
};
typedef struct AetherAlVoiceOpaque AetherAlVoice;

extern "C" {

uint32_t aetheral_abi_version(void) { g_last_error.clear(); return 1u; }
const char* aetheral_last_error(void) { return g_last_error.c_str(); }
void aetheral_clear_error(void) { g_last_error.clear(); }

void aetheral_buffer_destroy(AetherAlBuffer* buffer) { delete buffer; }
int aetheral_buffer_sample_rate(const AetherAlBuffer* buffer) { return buffer ? buffer->value.sampleRate : 0; }
int aetheral_buffer_channels(const AetherAlBuffer* buffer) { return buffer ? buffer->value.channels : 0; }
size_t aetheral_buffer_frames(const AetherAlBuffer* buffer) { return buffer ? buffer->value.frames() : 0u; }
size_t aetheral_buffer_samples(const AetherAlBuffer* buffer, float* output, size_t output_count) {
    g_last_error.clear();
    if (!buffer) { set_error("buffer is null"); return 0u; }
    if (!output) { set_error("output is null"); return 0u; }
    const size_t count = buffer->value.samples.size() < output_count ? buffer->value.samples.size() : output_count;
    for (size_t i = 0; i < count; ++i) output[i] = buffer->value.samples[i];
    return count;
}

AetherAlBuffer* aetheral_buffer_create_from_samples(int sample_rate, int channels,
                                                    const float* samples, size_t frame_count) {
    return guarded<AetherAlBuffer*>(nullptr, [&]() -> AetherAlBuffer* {
        if (!samples && frame_count != 0u) { set_error("samples is null"); return nullptr; }
        if (channels <= 0 || frame_count > std::numeric_limits<size_t>::max() / sizeof(float) / static_cast<size_t>(channels)) {
            set_error("invalid channel or frame count"); return nullptr;
        }
        aetheral::AudioBuffer buffer;
        buffer.sampleRate = sample_rate;
        buffer.channels = channels;
        if (frame_count) buffer.samples.assign(samples, samples + frame_count * static_cast<size_t>(channels));
        buffer.validate();
        return wrap_buffer(std::move(buffer));
    });
}

#define CREATE(expression) return guarded<AetherAlBuffer*>(nullptr, [&] { return wrap_buffer(expression); })
AetherAlBuffer* aetheral_sine_create(float f, float d, int r, float a) { CREATE(aetheral::sine(f, d, r, a)); }
AetherAlBuffer* aetheral_square_create(float f, float d, int r, float a) { CREATE(aetheral::square(f, d, r, a)); }
AetherAlBuffer* aetheral_sawtooth_create(float f, float d, int r, float a) { CREATE(aetheral::sawtooth(f, d, r, a)); }
AetherAlBuffer* aetheral_triangle_create(float f, float d, int r, float a) { CREATE(aetheral::triangle(f, d, r, a)); }
AetherAlBuffer* aetheral_noise_create(float d, int r, float a, uint32_t seed) { CREATE(aetheral::noise(d, r, a, seed)); }
#undef CREATE

AetherAlBuffer* aetheral_load_wav(const char* path) {
    return guarded<AetherAlBuffer*>(nullptr, [&]() -> AetherAlBuffer* {
        if (!path) { set_error("path is null"); return nullptr; }
        return wrap_buffer(aetheral::loadWav(std::filesystem::path(path)));
    });
}
int aetheral_save_wav_ex(const char* path, const AetherAlBuffer* buffer, int format) {
    return guarded(0, [&] {
        if (!path) { set_error("path is null"); return 0; }
        if (!buffer) { set_error("buffer is null"); return 0; }
        if (format < 0 || format > 2) { set_error("unknown WAV format"); return 0; }
        aetheral::saveWav(std::filesystem::path(path), buffer->value, static_cast<aetheral::WavFormat>(format));
        return 1;
    });
}
int aetheral_save_wav(const char* path, const AetherAlBuffer* buffer) { return aetheral_save_wav_ex(path, buffer, 0); }

AetherAlBuffer* aetheral_gain(const AetherAlBuffer* input, float amount) {
    return transform(input, [&](const auto& in) { return aetheral::gain(in, amount); });
}
AetherAlBuffer* aetheral_fade(const AetherAlBuffer* input, float fade_in, float fade_out, int smooth) {
    return transform(input, [&](const auto& in) { return aetheral::fade(in, fade_in, fade_out, smooth != 0); });
}
AetherAlBuffer* aetheral_echo(const AetherAlBuffer* input, float delay, float feedback, int repeats, float wet) {
    return transform(input, [&](const auto& in) { return aetheral::echo(in, delay, feedback, repeats, wet); });
}
AetherAlBuffer* aetheral_reverb(const AetherAlBuffer* input, float room_size, float wet, float tail) {
    return transform(input, [&](const auto& in) { return aetheral::reverb(in, room_size, wet, tail); });
}
AetherAlBuffer* aetheral_low_pass(const AetherAlBuffer* input, float cutoff) {
    return transform(input, [&](const auto& in) { return aetheral::lowPass(in, cutoff); });
}
AetherAlBuffer* aetheral_high_pass(const AetherAlBuffer* input, float cutoff) {
    return transform(input, [&](const auto& in) { return aetheral::highPass(in, cutoff); });
}
AetherAlBuffer* aetheral_resample(const AetherAlBuffer* input, int target_rate) {
    return transform(input, [&](const auto& in) { return aetheral::resample(in, target_rate); });
}
AetherAlBuffer* aetheral_biquad(const AetherAlBuffer* input, int type, float frequency, float q, float gain_db) {
    return transform(input, [&](const auto& in) {
        return aetheral::biquad(in, static_cast<aetheral::FilterType>(type), frequency, q, gain_db);
    });
}
AetherAlBuffer* aetheral_compress(const AetherAlBuffer* input, float threshold_db, float ratio,
                                  float attack, float release, float makeup_db) {
    return transform(input, [&](const auto& in) {
        return aetheral::compress(in, threshold_db, ratio, attack, release, makeup_db);
    });
}
AetherAlBuffer* aetheral_adsr(const AetherAlBuffer* input, float attack, float decay, float sustain, float release) {
    return transform(input, [&](const auto& in) { return aetheral::adsr(in, attack, decay, sustain, release); });
}
AetherAlBuffer* aetheral_mix(const AetherAlBuffer* const* inputs, size_t input_count) {
    return guarded<AetherAlBuffer*>(nullptr, [&]() -> AetherAlBuffer* {
        if (!inputs && input_count != 0u) { set_error("inputs is null"); return nullptr; }
        std::vector<aetheral::AudioBuffer> buffers;
        buffers.reserve(input_count);
        for (size_t i = 0; i < input_count; ++i) {
            if (!inputs[i]) { set_error("input buffer is null"); return nullptr; }
            buffers.push_back(inputs[i]->value);
        }
        return wrap_buffer(aetheral::mix(buffers));
    });
}

AetherAlMixer* aetheral_mixer_create(int sample_rate, size_t max_voices) {
    return guarded<AetherAlMixer*>(nullptr, [&] {
        auto value = std::make_unique<aetheral::Mixer>(sample_rate, max_voices);
        auto* mixer = new AetherAlMixerOpaque{value.get()};
        value.release();
        return mixer;
    });
}
void aetheral_mixer_destroy(AetherAlMixer* mixer) { if (mixer) { delete mixer->value; delete mixer; } }
AetherAlVoice* aetheral_mixer_play(AetherAlMixer* mixer, const AetherAlBuffer* buffer,
                                   float volume, float pan, int loop) {
    return guarded<AetherAlVoice*>(nullptr, [&]() -> AetherAlVoice* {
        if (!mixer || !mixer->value) { set_error("mixer is null"); return nullptr; }
        if (!buffer) { set_error("buffer is null"); return nullptr; }
        auto voice = std::make_unique<AetherAlVoiceOpaque>(); // allocate before playback starts
        voice->value = mixer->value->play(aetheral::Sound(buffer->value), volume, pan, loop != 0);
        return voice.release();
    });
}
void aetheral_mixer_start(AetherAlMixer* mixer) { with(mixer, "mixer is null", [](auto& m) { m.value->start(); }); }
void aetheral_mixer_stop(AetherAlMixer* mixer) { with(mixer, "mixer is null", [](auto& m) { m.value->stop(); }); }
void aetheral_mixer_set_master_volume(AetherAlMixer* mixer, float volume) {
    with(mixer, "mixer is null", [&](auto& m) { m.value->setMasterVolume(volume); });
}
void aetheral_voice_set_volume(AetherAlMixer*, AetherAlVoice* voice, float volume) {
    with(voice, "voice is null", [&](auto& v) { v.value.setVolume(volume); });
}
void aetheral_voice_set_pan(AetherAlMixer*, AetherAlVoice* voice, float pan) {
    with(voice, "voice is null", [&](auto& v) { v.value.setPan(pan); });
}
void aetheral_voice_set_pitch(AetherAlVoice* voice, float ratio) {
    with(voice, "voice is null", [&](auto& v) { v.value.setPitch(ratio); });
}
void aetheral_voice_fade_to(AetherAlVoice* voice, float volume, float seconds) {
    with(voice, "voice is null", [&](auto& v) { v.value.fadeTo(volume, seconds); });
}
void aetheral_voice_pause(AetherAlVoice* voice) { with(voice, "voice is null", [](auto& v) { v.value.pause(); }); }
void aetheral_voice_resume(AetherAlVoice* voice) { with(voice, "voice is null", [](auto& v) { v.value.resume(); }); }
int aetheral_voice_playing(const AetherAlVoice* voice) { return voice && voice->value.playing() ? 1 : 0; }
void aetheral_voice_stop(AetherAlMixer*, AetherAlVoice* voice) {
    with(voice, "voice is null", [](auto& v) { v.value.stop(); });
}
void aetheral_voice_destroy(AetherAlVoice* voice) { delete voice; }

}

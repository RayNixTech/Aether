#ifndef AETHERAL_C_API_H
#define AETHERAL_C_API_H

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32) && defined(AETHER_CPU_SHARED)
#if defined(AETHER_CPU_BUILD)
#define AETHERAL_API __declspec(dllexport)
#else
#define AETHERAL_API __declspec(dllimport)
#endif
#else
#define AETHERAL_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef struct AetherAlBufferOpaque AetherAlBuffer;
typedef struct AetherAlMixerOpaque AetherAlMixer;
typedef struct AetherAlVoiceOpaque AetherAlVoice;

AETHERAL_API uint32_t aetheral_abi_version(void);
AETHERAL_API const char* aetheral_last_error(void);
AETHERAL_API void aetheral_clear_error(void);
AETHERAL_API AetherAlBuffer* aetheral_sine_create(float frequency, float duration,
                                                  int sample_rate, float amplitude);
AETHERAL_API void aetheral_buffer_destroy(AetherAlBuffer* buffer);
AETHERAL_API int aetheral_buffer_sample_rate(const AetherAlBuffer* buffer);
AETHERAL_API int aetheral_buffer_channels(const AetherAlBuffer* buffer);
AETHERAL_API size_t aetheral_buffer_frames(const AetherAlBuffer* buffer);
AETHERAL_API size_t aetheral_buffer_samples(const AetherAlBuffer* buffer,
                                            float* output, size_t output_count);
AETHERAL_API AetherAlBuffer* aetheral_buffer_create_from_samples(int sample_rate,
                                                                  int channels,
                                                                  const float* samples,
                                                                  size_t frame_count);
AETHERAL_API AetherAlBuffer* aetheral_square_create(float frequency, float duration,
                                                     int sample_rate, float amplitude);
AETHERAL_API AetherAlBuffer* aetheral_sawtooth_create(float frequency, float duration,
                                                       int sample_rate, float amplitude);
AETHERAL_API AetherAlBuffer* aetheral_triangle_create(float frequency, float duration,
                                                       int sample_rate, float amplitude);
AETHERAL_API AetherAlBuffer* aetheral_noise_create(float duration, int sample_rate,
                                                   float amplitude, uint32_t seed);
AETHERAL_API AetherAlBuffer* aetheral_load_wav(const char* path);
AETHERAL_API int aetheral_save_wav(const char* path, const AetherAlBuffer* buffer);
AETHERAL_API AetherAlBuffer* aetheral_gain(const AetherAlBuffer* input, float amount);
AETHERAL_API AetherAlBuffer* aetheral_fade(const AetherAlBuffer* input,
                                           float fade_in, float fade_out, int smooth);
AETHERAL_API AetherAlBuffer* aetheral_echo(const AetherAlBuffer* input,
                                           float delay, float feedback,
                                           int repeats, float wet);
AETHERAL_API AetherAlBuffer* aetheral_reverb(const AetherAlBuffer* input,
                                             float room_size, float wet, float tail);
AETHERAL_API AetherAlBuffer* aetheral_low_pass(const AetherAlBuffer* input, float cutoff);
AETHERAL_API AetherAlBuffer* aetheral_high_pass(const AetherAlBuffer* input, float cutoff);
AETHERAL_API AetherAlBuffer* aetheral_resample(const AetherAlBuffer* input, int target_rate);
AETHERAL_API AetherAlBuffer* aetheral_mix(const AetherAlBuffer* const* inputs,
                                          size_t input_count);
AETHERAL_API AetherAlMixer* aetheral_mixer_create(int sample_rate, size_t max_voices);
AETHERAL_API void aetheral_mixer_destroy(AetherAlMixer* mixer);
AETHERAL_API AetherAlVoice* aetheral_mixer_play(AetherAlMixer* mixer,
                                                const AetherAlBuffer* buffer,
                                                float volume, float pan, int loop);
AETHERAL_API void aetheral_mixer_start(AetherAlMixer* mixer);
AETHERAL_API void aetheral_mixer_stop(AetherAlMixer* mixer);
AETHERAL_API void aetheral_mixer_set_master_volume(AetherAlMixer* mixer, float volume);
AETHERAL_API void aetheral_voice_set_volume(AetherAlMixer* mixer,
                                            AetherAlVoice* voice, float volume);
AETHERAL_API void aetheral_voice_set_pan(AetherAlMixer* mixer,
                                         AetherAlVoice* voice, float pan);
AETHERAL_API void aetheral_voice_stop(AetherAlMixer* mixer, AetherAlVoice* voice);
AETHERAL_API void aetheral_voice_destroy(AetherAlVoice* voice);


/* Additions (ABI version 1 stays compatible: only new symbols). */
/* format: 0 = PCM16, 1 = PCM24, 2 = float32 */
AETHERAL_API int aetheral_save_wav_ex(const char* path, const AetherAlBuffer* buffer, int format);
/* type: 0 low-pass, 1 high-pass, 2 band-pass, 3 notch, 4 peak, 5 low shelf, 6 high shelf */
AETHERAL_API AetherAlBuffer* aetheral_biquad(const AetherAlBuffer* input, int type,
                                             float frequency, float q, float gain_db);
AETHERAL_API AetherAlBuffer* aetheral_compress(const AetherAlBuffer* input, float threshold_db, float ratio,
                                               float attack, float release, float makeup_db);
AETHERAL_API AetherAlBuffer* aetheral_adsr(const AetherAlBuffer* input, float attack, float decay,
                                           float sustain, float release);
AETHERAL_API void aetheral_voice_set_pitch(AetherAlVoice* voice, float ratio);
AETHERAL_API void aetheral_voice_fade_to(AetherAlVoice* voice, float volume, float seconds);
AETHERAL_API void aetheral_voice_pause(AetherAlVoice* voice);
AETHERAL_API void aetheral_voice_resume(AetherAlVoice* voice);
AETHERAL_API int aetheral_voice_playing(const AetherAlVoice* voice);

#ifdef __cplusplus
}
#endif

#endif

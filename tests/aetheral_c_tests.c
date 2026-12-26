#include <aetheral/c_api.h>

#include <math.h>
#include <stdio.h>

int main(void) {
    if (aetheral_abi_version() != 1u) return 1;

    AetherAlBuffer* buffer = aetheral_sine_create(440.0f, 0.01f, 44100, 0.25f);
    if (!buffer) {
        fputs("failed to create sine buffer\n", stderr);
        return 1;
    }

    if (aetheral_buffer_sample_rate(buffer) != 44100 ||
        aetheral_buffer_channels(buffer) != 1) {
        aetheral_buffer_destroy(buffer);
        return 1;
    }

    float samples[16] = {0};
    const size_t count = aetheral_buffer_samples(buffer, samples, 16u);
    aetheral_buffer_destroy(buffer);

    if (count == 0u) {
        fputs("sine buffer returned no samples\n", stderr);
        return 1;
    }

    aetheral_clear_error();
    AetherAlBuffer* invalid = aetheral_sine_create(-440.0f, 0.01f, 44100, 0.25f);
    if (invalid != NULL || aetheral_last_error()[0] == '\0') {
        fputs("invalid sine did not report an error\n", stderr);
        return 1;
    }

    AetherAlMixer* mixer = aetheral_mixer_create(44100, 8u);
    if (!mixer) {
        fputs("failed to create mixer\n", stderr);
        return 1;
    }
    aetheral_mixer_set_master_volume(mixer, 0.5f);
    aetheral_mixer_start(mixer);
    aetheral_mixer_stop(mixer);
    aetheral_mixer_destroy(mixer);
    return 0;
}

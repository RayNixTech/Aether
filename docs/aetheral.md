# AetherAL: Audio

AetherAL provides audio buffers, synthesis, offline DSP, WAV file I/O, spatialization, voice mixing, and optional native playback. Offline processing works without an audio device.

Include it with `#include <aetheral/audio.hpp>`, or use the combined `<aether/aether.hpp>` header.

## Audio data model

`AudioBuffer` contains floating-point samples, a sample rate, and a channel count. Samples are interleaved by frame and are expected to be normalized around `[-1, 1]`. For stereo, one frame is left then right. `frames()` returns the number of frames, and `at(frame, channel)` accesses a sample with bounds checking. Call `validate()` when accepting externally assembled buffers.

Most processing functions return a new buffer and leave their input unchanged. `mix` resamples inputs to the first signal's sample rate, expands mono inputs across the output channels, and clamps the summed samples to the normalized range. Multichannel inputs must share a channel count; use `resample` explicitly when you want to control conversion before mixing.

## Generate, process, and save audio

```cpp
#include <aetheral/audio.hpp>

int main() {
    using namespace aetheral;
    auto lead = tone(440.0f, 0.5f, "sine", 44100, 0.15f);
    auto bass = tone(110.0f, 0.5f, "triangle", 44100, 0.10f);
    auto song = mix({lead, bass});
    song = fade(song, 0.02f, 0.08f, true);
    song = reverb(song, 0.5f, 0.2f, 0.25f);
    saveWav("demo.wav", song);
}
```

Available generators are `sine`, `square`, `sawtooth`, `triangle`, `noise`, and `silence`. `tone` selects a waveform by name. `mix` combines compatible signals. `fade` applies fade-in and fade-out durations, with optional smoothing; `normalize` scales toward a requested peak.

## Effects and spatial audio

`resample` changes the sample rate. `lowPass` and `highPass` apply frequency filters. `echo` controls delay, feedback, repeat count, and wet level; `reverb` controls room size, wet level, and tail duration.

`spatialize` produces stereo audio from a source position and an `AudioListener`. The listener has position, forward/up orientation, and velocity. Reference distance, maximum distance, and rolloff control distance attenuation. This is a simple spatial/panning effect, not a room-acoustics or HRTF simulation.

## WAV files

`loadWav(path)` reads WAV audio into an `AudioBuffer`. The reader supports 8-, 16-, 24-, and 32-bit integer PCM and 32-bit floating-point WAV data. `saveWav(path, buffer)` writes PCM16 and clamps samples to the normalized range. Check the returned buffer's `sampleRate`, `channels`, and frame count before using it. File and format errors are reported as exceptions.

## Immediate playback

`Playback` starts one buffer on the native output backend. It is movable and not copyable. Use `playing()`, `wait(timeoutMs)`, and `stop()` to manage it. A timeout of zero for `wait` waits without a timeout. Native output is implemented with WinMM on Windows and ALSA on Linux when ALSA development files were found at configure time. Other platforms, or Linux builds without ALSA, can still use offline rendering and file operations but cannot use native output.

## Mixer and voices

`Mixer` owns the render state. Add a `Sound` with `add` to receive a controllable `Voice`; `play` adds and returns a voice as well. A voice can change volume and pan, pause, resume, stop, and report playback state. Set `loop`, choose a named bus, and optionally provide a 3D position and velocity for positional audio. Set the listener with `setListener`.

Create buses before using them with `createBus`, then change bus or master gain with `setBusVolume` and `setMasterVolume`. The constructor's `maxVoices` bounds simultaneous mixer voices; trying to exceed capacity raises an exception. The mixer copies/prepares the sound data when a voice is added, so the original `Sound` may be released after `add` or `play` returns.

`render(frames)` returns an offline stereo buffer. `renderInto(destination, frames)` writes interleaved stereo floats into caller-owned memory and is intended for a render callback that needs to avoid allocation. A mixer has one render consumer: do not call offline rendering while `start()` is running. `start()` opens native output and starts its output thread; `stop()` stops it. Native backend availability and device/configuration errors can cause `start()` to fail.

## Practical guidance

- Construct `Sound` from an `AudioBuffer` or a WAV path before adding it to a mixer.
- Avoid expensive file loading and effect processing on a real-time audio callback. Prepare buffers ahead of time.
- Leave headroom before mixing multiple loud signals; `mix` clamps peaks, which can distort loud sums.
- Validate sample rates and channel counts at API boundaries.

See `examples/aether_demo.cpp` for synthesis, effects, and offline WAV export.


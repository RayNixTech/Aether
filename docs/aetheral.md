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

Common clip edits are available as standalone buffer operations:

```cpp
auto clip = aetheral::loadWav("voice.wav");
clip = aetheral::trim(clip, 0.25f, 1.5f);
clip = aetheral::gain(clip, 0.8f);
clip = aetheral::pan(clip, -0.25f); // Returns stereo audio.
auto reversed = aetheral::reverse(clip);
auto joined = aetheral::concatenate({clip, reversed});
```

`gain` clips samples to the normalized range. `trim` takes a start time and duration in seconds and returns the available part of the buffer. `concatenate` converts segments to the first segment's sample rate and expands mono segments when mixing channel layouts. `pan` accepts mono or stereo input and a value from `-1` (left) to `1` (right).

## Effects and spatial audio

`resample` changes the sample rate. `lowPass` and `highPass` apply frequency filters. `echo` controls delay, feedback, repeat count, and wet level; `reverb` controls room size, wet level, and tail duration.

`spatialize` produces stereo audio from a source position and an `AudioListener`. The listener has position, forward/up orientation, and velocity. Reference distance, maximum distance, and rolloff control distance attenuation. This is a simple spatial/panning effect, not a room-acoustics or HRTF simulation.

## WAV files

`loadWav(path)` reads WAV audio into an `AudioBuffer`. The reader supports 8-, 16-, 24-, and 32-bit integer PCM and 32-bit floating-point WAV data. `saveWav(path, buffer)` writes PCM16 and clamps samples to the normalized range. Check the returned buffer's `sampleRate`, `channels`, and frame count before using it. File and format errors are reported as exceptions.

## Immediate playback

`Playback` starts one buffer on the native output backend. It is movable and not copyable. Use `playing()`, `wait(timeoutMs)`, and `stop()` to manage it. A timeout of zero for `wait` waits without a timeout. Native output is implemented with WinMM on Windows and ALSA on Linux when ALSA development files were found at configure time. Other platforms, or Linux builds without ALSA, can still use offline rendering and file operations but cannot use native output.

`AudioOutputOptions` selects a device and sets the preferred buffer and latency. Enumerate ids supported by the current backend instead of hard-coding platform names:

```cpp
#include <iostream>

for (const auto& device : aetheral::enumerateOutputDevices())
    std::cout << device.id << ": " << device.name << '\n';

aetheral::AudioOutputOptions output;
output.deviceName = "default"; // Or an id returned above, such as "winmm:0".
output.bufferFrames = 512;
output.latencyMs = 100;
aetheral::Mixer mixer(48000, 256, output);
```

For a running mixer, call `stop()` before `setOutputOptions()`, then call `start()` to reopen the selected device. ALSA uses the reported device name directly; WinMM accepts `default` or a returned `winmm:<index>` id.

## Mixer and voices

`Mixer` owns the render state. Add a `Sound` with `add` to receive a controllable `Voice`; `play` adds and returns a voice as well. A voice can change volume and pan, pause, resume, stop, and report playback state. Set `loop`, choose a named bus, and optionally provide a 3D position and velocity for positional audio. Set the listener with `setListener`.

Create buses before using them with `createBus`, then change bus or master gain with `setBusVolume` and `setMasterVolume`. The constructor's `maxVoices` bounds simultaneous mixer voices; trying to exceed capacity raises an exception. The mixer copies/prepares the sound data when a voice is added, so the original `Sound` may be released after `add` or `play` returns.

`render(frames)` returns an offline stereo buffer. `renderInto(destination, frames)` writes interleaved stereo floats into caller-owned memory and is intended for a render callback that needs to avoid allocation. A mixer has one render consumer: do not call offline rendering while `start()` is running. `start()` opens native output and starts its output thread; `stop()` stops it. Native backend availability and device/configuration errors can cause `start()` to fail.

`Sound` keeps a decoded WAV buffer in memory. For larger WAV files, `StreamingSound` memory-maps the file and decodes each sample as the mixer requests it, avoiding a full decoded copy. It supports mono or stereo RIFF WAV with 8-, 16-, 24-, or 32-bit PCM and 32-bit float samples:

```cpp
aetheral::StreamingSound ambience("ambience.wav");
auto voice = mixer.play(ambience, 0.7f, 0.0f, true);
```

The mapping is held by the voice, so the `StreamingSound` object can go out of scope after `play`. Streaming avoids the decoded buffer allocation; it does not promise glitch-free playback if the operating system has to page file data in during playback.

## Practical guidance

- Construct `Sound` from an `AudioBuffer` or a WAV path before adding it to a mixer.
- Avoid expensive file loading and effect processing on a real-time audio callback. Prepare buffers ahead of time.
- Leave headroom before mixing multiple loud signals; `mix` clamps peaks, which can distort loud sums.
- Validate sample rates and channel counts at API boundaries.

See `examples/aether_demo.cpp` for synthesis, effects, and offline WAV export.


#pragma once

// Where a voice's samples come from. A short recording is decoded once to PCM, shared by every voice
// of its stream; a long one, a generator or a stream that decides as it plays (AudioStreamRandomizer)
// has none and is decoded while it plays (SfxMixer's feeds).

#include <godot_cpp/classes/audio_stream.hpp>

#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

namespace godot {

// The engine's resampler (AudioStreamPlaybackResampled) comes out this many frames late
static constexpr int SFX_RESAMPLER_DELAY = 2;

struct SfxStereo {
    float left = 0.0f, right = 0.0f;
};

// Of equal power: what is mixed is not in phase. p_way: 0 all p_from, 1 all p_to
inline SfxStereo sfx_crossfade(const SfxStereo &p_from, const SfxStereo &p_to, float p_way) {
    float from = std::sqrt(1.0f - p_way), to = std::sqrt(p_way);
    return SfxStereo{ p_from.left * from + p_to.left * to, p_from.right * from + p_to.right * to };
}

struct SfxPcm {
    std::vector<int16_t> samples; // interleaved when stereo
    bool stereo = false;
    double rate = 44100.0;
    int64_t frames = 0;
    // a ping-pong or backward loop laid out so that it plays forward
    bool unrolled = false;
    int64_t loop_begin = 0, loop_end = 0;

    // Four frames in a row, all of them inside
    void get4(int64_t p_frame, SfxStereo *r_frames) const {
        constexpr float SCALE = 1.0f / 32768.0f;
        const int16_t *from = samples.data() + (stereo ? p_frame * 2 : p_frame);
        for (int i = 0; i < 4; i++) {
            r_frames[i].left = from[stereo ? i * 2 : i] * SCALE;
            r_frames[i].right = stereo ? from[i * 2 + 1] * SCALE : r_frames[i].left;
        }
    }
    SfxStereo get(int64_t p_frame) const {
        if (p_frame < 0 || p_frame >= frames) {
            return SfxStereo();
        }
        constexpr float SCALE = 1.0f / 32768.0f;
        return stereo ? SfxStereo{ samples[p_frame * 2] * SCALE, samples[p_frame * 2 + 1] * SCALE } : SfxStereo{ samples[p_frame] * SCALE, samples[p_frame] * SCALE };
    }
};

struct SfxSource {
    Ref<AudioStream> stream;
    std::unique_ptr<SfxPcm> pcm; // none: decoded while it plays
};

// Decodes p_stream when it is a recording (WAV, Ogg Vorbis, MP3) no longer than p_max_seconds.
// Allocates and may take milliseconds: never on the audio thread
std::shared_ptr<SfxSource> sfx_make_source(const Ref<AudioStream> &p_stream, double p_max_seconds);

} // namespace godot

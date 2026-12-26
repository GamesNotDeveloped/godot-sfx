#pragma once

// One bus of the mixer as a stream: AudioServer pulls the mixer through it, on the audio thread.
// The engine takes sound from an extension only this way (it drops what an effect adds to a bus that
// no AudioStreamPlayer plays to), so GndSfxServer has one AudioStreamPlayer per bus, never ending

#include "gnd_sfx_server.hpp"
#include "sfx_mixer.hpp"

#include <godot_cpp/classes/audio_frame.hpp>
#include <godot_cpp/classes/audio_stream_playback.hpp>

namespace godot {

class SfxMixerStreamPlayback : public AudioStreamPlayback {
    GDCLASS(SfxMixerStreamPlayback, AudioStreamPlayback);
    int64_t position = 0;
    std::atomic<bool> playing{ false };

protected:
    static void _bind_methods() {}

public:
    Ref<SfxMixer> mixer;
    int bus = 0;
    void _start(double p_from_pos) override { playing = true; }
    void _stop() override { playing = false; }
    bool _is_playing() const override { return playing; }
    int32_t _mix(AudioFrame *p_buffer, float p_rate_scale, int32_t p_frames) override {
        static_assert(sizeof(AudioFrame) == sizeof(SfxStereo));
#ifndef THREADS_ENABLED
        if (GndSfxServer *server = bus == 0 ? GndSfxServer::get_singleton() : nullptr) {
            server->turn();
        }
#endif
        mixer->get_voices().pull(bus, reinterpret_cast<SfxStereo *>(p_buffer), p_frames, position);
        return p_frames;
    }
};

class SfxMixerStream : public AudioStream {
    GDCLASS(SfxMixerStream, AudioStream);

protected:
    static void _bind_methods() {}

public:
    Ref<SfxMixer> mixer;
    int bus = 0;
    Ref<AudioStreamPlayback> _instantiate_playback() const override {
        Ref<SfxMixerStreamPlayback> playback;
        playback.instantiate();
        playback->mixer = mixer;
        playback->bus = bus;
        return playback;
    }
};

} // namespace godot

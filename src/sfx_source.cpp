#include "sfx_source.hpp"

#include "sfx_resources.hpp"

#include <godot_cpp/classes/audio_server.hpp>
#include <godot_cpp/classes/audio_stream_mp3.hpp>
#include <godot_cpp/classes/audio_stream_ogg_vorbis.hpp>
#include <godot_cpp/classes/audio_stream_playback.hpp>
#include <godot_cpp/classes/audio_stream_wav.hpp>
#include <godot_cpp/classes/ogg_packet_sequence.hpp>

using namespace godot;

// The engine's resampler (AudioStreamPlaybackResampled) comes out this many frames late...
static constexpr int64_t RESAMPLER_DELAY = 2;
static constexpr int32_t CHUNK = 4096;

// ... and drops the last frames of a stream that ends, so the copy decoded here loops as a whole and
// is read for exactly its length
static std::unique_ptr<SfxPcm> decode(const Ref<AudioStream> &p_stream) {
    // the engine resamples to its own rate, at its own speed
    double mix_rate = AudioServer::get_singleton()->get_mix_rate(), speed = AudioServer::get_singleton()->get_playback_speed_scale();
    Ref<AudioStream> whole = p_stream->duplicate();
    auto pcm = std::make_unique<SfxPcm>();
    pcm->rate = mix_rate; // an MP3 does not tell its own
    if (const AudioStreamWAV *wav = Object::cast_to<AudioStreamWAV>(p_stream.ptr())) {
        pcm->rate = MAX(wav->get_mix_rate(), 1);
    } else if (const AudioStreamOggVorbis *ogg = Object::cast_to<AudioStreamOggVorbis>(p_stream.ptr())) {
        pcm->rate = ogg->get_packet_sequence().is_valid() ? MAX(double(ogg->get_packet_sequence()->get_sampling_rate()), 1.0) : mix_rate;
    }
    pcm->frames = int64_t(Math::round(p_stream->get_length() * pcm->rate));
    SfxStreamLoopSupport::set_looping(whole, true);
    SfxStreamLoopSupport::set_persisted_loop_offset(whole, 0.0);
    if (AudioStreamWAV *wav = Object::cast_to<AudioStreamWAV>(whole.ptr())) {
        wav->set_loop_begin(0);
        wav->set_loop_end(int32_t(pcm->frames));
    }
    Ref<AudioStreamPlayback> playback = whole->instantiate_playback();
    if (playback.is_null() || pcm->frames <= 0) {
        return nullptr;
    }
    playback->start(0.0);
    // one source frame per frame; a hair over, as the engine truncates its step to 1/65536
    bool own_rate = Object::cast_to<AudioStreamMP3>(p_stream.ptr()) == nullptr;
    float scale = float((own_rate ? mix_rate / pcm->rate : 1.0) / speed * (1.0 + 4e-6));
    pcm->samples.resize(pcm->frames * 2);
    for (int64_t read = -RESAMPLER_DELAY; read < pcm->frames;) {
        PackedVector2Array mixed = playback->mix_audio(scale, CHUNK);
        if (mixed.is_empty()) {
            break;
        }
        const Vector2 *source = mixed.ptr();
        for (int64_t i = 0; i < mixed.size() && read < pcm->frames; i++, read++) {
            for (int channel = 0; read >= 0 && channel < 2; channel++) {
                int16_t sample = int16_t(CLAMP(Math::round(double(source[i][channel]) * 32768.0), -32768.0, 32767.0));
                pcm->samples[read * 2 + channel] = sample;
                pcm->stereo = pcm->stereo || (channel == 1 && !(sample == pcm->samples[read * 2]));
            }
        }
    }
    int channels = pcm->stereo ? 2 : 1;
    if (channels == 1) {
        for (int64_t i = 0; i < pcm->frames; i++) {
            pcm->samples[i] = pcm->samples[i * 2];
        }
        pcm->samples.resize(pcm->frames);
        pcm->samples.shrink_to_fit();
    }
    const AudioStreamWAV *wav = Object::cast_to<AudioStreamWAV>(p_stream.ptr());
    int mode = wav ? int(wav->get_loop_mode()) : 0;
    if (mode == AudioStreamWAV::LOOP_PINGPONG || mode == AudioStreamWAV::LOOP_BACKWARD) {
        int64_t end = wav->get_loop_end() > 0 ? MIN(int64_t(wav->get_loop_end()), pcm->frames) : pcm->frames;
        int64_t begin = CLAMP(int64_t(wav->get_loop_begin()), int64_t(0), end);
        std::vector<int16_t> turned;
        for (int64_t i = end - 1; i >= begin; i--) {
            turned.insert(turned.end(), pcm->samples.begin() + i * channels, pcm->samples.begin() + (i + 1) * channels);
        }
        pcm->samples.resize((mode == AudioStreamWAV::LOOP_PINGPONG ? end : begin) * channels);
        pcm->samples.insert(pcm->samples.end(), turned.begin(), turned.end());
        pcm->frames = int64_t(pcm->samples.size()) / channels;
        pcm->unrolled = true;
        pcm->loop_begin = begin;
        pcm->loop_end = pcm->frames;
    }
    return pcm;
}

std::shared_ptr<SfxSource> godot::sfx_make_source(const Ref<AudioStream> &p_stream, double p_max_seconds) {
    auto source = std::make_shared<SfxSource>();
    source->stream = p_stream;
    const AudioStreamWAV *wav = Object::cast_to<AudioStreamWAV>(p_stream.ptr());
    bool recording = wav || Object::cast_to<AudioStreamOggVorbis>(p_stream.ptr()) || Object::cast_to<AudioStreamMP3>(p_stream.ptr());
    if (recording && p_stream->get_length() <= p_max_seconds) {
        source->pcm = decode(p_stream);
    }
    return source;
}

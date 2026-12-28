#include "sfx_mixer.hpp"

#include <godot_cpp/classes/audio_server.hpp>
#include <godot_cpp/classes/audio_stream_generator.hpp>

using namespace godot;

using Slot = SfxPlaybackRuntime::Slot;

static constexpr double NUDGE = 1e-6; // seconds: over a boundary the sum of the steps fell short of

SfxMixer::~SfxMixer() {
    for (SfxMixerClient *client : clients) {
        client->active = false;
    }
}

void SfxMixer::configure(double p_mix_rate, double p_speed, int p_max_real_voices) {
    voices.configure(p_mix_rate, p_max_real_voices);
    p_speed = MAX(p_speed, 0.01);
    if (mix_rate == p_mix_rate && speed == p_speed) {
        return;
    }
    int64_t now = horizon();
    for (SfxMixerClient *client : clients) {
        if (!client->paused && !client->cut) {
            advance(client, now);
        }
    }
    mix_rate = p_mix_rate;
    speed = p_speed;
    for (SfxMixerClient *client : clients) {
        rebase(client, now);
        for (Slot &slot : client->runtime->get_slots()) {
            slot.dirty |= SfxPlaybackRuntime::DIRTY_PITCH;
        }
        client->awake = true;
    }
}

int SfxMixer::get_bus(const StringName &p_name, bool *r_added) {
    if (const int *index = bus_index.getptr(p_name)) {
        return *index;
    }
    ERR_FAIL_COND_V_MSG(int(bus_index.size()) >= SfxVoiceMixer::MAX_BUSES, 0, "gnd_sfx: too many audio buses");
    int index = bus_index.size();
    voices.add_bus(index);
    bus_index[p_name] = index;
    if (r_added) {
        *r_added = true;
    }
    return index;
}

// --- Recordings --------------------------------------------------------------------------------

void SfxMixer::forget_sources() {
    sources.clear();
}

// Decodes outside the lock (it takes its time), then hands the result over
void SfxMixer::prepare(SfxMixerClient *p_client, const Ref<SfxEvent> &p_event) {
    p_event->each_clip([&](const Ref<SfxClip> &p_clip) {
        Ref<AudioStream> stream = p_clip->stream;
        if (stream.is_null() || p_client->sources.has(stream->get_instance_id())) {
            return;
        }
        uint64_t id = stream->get_instance_id();
        std::shared_ptr<SfxSource> source;
        {
            SfxLock lock;
            const std::weak_ptr<SfxSource> *known = sources.getptr(id);
            source = known ? known->lock() : nullptr;
        }
        source = source ? source : sfx_make_source(stream, decode_max_seconds);
        SfxLock lock;
        sources[id] = source;
        p_client->sources[id] = source;
    });
}

std::shared_ptr<SfxSource> SfxMixer::find_source(const SfxMixerClient *p_client, const Ref<AudioStream> &p_stream) const {
    if (const std::shared_ptr<SfxSource> *source = p_client->sources.getptr(p_stream->get_instance_id())) {
        return *source;
    }
    // a stream nobody prepared (set on a clip meanwhile): decoded while it plays
    return sfx_make_source(p_stream, -1.0);
}

// --- Time --------------------------------------------------------------------------------------

// How far the runtimes run ahead, on a grid of STEP: what is rendered does not depend on the size
// of the audio driver's block
int64_t SfxMixer::horizon(int p_ahead) {
    int64_t ahead = lookahead > 0.0 ? MAX(int64_t(lookahead * mix_rate), int64_t(Math::ceil(voices.burst.load()))) : 0;
    reached = MAX(reached, (voices.get_clock() + ahead + p_ahead + STEP - 1) / STEP * STEP);
    return reached;
}

void SfxMixer::rebase(SfxMixerClient *p_client, int64_t p_frame) {
    p_client->base_clock = p_client->runtime->get_clock();
    p_client->base_frame = double(p_frame);
    p_client->flushed = p_frame;
}

void SfxMixer::advance(SfxMixerClient *p_client, int64_t p_horizon) {
    SfxPlaybackRuntime *runtime = p_client->runtime.ptr();
    if (p_client->awake) { // what was done to it is heard from here, not from the next step's end
        p_client->awake = false;
        flush(p_client);
    }
    double seconds = speed / mix_rate;
    bool nudged = false;
    while (true) {
        double left = p_client->base_clock + (double(p_horizon) - p_client->base_frame) * seconds - runtime->get_clock();
        if (left <= NUDGE) {
            break;
        }
        double step = left;
        if (runtime->is_moving()) {
            double frame = frame_of(p_client, 0.0);
            double grid = (Math::floor(frame / STEP + 1e-6) + 1.0) * STEP;
            step = MIN(step, (grid - frame) * seconds);
        }
        // a clip that finds no voice is due over and over: one nudge, then on with the time
        double boundary = runtime->get_next_boundary() - runtime->get_clock();
        bool nudge = boundary < NUDGE && !nudged;
        step = nudge ? NUDGE : boundary < NUDGE ? MIN(step, STEP * seconds) : MIN(step, boundary);
        nudged = nudge;
        runtime->update(step);
        flush(p_client);
    }
}

void SfxMixer::begin(SfxMixerClient *p_client) {
    if (!p_client->active) {
        p_client->active = true;
        clients.push_back(p_client);
        rebase(p_client, horizon());
    } else if (!p_client->paused && !p_client->cut) {
        advance(p_client, horizon());
    }
}

void SfxMixer::set_paused(SfxMixerClient *p_client, bool p_paused) {
    if (p_client->paused == p_paused) {
        return;
    }
    int64_t now = horizon();
    if (p_client->active && !p_client->cut && p_paused) {
        advance(p_client, now);
        flush(p_client);
    }
    p_client->paused = p_paused;
    if (!p_paused) {
        rebase(p_client, now);
    }
    SfxCommand command;
    command.type = p_paused ? SfxCommand::PAUSE : SfxCommand::RESUME;
    command.at = now;
    send_to_all(p_client, command);
}

void SfxMixer::set_cut(SfxMixerClient *p_client, bool p_cut) {
    p_client->cut = p_cut;
    rebase(p_client, horizon());
}

void SfxMixer::set_client_bus(SfxMixerClient *p_client, int p_bus) {
    if (p_client->bus == p_bus) {
        return;
    }
    p_client->bus = p_bus;
    SfxCommand command;
    command.type = SfxCommand::BUS;
    command.bus = p_bus;
    command.at = horizon();
    send_to_all(p_client, command);
}

void SfxMixer::remove(SfxMixerClient *p_client) {
    for (uint32_t i = 0; i < p_client->voices.size(); i++) {
        stop(p_client, i, horizon());
    }
    if (p_client->active) {
        p_client->active = false;
        clients.erase(p_client);
    }
}

void SfxMixer::control() {
    control_to(horizon());
}

void SfxMixer::control_to(int64_t p_horizon) {
    collect();
    for (uint32_t i = 0; i < clients.size();) {
        SfxMixerClient *client = clients[i];
        SfxPlaybackRuntime *runtime = client->runtime.ptr();
        if (client->paused) {
            i++;
            continue;
        }
        if (client->cut) {
            rebase(client, p_horizon);
        } else if (client->awake || runtime->is_moving() || frame_of(client, runtime->get_next_boundary() - runtime->get_clock()) <= double(p_horizon)) {
            advance(client, p_horizon);
        }
        if (client->awake) {
            client->awake = false;
            flush(client);
        }
        if (client->moved) {
            update_pans(client, p_horizon);
        }
        if (!client->cut && !runtime->requires_process()) {
            client->active = false;
            clients.remove_at(i);
        } else {
            i++;
        }
    }
    for (int i = 0; i < SfxVoiceMixer::MAX_VOICES; i++) {
        if (held[i].feed) {
            pump(i);
        }
    }
}

// --- Slots to commands -------------------------------------------------------------------------

void SfxMixer::send(const SfxCommand &p_command) {
    if (!backlog.is_empty() || !voices.push(p_command)) {
        backlog.push_back(p_command);
    }
}

void SfxMixer::send_to_all(const SfxMixerClient *p_client, SfxCommand p_command) {
    for (int id : p_client->voices) {
        if (id != -1) {
            p_command.voice = id;
            send(p_command);
        }
    }
}

double SfxMixer::rate_of(const Slot &p_slot, const Held &p_held) const {
    return p_slot.rate() * speed * (p_held.feed ? AudioServer::get_singleton()->get_mix_rate() : p_held.source->pcm->rate) / mix_rate;
}

void SfxMixer::start(SfxMixerClient *p_client, int p_slot, int64_t p_now) {
    Slot &slot = p_client->runtime->get_slots()[p_slot];
    for (int i = 0; !ids_ready && i < SfxVoiceMixer::MAX_VOICES; i++) {
        free_ids.push_back(SfxVoiceMixer::MAX_VOICES - 1 - i);
    }
    ids_ready = true;
    if (slot.stream.is_null() || free_ids.is_empty()) {
        refused += slot.stream.is_valid();
        return;
    }
    SfxCommand command;
    command.type = SfxCommand::START;
    command.at = p_now;
    command.voice = free_ids[free_ids.size() - 1];
    Held &voice = held[command.voice];
    voice.source = find_source(p_client, slot.stream);
    double position = slot.position(p_client->runtime->get_clock());
    if (const SfxPcm *pcm = voice.source->pcm.get()) {
        command.pcm = pcm;
        command.position = position * pcm->rate;
        command.loop = slot.looping;
        bool unrolled = pcm->unrolled && !slot.region_loop;
        command.loop_begin = unrolled ? pcm->loop_begin : int64_t(Math::round(slot.loop_begin * pcm->rate));
        command.loop_crossfade = int64_t(Math::round(slot.loop_crossfade * pcm->rate));
        command.loop_end = unrolled ? pcm->loop_end : MIN(int64_t(Math::round(slot.loop_end * pcm->rate)), pcm->frames);
    } else {
        Ref<AudioStream> stream = slot.stream;
        if (!slot.looping && SfxStreamLoopSupport::is_looping(stream)) { // it plays out its last lap
            stream = stream->duplicate();
            SfxStreamLoopSupport::set_looping(stream, false);
        }
        voice.feed = std::make_unique<Feed>();
        voice.feed->playback = stream->instantiate_playback();
        if (voice.feed->playback.is_null()) {
            voice.feed.reset();
            refused++;
            return;
        }
        Feed &feed = *voice.feed;
        if (slot.region_loop) {
            double rate = AudioServer::get_singleton()->get_mix_rate();
            feed.head.resize(int64_t(Math::round(slot.loop_crossfade * rate)));
            feed.loop_begin = slot.loop_begin;
            feed.lap = MAX(int64_t(Math::round((slot.loop_end - slot.loop_begin) * rate)), int64_t(1));
            feed.left = MAX(int64_t(Math::round((slot.loop_end - position) * rate)), int64_t(1));
            feed.seek(slot.loop_begin - slot.loop_crossfade);
            feed.mix(feed.head.data(), int(feed.head.size()));
            feed.seek(position);
        } else {
            feed.playback->start(position);
        }
        voice.feed->generator = voice.feed->playback;
        if (voice.feed->generator.is_valid()) {
            voice.feed->generator_capacity = voice.feed->generator->get_frames_available();
            slot.generator_stream_playback = voice.feed->generator;
        }
        command.ring = &voice.feed->ring;
    }
    free_ids.resize(free_ids.size() - 1);
    voice.client = p_client;
    voice.slot = p_slot;
    command.bus = p_client->bus;
    command.gain = float(Math::db_to_linear(slot.volume_db));
    command.rate = rate_of(slot, voice);
    command.pan = pan_of(p_client, slot);
    p_client->voices[p_slot] = command.voice;
    send(command);
    if (voice.feed) {
        pump(command.voice);
    }
}

void SfxMixer::stop(SfxMixerClient *p_client, int p_slot, int64_t p_now) {
    int id = p_client->voices[p_slot];
    if (id == -1) {
        return;
    }
    p_client->voices[p_slot] = -1;
    held[id].client = nullptr;
    SfxCommand command;
    command.type = SfxCommand::STOP;
    command.voice = id;
    command.at = p_now;
    send(command);
}

// Sends what the runtime changed up to its clock
void SfxMixer::flush(SfxMixerClient *p_client) {
    SfxPlaybackRuntime *runtime = p_client->runtime.ptr();
    LocalVector<Slot> &slots = runtime->get_slots();
    int64_t now = int64_t(Math::round(frame_of(p_client, 0.0)));
    // a value reached now was on its way since the last step
    int64_t since = MAX(p_client->flushed, now - STEP);
    for (uint32_t i = slots.size(); i < p_client->voices.size(); i++) {
        stop(p_client, i, now);
    }
    while (p_client->voices.size() < slots.size()) {
        p_client->voices.push_back(-1);
    }
    for (uint32_t i = 0; i < slots.size(); i++) {
        Slot &slot = slots[i];
        if (!slot.dirty) {
            continue;
        }
        int id = p_client->voices[i];
        bool again = id != -1 && (slot.dirty & SfxPlaybackRuntime::DIRTY_LOOP) && held[id].feed;
        if (slot.play_serial > slot.applied_play_serial || again) {
            slot.applied_play_serial = slot.play_serial;
            stop(p_client, i, now);
            if (slot.transport == SfxPlaybackRuntime::TRANSPORT_PLAY) {
                start(p_client, i, now);
            }
        } else if (slot.transport == SfxPlaybackRuntime::TRANSPORT_STOP) {
            stop(p_client, i, now);
        } else if (id != -1) {
            SfxCommand command;
            command.voice = id;
            if (slot.dirty & SfxPlaybackRuntime::DIRTY_GAIN) {
                command.type = SfxCommand::GAIN;
                command.at = since;
                command.ramp = MAX(int(now - since), 1);
                command.gain = float(Math::db_to_linear(slot.volume_db));
                send(command);
            }
            command.at = now;
            if (slot.dirty & SfxPlaybackRuntime::DIRTY_PITCH) {
                command.type = SfxCommand::RATE;
                command.rate = rate_of(slot, held[id]);
                send(command);
            }
            if (slot.dirty & SfxPlaybackRuntime::DIRTY_LOOP) {
                command.type = SfxCommand::RELEASE_LOOP;
                send(command);
            }
            if (slot.dirty & SfxPlaybackRuntime::DIRTY_SPATIAL) {
                command.type = SfxCommand::PAN;
                command.ramp = PAN_RAMP;
                command.pan = pan_of(p_client, slot);
                send(command);
            }
        }
        slot.dirty = 0;
    }
    p_client->flushed = now;
    if (runtime->consume_finished()) {
        p_client->finished_at = now;
    }
}

// --- 3D ----------------------------------------------------------------------------------------

SfxPan SfxMixer::pan_of(const SfxMixerClient *p_client, const Slot &p_slot) const {
    if (!p_client->spatial) {
        return SfxPan();
    }
    if (!p_client->listened) {
        return SfxPan{ 0.0f, 0.0f, true };
    }
    SfxAttenuation attenuation = p_client->attenuation;
    if (p_slot.spatial_override) {
        double project = attenuation.panning_strength;
        attenuation.model = p_slot.spatial_attenuation_model;
        attenuation.unit_size = p_slot.spatial_unit_size;
        attenuation.panning_strength = p_slot.spatial_panning_strength * project;
        attenuation.max_distance = p_slot.spatial_max_distance >= 0.0 ? p_slot.spatial_max_distance : attenuation.max_distance;
    }
    SfxPan pan = sfx_spatial_pan(attenuation, p_client->transform.xform(p_slot.spatial_override ? p_slot.spatial_position : Vector3()), p_client->listener);
    pan.low = MAX(p_client->low, p_client->high * 0.001f); // the highs are made out of it (SfxVoiceMixer::Shelf)
    pan.high = p_client->high;
    return pan;
}

void SfxMixer::update_pans(SfxMixerClient *p_client, int64_t p_now) {
    p_client->moved = false;
    LocalVector<Slot> &slots = p_client->runtime->get_slots();
    for (uint32_t i = 0; i < MIN(slots.size(), p_client->voices.size()); i++) {
        if (p_client->voices[i] == -1) {
            continue;
        }
        if (!Math::is_equal_approx(slots[i].doppler, p_client->doppler) && !p_client->cut) {
            advance(p_client, p_now);
            slots[i].apply_doppler(p_client->doppler, p_client->runtime->get_clock());
            p_client->awake = true;
        }
        if (p_client->voices[i] == -1) {
            continue; // the advance ended it
        }
        SfxCommand command;
        command.type = SfxCommand::PAN;
        command.voice = p_client->voices[i];
        command.at = p_now;
        command.ramp = PAN_RAMP;
        command.pan = pan_of(p_client, slots[i]);
        send(command);
    }
}

// --- Feeds -------------------------------------------------------------------------------------

// Voices that came back, commands that waited
void SfxMixer::collect() {
    int id;
    while (voices.pop_freed(id)) {
        held[id] = Held();
        free_ids.push_back(id);
    }
    uint32_t sent = 0;
    while (sent < backlog.size() && voices.push(backlog[sent])) {
        sent++;
    }
    for (uint32_t i = sent; sent > 0 && i < backlog.size(); i++) {
        backlog[i - sent] = backlog[i];
    }
    backlog.resize(backlog.size() - sent);
    LocalVector<uint64_t> gone;
    for (const KeyValue<uint64_t, std::weak_ptr<SfxSource>> &entry : sources) {
        if (entry.value.expired()) {
            gone.push_back(entry.key);
        }
    }
    for (uint64_t stream : gone) {
        sources.erase(stream);
    }
}

// The engine's resampler begins with the silence it is late by (sfx_source.cpp): dropped, a lap has no gap
void SfxMixer::Feed::seek(double p_position) {
    playback->start(p_position);
    mix(nullptr, SFX_RESAMPLER_DELAY);
}

int SfxMixer::Feed::mix(SfxStereo *r_frames, int p_frames) {
    PackedVector2Array mixed = playback->mix_audio(float(1.0 / AudioServer::get_singleton()->get_playback_speed_scale()), p_frames);
    const Vector2 *source = mixed.ptr();
    for (int64_t i = 0; r_frames && i < mixed.size(); i++) {
        r_frames[i] = SfxStereo{ float(source[i].x), float(source[i].y) };
    }
    return int(mixed.size());
}

// A region that loops, one lap after another
int SfxMixer::Feed::mix_laps(SfxStereo *r_frames, int p_frames) {
    int64_t fade = head.size();
    for (int done = 0; done < p_frames;) {
        int count = int(MIN(int64_t(p_frames - done), left));
        mix(r_frames + done, count);
        for (int i = 0; i < count; i++, left--) {
            if (left <= fade) {
                r_frames[done + i] = sfx_crossfade(r_frames[done + i], head[fade - left], float(fade - left) / float(fade));
            }
        }
        done += count;
        if (left <= 0) {
            seek(loop_begin);
            left = lap;
        }
    }
    return p_frames;
}

void SfxMixer::pump(int p_id) {
    Held &voice = held[p_id];
    Feed &feed = *voice.feed;
    uint64_t written = feed.ring.write.load(std::memory_order_relaxed);
    uint64_t read = feed.ring.read.load(std::memory_order_acquire);
    if (feed.ring.ended.load(std::memory_order_relaxed)) {
        // only the end of a stream that does not tell its length is news to the runtime
        if (voice.client && read + 1 >= written) {
            SfxMixerClient *client = voice.client;
            if (client->runtime->get_slots()[voice.slot].loop_end <= 0.0) {
                begin(client);
                if (voice.client == client) {
                    client->runtime->handle_slot_finished(voice.slot);
                    client->awake = true;
                }
            }
        }
        return;
    }
    constexpr int CHUNK = 512;
    while (written + CHUNK <= read + SfxRing::FRAMES - 4) {
        if (feed.generator.is_valid()) {
            // only what it has been given: past that it would come out as silence
            double ratio = double(Ref<AudioStreamGenerator>(voice.source->stream)->get_mix_rate()) / AudioServer::get_singleton()->get_mix_rate();
            if ((feed.generator_capacity - feed.generator->get_frames_available()) < CHUNK * ratio + 8) {
                break;
            }
        }
        SfxStereo frames[CHUNK];
        int mixed = feed.lap ? feed.mix_laps(frames, CHUNK) : feed.mix(frames, CHUNK);
        for (int i = 0; i < mixed; i++) {
            feed.ring.data[(written + i) % SfxRing::FRAMES] = frames[i];
        }
        written += mixed;
        feed.ring.write.store(written, std::memory_order_release);
        if (!feed.lap && (mixed < CHUNK || !feed.playback->is_playing())) {
            feed.ring.ended.store(true, std::memory_order_release);
            break;
        }
    }
}

// --- Alone -------------------------------------------------------------------------------------

void SfxMixer::add_runtime(const Ref<SfxPlaybackRuntime> &p_runtime) {
    ERR_FAIL_COND(p_runtime.is_null());
    get_bus("Master");
    own_clients.push_back(std::make_unique<SfxMixerClient>());
    own_clients.back()->runtime = p_runtime;
}

void SfxMixer::prepare_event(const Ref<SfxEvent> &p_event) {
    ERR_FAIL_COND(p_event.is_null());
    for (const std::unique_ptr<SfxMixerClient> &client : own_clients) {
        prepare(client.get(), p_event);
    }
}

PackedVector2Array SfxMixer::render(int p_frames, int p_block) {
    ERR_FAIL_COND_V(own_clients.empty() || p_block <= 0 || p_block > SfxVoiceMixer::MAX_BLOCK, PackedVector2Array());
    SfxLock lock;
    std::vector<SfxStereo> frames(MAX(p_frames, 0));
    for (int done = 0; done < p_frames; done += p_block) {
        int block = MIN(p_block, p_frames - done);
        for (const std::unique_ptr<SfxMixerClient> &client : own_clients) {
            begin(client.get());
            wake(client.get());
        }
        control_to(horizon(block));
        voices.pull(0, frames.data() + done, block, render_position);
    }
    PackedVector2Array result;
    result.resize(frames.size());
    for (size_t i = 0; i < frames.size(); i++) {
        result.set(i, Vector2(frames[i].left, frames[i].right));
    }
    return result;
}

Dictionary SfxMixer::get_stats() const {
    SfxLock lock;
    Dictionary stats;
    stats["clock"] = voices.get_clock();
    stats["voices"] = voices.playing.load();
    stats["audible"] = voices.audible.load();
    stats["late"] = voices.late.load();
    stats["underruns"] = voices.underruns.load();
    stats["held"] = ids_ready ? SfxVoiceMixer::MAX_VOICES - int(free_ids.size()) : 0;
    stats["refused"] = refused;
    stats["lookahead"] = double(MAX(reached - voices.get_clock(), int64_t(0))) / mix_rate;
    int64_t bytes = 0;
    for (const KeyValue<uint64_t, std::weak_ptr<SfxSource>> &entry : sources) {
        std::shared_ptr<SfxSource> source = entry.value.lock();
        bytes += source && source->pcm ? int64_t(source->pcm->samples.size() * sizeof(int16_t)) : 0;
    }
    stats["decoded_bytes"] = bytes;
    return stats;
}

Dictionary SfxMixer::get_spatial_pan(int p_model, double p_unit_size, double p_max_distance, double p_panning_strength, const Vector3 &p_position, const Transform3D &p_listener) {
    SfxPan pan = sfx_spatial_pan(SfxAttenuation{ p_model, p_unit_size, p_max_distance, p_panning_strength }, p_position, p_listener);
    Dictionary result;
    result["left"] = pan.left;
    result["right"] = pan.right;
    return result;
}

void SfxMixer::_bind_methods() {
    ClassDB::bind_method(D_METHOD("add_runtime", "runtime"), &SfxMixer::add_runtime);
    ClassDB::bind_method(D_METHOD("prepare_event", "event"), &SfxMixer::prepare_event);
    ClassDB::bind_method(D_METHOD("render", "frames", "block"), &SfxMixer::render, DEFVAL(512));
    ClassDB::bind_method(D_METHOD("configure", "mix_rate", "speed", "max_real_voices"), &SfxMixer::configure);
    ClassDB::bind_method(D_METHOD("set_decode_max_seconds", "seconds"), &SfxMixer::set_decode_max_seconds);
    ClassDB::bind_method(D_METHOD("get_stats"), &SfxMixer::get_stats);
    ClassDB::bind_static_method("SfxMixer", D_METHOD("get_spatial_pan", "model", "unit_size", "max_distance", "panning_strength", "position", "listener"), &SfxMixer::get_spatial_pan);
}

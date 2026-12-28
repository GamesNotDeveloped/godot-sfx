#pragma once

// The control half of the mixer. It advances the runtimes ahead of the audio, turns what their Slots
// say into commands with the frame they happen at (SfxVoiceMixer), and owns what the voices read:
// the decoded recordings, and the feeds that decode a long or generated stream while it plays.
//
// Everything here is called under SfxLock: by the control thread (GndSfxServer), and by the game's
// thread through GndSfxServer. For tests and tools it also works alone: add_runtime(), render().

#include "sfx_playback_runtime.hpp"
#include "sfx_spatial.hpp"

namespace godot {

// One player as the mixer sees it
struct SfxMixerClient {
    Ref<SfxPlaybackRuntime> runtime;
    int bus = 0;
    bool spatial = false;
    bool listened = false; // there is a listener; without one a 3D player is not heard
    SfxAttenuation attenuation;
    Transform3D transform, listener;
    float low = 1.0f, high = 1.0f; // how much what stands between the two lets through
    bool moved = true; // any of the above changed: the pans are worked out again
    double doppler = 1.0;
    int64_t finished_at = -1; // the frame its last voice ended at, until reported
    HashMap<uint64_t, std::shared_ptr<SfxSource>> sources; // keeps its bank's recordings decoded
    bool is_cut() const { return cut; }

private:
    friend class SfxMixer;
    bool active = false, awake = false, paused = false, cut = false;
    LocalVector<int> voices; // by slot; -1: none
    double base_clock = 0.0, base_frame = 0.0; // the runtime's time and the mixer's, tied together
    int64_t flushed = 0;
};

class SfxMixer : public RefCounted {
    GDCLASS(SfxMixer, RefCounted);

public:
    static constexpr int STEP = 256; // frames between two looks at what moves
    static constexpr int PAN_RAMP = 1024; // evens out positions that come once per frame of the game

    ~SfxMixer();
    SfxVoiceMixer &get_voices() { return voices; }

    void configure(double p_mix_rate, double p_speed, int p_max_real_voices);
    void set_lookahead(double p_seconds) { lookahead = p_seconds; }
    void set_decode_max_seconds(double p_seconds) { decode_max_seconds = p_seconds; }
    int get_bus(const StringName &p_name, bool *r_added = nullptr);

    void prepare(SfxMixerClient *p_client, const Ref<SfxEvent> &p_event);
    void forget_sources(); // recordings are decoded anew; what plays keeps its own
    // Before the runtime is touched: brings it to the moment what is done to it will be heard at
    void begin(SfxMixerClient *p_client);
    // After: there may be something to send
    void wake(SfxMixerClient *p_client) { p_client->awake = true; }
    void set_paused(SfxMixerClient *p_client, bool p_paused);
    void set_cut(SfxMixerClient *p_client, bool p_cut);
    void set_client_bus(SfxMixerClient *p_client, int p_bus);
    void remove(SfxMixerClient *p_client); // its voices stop
    bool is_active(const SfxMixerClient *p_client) const { return p_client->active; }

    void control(); // the control thread's turn

    // For tests and tools: a mixer of its own, no server and no thread
    void add_runtime(const Ref<SfxPlaybackRuntime> &p_runtime);
    void prepare_event(const Ref<SfxEvent> &p_event);
    PackedVector2Array render(int p_frames, int p_block = 512);
    Dictionary get_stats() const;
    static Dictionary get_spatial_pan(int p_model, double p_unit_size, double p_max_distance, double p_panning_strength, const Vector3 &p_position, const Transform3D &p_listener);

protected:
    static void _bind_methods();

private:
    // A stream decoded while it plays
    struct Feed {
        Ref<AudioStreamPlayback> playback;
        Ref<AudioStreamGeneratorPlayback> generator;
        int generator_capacity = 0;
        SfxRing ring;
        // a region that loops, in the mixer's frames: a lap (0: none), what is left of this one, and
        // what its end is mixed into
        int64_t lap = 0, left = 0;
        double loop_begin = 0.0;
        std::vector<SfxStereo> head;

        void seek(double p_position);
        int mix(SfxStereo *r_frames, int p_frames);
        int mix_laps(SfxStereo *r_frames, int p_frames);
    };
    struct Held { // what a voice id of the voice mixer holds on to until it comes back
        std::shared_ptr<SfxSource> source;
        std::unique_ptr<Feed> feed;
        SfxMixerClient *client = nullptr;
        int slot = -1;
    };

    SfxVoiceMixer voices;
    std::unique_ptr<Held[]> held{ new Held[SfxVoiceMixer::MAX_VOICES] };
    LocalVector<int> free_ids;
    bool ids_ready = false;
    LocalVector<SfxCommand> backlog; // what did not fit the queue
    LocalVector<SfxMixerClient *> clients;
    HashMap<uint64_t, std::weak_ptr<SfxSource>> sources; // by stream, one of each
    HashMap<StringName, int> bus_index;
    std::vector<std::unique_ptr<SfxMixerClient>> own_clients; // add_runtime()
    int64_t render_position = 0;
    uint32_t refused = 0;
    double mix_rate = 44100.0, speed = 1.0, lookahead = 0.0, decode_max_seconds = 10.0;

    int64_t reached = 0; // the horizon never goes back

    int64_t horizon(int p_ahead = 0);
    void control_to(int64_t p_horizon);
    double frame_of(const SfxMixerClient *p_client, double p_clock) const { return p_client->base_frame + (p_client->runtime->get_clock() - p_client->base_clock + p_clock) * mix_rate / speed; }
    void rebase(SfxMixerClient *p_client, int64_t p_frame);
    void advance(SfxMixerClient *p_client, int64_t p_horizon);
    void flush(SfxMixerClient *p_client);
    void start(SfxMixerClient *p_client, int p_slot, int64_t p_now);
    void stop(SfxMixerClient *p_client, int p_slot, int64_t p_now);
    void update_pans(SfxMixerClient *p_client, int64_t p_now);
    SfxPan pan_of(const SfxMixerClient *p_client, const SfxPlaybackRuntime::Slot &p_slot) const;
    double rate_of(const SfxPlaybackRuntime::Slot &p_slot, const Held &p_held) const;
    std::shared_ptr<SfxSource> find_source(const SfxMixerClient *p_client, const Ref<AudioStream> &p_stream) const;
    void send(const SfxCommand &p_command);
    void send_to_all(const SfxMixerClient *p_client, SfxCommand p_command);
    void collect();
    void pump(int p_id);
};

} // namespace godot

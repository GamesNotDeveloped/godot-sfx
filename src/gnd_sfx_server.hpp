#pragma once

// Plays every player of the game: the Engine singleton GndSfxServer, made as the library is loaded.
// It lives outside the scene tree; SfxPlayer and SfxPlayer3D are proxies of what it holds for them
// (GndSfxServer::Player), and tell it what changed: their calls, their place, whether they are paused.
//
// Three threads, one job each:
//   * the game's calls the players and, once per frame, the server's frame(): where the listeners
//     are, what stands in the way, who has finished;
//   * the control thread, the server's own, runs the players' runtimes gnd_sfx/lookahead_ms ahead of
//     the audio clock - not of the frames, so a hitch of the game does not move a sound - and
//     decodes the streams that are too long to be kept decoded;
//   * the engine's audio thread mixes (SfxVoiceMixer), pulling one SfxMixerStream per bus.
// The first two meet under SfxLock; the third never waits for anyone.

#include "sfx_mixer.hpp"
#include "sfx_occlusion_rays.hpp"

#include <godot_cpp/classes/box_shape3d.hpp>
#include <godot_cpp/classes/physics_shape_query_parameters3d.hpp>
#include <godot_cpp/classes/thread.hpp>

namespace godot {

class AudioStreamPlayer;
class Camera3D;
class Node3D;
class Viewport;

class GndSfxServer : public Object {
    GDCLASS(GndSfxServer, Object);

public:
    // A player as the server holds it
    struct Player : public SfxMixerClient {
        ObjectID node; // told when its sound is over
        ObjectID viewport; // whose listener hears it and whose world it is in; none out of the tree
        bool live = false; // in the server's list
        bool forced_cut = false, distance_cut = false; // the `cut` property; beyond gnd_sfx/hard_cut_distance
        bool hard_cut = true;
        double distance = 0.0; // to its listener, a frame ago
        double occlusion_radius = 1.0; // how big the sound is to what stands in its way
        double occluded = 0.0; // the share of it hidden from its listener, 0..1
        uint64_t occluded_at = 0; // ms, the last look
    };

private:
    Ref<SfxMixer> mixer;
    Ref<Thread> thread;
    std::atomic<bool> running{ false };
    LocalVector<Player *> live; // the players with something to do
    LocalVector<AudioStreamPlayer *> outputs; // by the mixer's bus: the engine's way in (SfxMixerStream)
    ObjectID master_output; // the first of them
    struct OcclusionListener {
        ObjectID node;
        Vector3 position;
        SfxOcclusionRays rays;
    };
    HashMap<uint64_t, OcclusionListener> occlusion_listeners; // by viewport, the current one
    uint64_t frame_at = 0;
    Ref<BoxShape3D> way_box; // from a sound to its occlusion listener
    Ref<PhysicsShapeQueryParameters3D> way_query;
    uint32_t occlusion_turn = 0; // whose turn it is to be looked at, in `live`
    int max_real_voices = 128;
    double panning_strength = 0.5;
    bool doppler = false, occlusion = false, physics_apart = false; // physics on a thread of its own answers in its turn only
    int occlusion_mask = 1;
    double hard_cut_distance = 1000.0, hard_cut_interval = 5.0, hard_cut_elapsed = 0.0, hard_cut_jump = 100.0;
    // the camera of the last distance check and where it stood
    ObjectID hard_cut_camera;
    Vector3 hard_cut_position;

    void run();
    void read_settings();
    void physics_frame();
    int get_bus(const StringName &p_name);
    void place(Player *p_player, double p_delta);
    bool occlude(Player *p_player); // whether it was time to look
    void update_cut(Player *p_player);
    void check_hard_cuts(double p_delta);

protected:
    static void _bind_methods();

public:
    static constexpr const char *HARD_CUT_DISTANCE_SETTING = "gnd_sfx/hard_cut_distance";
    static constexpr const char *HARD_CUT_CHECK_INTERVAL_SETTING = "gnd_sfx/hard_cut_check_interval";
    static constexpr const char *HARD_CUT_CHECK_DISTANCE_SETTING = "gnd_sfx/hard_cut_check_distance";
    static constexpr const char *LOOKAHEAD_SETTING = "gnd_sfx/lookahead_ms";
    static constexpr const char *DECODE_MAX_SETTING = "gnd_sfx/decode_max_seconds";
    static constexpr const char *MAX_REAL_VOICES_SETTING = "gnd_sfx/max_real_voices";
    static constexpr const char *DOPPLER_SETTING = "gnd_sfx/doppler";
    static constexpr const char *OCCLUSION_SETTING = "gnd_sfx/occlusion";
    static constexpr const char *OCCLUSION_MASK_SETTING = "gnd_sfx/occlusion_mask";
    static constexpr uint64_t OCCLUSION_INTERVAL = 100; // ms between two looks
    static constexpr double OCCLUSION_TIME = 0.15; // s from clear to behind a wall
    static constexpr const char *SINGLETON = "GndSfxServer";

    static void register_settings();
    static GndSfxServer *get_singleton();

    GndSfxServer();

    // The engine's main loop (register_types.cpp)
    void start();
    void frame();
    void stop();

    // The players' side
    Player *create_player(Node *p_node);
    void free_player(Player *p_player);
    void begin(Player *p_player); // before its runtime is touched, under SfxLock
    void set_player_viewport(Player *p_player, Viewport *p_viewport);
    void set_player_paused(Player *p_player, bool p_paused);
    void set_player_bus(Player *p_player, const StringName &p_bus);
    void set_player_transform(Player *p_player, const Transform3D &p_transform);
    void set_player_attenuation(Player *p_player, SfxAttenuation p_attenuation);
    void set_player_cut(Player *p_player, bool p_cut);
    void check_hard_cut(Player *p_player, Camera3D *p_camera = nullptr);
    // Its viewport's players are looked for from here (SfxOcclusionListener3D)
    void set_occlusion_listener(const Viewport *p_viewport, const Node *p_node, const Vector3 &p_position, const SfxOcclusionRays &p_rays);
    void clear_occlusion_listener(const Viewport *p_viewport, const Node *p_node);
    bool is_occlusion_listener(const Viewport *p_viewport, const Node *p_node) const;
    SfxMixer *get_mixer() const { return mixer.ptr(); }

    void wait_for_tick();
    Dictionary get_stats() const { return mixer->get_stats(); }
};

} // namespace godot

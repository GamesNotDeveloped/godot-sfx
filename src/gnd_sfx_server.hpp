#pragma once

// Plays every player of the game: the Engine singleton GndSfxServer, made as the library is loaded.
// It lives outside the scene tree and holds the players, the occluders and the occlusion listeners, each
// by its RID: <what>_create(), <what>_free(), <what>_set_*(). No node is needed; SfxPlayer, SfxPlayer3D,
// SfxOccluder3D and SfxOcclusionListener3D are proxies that make one each and call the same methods.
//
// Three threads, one job each:
//   * the game's calls the players and, once per frame, the server's frame(): where the listeners
//     are, what stands in the way, who has finished;
//   * the control thread, the server's own, runs the players' runtimes gnd_sfx/lookahead_ms ahead of
//     the audio clock - not of the frames, so a hitch of the game does not move a sound - and
//     decodes the streams that are too long to be kept decoded;
//   * the engine's audio thread mixes (SfxVoiceMixer), pulling one SfxMixerStream per bus.
// The first two meet under SfxLock; the third never waits for anyone.
// A web build without threads has the one: the output asks for the control thread's turn before it mixes.

#include "sfx_mixer.hpp"
#include "sfx_occluder.hpp"
#include "sfx_occlusion_rays.hpp"

#include <godot_cpp/classes/thread.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/templates/rid_owner.hpp>

namespace godot {

class AudioStreamPlayer;
class Camera3D;
class Viewport;

class GndSfxServer : public Object {
    GDCLASS(GndSfxServer, Object);

public:
    enum PlayerParam {
        PLAYER_PARAM_ATTENUATION_MODEL,
        PLAYER_PARAM_UNIT_SIZE,
        PLAYER_PARAM_MAX_DISTANCE,
        PLAYER_PARAM_PANNING_STRENGTH,
        PLAYER_PARAM_HARD_CUT_ENABLED,
        PLAYER_PARAM_OCCLUSION_ENABLED,
        PLAYER_PARAM_OCCLUSION_RADIUS,
    };
    enum OcclusionListenerParam {
        OCCLUSION_LISTENER_PARAM_MODE,
        OCCLUSION_LISTENER_PARAM_RAY_COUNT,
        OCCLUSION_LISTENER_PARAM_SHAPE,
        OCCLUSION_LISTENER_PARAM_DISC_NORMAL,
        OCCLUSION_LISTENER_PARAM_ARC,
        OCCLUSION_LISTENER_PARAM_ARC_DIRECTION,
    };

private:
    struct Player : public SfxMixerClient {
        Ref<SfxBank> bank;
        int max_tracks = 4;
        StringName bus_name = "Master";
        double panning_strength = 1.0; // attenuation has it times the project's
        Callable finished; // called when its sound is over
        ObjectID viewport; // whose listener hears it and whose world it is in; none: a 3D one is not heard
        bool live = false; // in the server's list
        bool forced_cut = false, distance_cut = false; // the `cut` property; beyond gnd_sfx/hard_cut_distance
        bool hard_cut = true;
        double distance = 0.0; // to its listener, a frame ago
        double occlusion_radius = 1.0; // how big the sound is to what stands in its way
        bool occlusion_enabled = true;
        float low_goal = 1.0f, high_goal = 1.0f; // what the last look found; `low` and `high` ease towards it
        uint64_t occluded_at = 0; // ms, the last look
    };

    // Around everything done to a player's runtime: the lock, the runtime brought to now, the mixer told
    struct Access {
        SfxLock lock;
        GndSfxServer *server;
        Player *player;
        Access(GndSfxServer *p_server, const RID &p_player);
        ~Access();
    };

    Ref<SfxMixer> mixer;
    Ref<Thread> thread;
    std::atomic<bool> running{ false };
    RID_PtrOwner<Player> player_owner;
    List<RID> owned_players();
    LocalVector<Player *> live; // the players with something to do
    LocalVector<AudioStreamPlayer *> outputs; // by the mixer's bus: the engine's way in (SfxMixerStream)
    ObjectID master_output; // the first of them
    struct OcclusionListener {
        ObjectID viewport, world;
        bool current = false; // without a viewport: to be, once it has one
        Vector3 position;
        SfxOcclusionRays rays;
    };
    RID_PtrOwner<OcclusionListener> occlusion_listener_owner;
    HashMap<uint64_t, OcclusionListener *> occlusion_listeners; // by viewport, the current one
    uint64_t frame_at = 0;
    RID_PtrOwner<SfxOccluder> occluder_owner;
    LocalVector<SfxOccluder *> occluders; // all of the owner's
    void occluder_shape_changed(uint64_t p_shape);
    void follow_shape(const Ref<Shape3D> &p_shape, bool p_follow);
    // Of one look: the occluders near the sound's way, and which of their triangles are
    struct Near {
        const SfxOccluder *occluder;
        uint32_t begin, end;
    };
    LocalVector<Near> near;
    LocalVector<Vector3> near_triangles;
    uint32_t occlusion_turn = 0; // whose turn it is to be looked at, in `live`
    int max_real_voices = 128;
    double panning_strength = 0.5;
    bool doppler = false, occlusion = false;
    double transmission_low = 0.5, transmission_high = 0.1; // of an occluder without a material
    double hard_cut_distance = 1000.0, hard_cut_interval = 5.0, hard_cut_elapsed = 0.0, hard_cut_jump = 100.0;
    // the camera of the last distance check and where it stood
    ObjectID hard_cut_camera;
    Vector3 hard_cut_position;

    void run();
    void read_settings();
    int get_bus(const StringName &p_name);
    void place(Player *p_player, double p_delta);
    void look_around(); // the control thread's turn of the occlusion
    bool occlude(Player *p_player); // whether it was time to look
    void find_near(const ObjectID &p_world, const AABB &p_region);
    bool passes(const Vector3 &p_from, const Vector3 &p_to, bool p_through, double &r_low, double &r_high) const; // false: something is in the way
    void begin(Player *p_player); // before its runtime is touched, under SfxLock
    void prepare_bank(Player *p_player);
    void set_bus(Player *p_player);
    void set_attenuation(Player *p_player);
    void update_cut(Player *p_player);
    void check_hard_cut(Player *p_player, Camera3D *p_camera = nullptr);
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
    static constexpr const char *TRANSMISSION_LOW_SETTING = "gnd_sfx/occlusion_transmission_low";
    static constexpr const char *TRANSMISSION_HIGH_SETTING = "gnd_sfx/occlusion_transmission_high";
    static constexpr int POLL = 2; // ms between two turns of the control thread
    static constexpr uint64_t OCCLUSION_INTERVAL = 100; // ms between two looks
    static constexpr double OCCLUSION_TIME = 0.15; // s from clear to behind a wall
    static constexpr const char *SINGLETON = "GndSfxServer";

    static void register_settings();
    static GndSfxServer *get_singleton();

    GndSfxServer();

    // The engine's main loop (register_types.cpp)
    void start();
    void frame();
    void turn(); // of the control thread; without threads (a web build) the output asks for it before it mixes
    void stop();

    // A player of a bank. It is heard straight through until it is given a place (player_set_transform),
    // then from there by the listener of its viewport
    RID player_create();
    void player_free(const RID &p_player);
    void player_set_bank(const RID &p_player, const Ref<SfxBank> &p_bank);
    Ref<SfxBank> player_get_bank(const RID &p_player);
    void player_set_max_tracks(const RID &p_player, int p_max_tracks);
    int player_get_max_tracks(const RID &p_player);
    void player_set_bus(const RID &p_player, const StringName &p_bus);
    StringName player_get_bus(const RID &p_player);
    void player_set_viewport(const RID &p_player, Viewport *p_viewport);
    void player_set_transform(const RID &p_player, const Transform3D &p_transform);
    void player_set_param(const RID &p_player, PlayerParam p_param, double p_value);
    double player_get_param(const RID &p_player, PlayerParam p_param);
    void player_set_paused(const RID &p_player, bool p_paused);
    void player_set_cut(const RID &p_player, bool p_cut);
    bool player_get_cut(const RID &p_player);
    void player_check_hard_cut(const RID &p_player, Camera3D *p_camera = nullptr);
    void player_set_finished_callback(const RID &p_player, const Callable &p_callback);
    void player_sync(const RID &p_player, bool p_rebuild = false); // the bank's contents changed
    void player_play(const RID &p_player, const StringName &p_event, const Variant &p_offset_or_parameters = Variant(), const Dictionary &p_parameters = Dictionary());
    void player_stop(const RID &p_player, const Variant &p_event_or_immediate = Variant(), bool p_immediate = false);
    void player_clear(const RID &p_player);
    bool player_is_playing(const RID &p_player, const StringName &p_event);
    void player_seek(const RID &p_player, const StringName &p_event, double p_offset);
    void player_modulate(const RID &p_player, const StringName &p_event, const Dictionary &p_parameters);
    void player_play_automation(const RID &p_player, const StringName &p_event, const StringName &p_automation, double p_value = 0.0, bool p_restart = false);
    void player_stop_automation(const RID &p_player, const StringName &p_event, const StringName &p_automation, bool p_immediate = false);
    void player_set_parameter(const RID &p_player, const StringName &p_name, double p_value);
    void player_set_parameters(const RID &p_player, const Dictionary &p_parameters);
    void player_set_parameter_values(const RID &p_player, const PackedFloat64Array &p_values);
    double player_get_parameter(const RID &p_player, const StringName &p_name);
    bool player_has_parameter(const RID &p_player, const StringName &p_name);
    Dictionary player_get_event_visualization_state(const RID &p_player, const StringName &p_event);

    // Where the players of its viewport are looked for from, while it is the current one
    RID occlusion_listener_create();
    void occlusion_listener_free(const RID &p_listener);
    void occlusion_listener_set_viewport(const RID &p_listener, Viewport *p_viewport);
    void occlusion_listener_set_position(const RID &p_listener, const Vector3 &p_position);
    void occlusion_listener_set_current(const RID &p_listener, bool p_current);
    bool occlusion_listener_is_current(const RID &p_listener);
    void occlusion_listener_set_param(const RID &p_listener, OcclusionListenerParam p_param, const Variant &p_value);
    Variant occlusion_listener_get_param(const RID &p_listener, OcclusionListenerParam p_param);

    // What stands in the way of the sounds, no node needed. It counts once it has a world and a shape,
    // and a shape that changes is followed; the shape may be shared
    RID occluder_create();
    void occluder_free(const RID &p_occluder);
    void occluder_set_enabled(const RID &p_occluder, bool p_enabled); // off: as if it were not there
    bool occluder_is_enabled(const RID &p_occluder);
    void occluder_set_world(const RID &p_occluder, const Ref<World3D> &p_world);
    void occluder_set_transform(const RID &p_occluder, const Transform3D &p_transform);
    void occluder_set_shape(const RID &p_occluder, const Ref<Shape3D> &p_shape);
    Ref<Shape3D> occluder_get_shape(const RID &p_occluder);
    void occluder_set_material(const RID &p_occluder, const Ref<SfxOccluderMaterial> &p_material);
    Ref<SfxOccluderMaterial> occluder_get_material(const RID &p_occluder);

    void recordings_reload();
    void wait_for_tick();
    Dictionary get_stats() const { return mixer->get_stats(); }
};

} // namespace godot

VARIANT_ENUM_CAST(GndSfxServer::PlayerParam);
VARIANT_ENUM_CAST(GndSfxServer::OcclusionListenerParam);

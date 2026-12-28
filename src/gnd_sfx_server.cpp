#include "gnd_sfx_server.hpp"

#include "sfx_mixer_stream.hpp"

#include <godot_cpp/classes/audio_listener3d.hpp>
#include <godot_cpp/classes/audio_server.hpp>
#include <godot_cpp/classes/audio_stream_player.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/classes/world3d.hpp>

using namespace godot;

static bool editor() {
    return Engine::get_singleton()->is_editor_hint();
}

void GndSfxServer::register_settings() {
    ProjectSettings *settings = ProjectSettings::get_singleton();
    auto define = [settings](const String &p_name, const Variant &p_default, const String &p_hint, PropertyHint p_hint_type = PROPERTY_HINT_RANGE) {
        if (!settings->has_setting(p_name)) {
            settings->set_setting(p_name, p_default);
        }
        settings->set_initial_value(p_name, p_default);
        Dictionary info;
        info["name"] = p_name;
        info["type"] = p_default.get_type();
        info["hint"] = p_hint_type;
        info["hint_string"] = p_hint;
        settings->add_property_info(info);
    };
    define(HARD_CUT_DISTANCE_SETTING, 1000.0, "0,10000,10,or_greater");
    define(HARD_CUT_CHECK_INTERVAL_SETTING, 5.0, "0.5,60,0.5,or_greater");
    define(HARD_CUT_CHECK_DISTANCE_SETTING, 100.0, "1,1000,1,or_greater");
    define(LOOKAHEAD_SETTING, 20.0, "5,200,1,suffix:ms");
    define(DECODE_MAX_SETTING, 10.0, "0,120,0.5,or_greater,suffix:s");
    define(MAX_REAL_VOICES_SETTING, 128, "8,1024,1");
    define(DOPPLER_SETTING, false, "", PROPERTY_HINT_NONE);
    define(OCCLUSION_SETTING, false, "", PROPERTY_HINT_NONE);
    define(TRANSMISSION_LOW_SETTING, 0.5, "0,1,0.01");
    define(TRANSMISSION_HIGH_SETTING, 0.1, "0,1,0.01");
}

GndSfxServer *GndSfxServer::get_singleton() {
    return Object::cast_to<GndSfxServer>(Engine::get_singleton()->get_singleton(SINGLETON));
}

GndSfxServer::GndSfxServer() {
    mixer.instantiate();
    read_settings();
}

List<RID> GndSfxServer::owned_players() {
    List<RID> players;
    player_owner.get_owned_list(&players);
    return players;
}

void GndSfxServer::read_settings() {
    SfxLock lock;
    ProjectSettings *settings = ProjectSettings::get_singleton();
    hard_cut_distance = settings->get_setting(HARD_CUT_DISTANCE_SETTING);
    hard_cut_interval = settings->get_setting(HARD_CUT_CHECK_INTERVAL_SETTING);
    hard_cut_jump = settings->get_setting(HARD_CUT_CHECK_DISTANCE_SETTING);
    max_real_voices = settings->get_setting(MAX_REAL_VOICES_SETTING);
    doppler = settings->get_setting(DOPPLER_SETTING);
    occlusion = !editor() && bool(settings->get_setting(OCCLUSION_SETTING));
    transmission_low = settings->get_setting(TRANSMISSION_LOW_SETTING);
    transmission_high = settings->get_setting(TRANSMISSION_HIGH_SETTING);
    panning_strength = settings->get_setting("audio/general/3d_panning_strength", 0.5);
    mixer->set_lookahead(double(settings->get_setting(LOOKAHEAD_SETTING)) / 1000.0);
    mixer->set_decode_max_seconds(settings->get_setting(DECODE_MAX_SETTING));
    for (const RID &player : owned_players()) {
        set_attenuation(player_owner.get_or_null(player));
    }
}

// --- Main loop ---------------------------------------------------------------------------------

void GndSfxServer::start() {
    ProjectSettings::get_singleton()->connect("settings_changed", callable_mp(this, &GndSfxServer::read_settings));
    SceneTree *tree = Object::cast_to<SceneTree>(Engine::get_singleton()->get_main_loop());
    if (!tree) {
        return; // a tool of the engine, no game
    }
    get_bus("Master");
    running = true;
    for (const RID &player : owned_players()) { // made before the engine was up
        set_bus(player_owner.get_or_null(player));
    }
#ifdef THREADS_ENABLED
    thread.instantiate();
    thread->start(callable_mp(this, &GndSfxServer::run), Thread::PRIORITY_HIGH);
#endif
}

void GndSfxServer::stop() {
    if (!running) {
        return;
    }
    running = false;
#ifdef THREADS_ENABLED
    thread->wait_to_finish();
    thread.unref();
#endif
    ProjectSettings::get_singleton()->disconnect("settings_changed", callable_mp(this, &GndSfxServer::read_settings));
    if (Object *master = ObjectDB::get_instance(master_output)) { // else gone with the scene tree
        memdelete(master); // and the others with it
    }
    outputs.clear();
    // the audio thread's next turn lets go of their streams; nothing else waits for it
    float burst = mixer->get_voices().burst.load();
    OS::get_singleton()->delay_usec(int32_t((burst > 0.0f ? burst : 4096.0f) * 1.2e6 / AudioServer::get_singleton()->get_mix_rate()) + 5000);
}

// The control thread
void GndSfxServer::run() {
    while (running) {
        turn();
        OS::get_singleton()->delay_usec(POLL * 1000);
    }
}

void GndSfxServer::turn() {
    SfxLock lock;
    if (running) {
        mixer->control();
        look_around();
    }
}

// Once per frame of the game, after every node's _process
void GndSfxServer::frame() {
    if (!running) {
        return;
    }
    uint64_t now = Time::get_singleton()->get_ticks_usec();
    double delta = MIN(double(now - frame_at) / 1e6, 0.25);
    frame_at = now;
    LocalVector<Callable> finished;
    {
        SfxLock lock;
        AudioServer *audio = AudioServer::get_singleton();
        mixer->configure(audio->get_mix_rate(), audio->get_playback_speed_scale(), max_real_voices);
        int64_t heard = mixer->get_voices().get_clock();
        for (uint32_t i = 0; i < live.size();) {
            Player *player = live[i];
            place(player, delta);
            if (player->finished_at >= 0 && heard >= player->finished_at) {
                player->finished_at = -1;
                if (player->runtime->is_idle()) { // else something else has begun meanwhile
                    finished.push_back(player->finished);
                }
            }
            if (!mixer->is_active(player) && player->finished_at < 0) {
                player->live = false;
                live.remove_at(i);
            } else {
                i++;
            }
        }
    }
    for (AudioStreamPlayer *output : outputs) {
        if (!output->is_playing()) {
            output->play();
        }
    }
    for (const Callable &callback : finished) { // which may free players
        if (callback.is_valid()) {
            callback.call();
        }
    }
    if (!editor()) {
        check_hard_cuts(delta);
    }
}

// As many looks as keep everyone's turn at OCCLUSION_INTERVAL, not all of them at once
void GndSfxServer::look_around() {
    int looks = int(live.size()) * POLL / int(OCCLUSION_INTERVAL) + 1;
    for (uint32_t i = 0; occlusion && looks > 0 && i < live.size(); i++) {
        occlusion_turn = (occlusion_turn + 1) % live.size();
        looks -= occlude(live[occlusion_turn]);
    }
}

// The recordings themselves have changed (imported again): they are decoded anew
void GndSfxServer::recordings_reload() {
    List<RID> players = owned_players();
    {
        SfxLock lock;
        mixer->forget_sources();
        for (const RID &player : players) {
            player_owner.get_or_null(player)->sources.clear();
        }
    }
    for (const RID &player : players) {
        prepare_bank(player_owner.get_or_null(player));
    }
}

// Returns once no tick is running
void GndSfxServer::wait_for_tick() {
    SfxLock lock;
}

// The mixer's index of a bus, its output made the first time it is asked for. The first, Master's,
// hangs on the root itself, the others on it: a scene being made ready does not let the root take more
int GndSfxServer::get_bus(const StringName &p_name) {
    bool added = false;
    int index = mixer->get_bus(p_name, &added);
    if (added) {
        Ref<SfxMixerStream> stream;
        stream.instantiate();
        stream->mixer = mixer;
        stream->bus = index;
        AudioStreamPlayer *output = memnew(AudioStreamPlayer);
        output->set_process_mode(Node::PROCESS_MODE_ALWAYS);
        output->set_stream(stream);
        output->set_bus(p_name);
        output->set_playback_type(AudioServer::PLAYBACK_TYPE_STREAM); // on the web the default is the browser's samples
        SceneTree *tree = Object::cast_to<SceneTree>(Engine::get_singleton()->get_main_loop());
        Node *parent = outputs.is_empty() ? static_cast<Node *>(tree->get_root()) : outputs[0];
        parent->add_child(output, false, Node::INTERNAL_MODE_BACK);
        master_output = outputs.is_empty() ? ObjectID(output->get_instance_id()) : master_output;
        outputs.push_back(output);
        if (output->is_inside_tree()) {
            output->play();
        }
    }
    return index;
}

// --- Players -----------------------------------------------------------------------------------

GndSfxServer::Access::Access(GndSfxServer *p_server, const RID &p_player) :
        server(p_server), player(p_server->player_owner.get_or_null(p_player)) {
    if (player) {
        server->begin(player);
    }
}

GndSfxServer::Access::~Access() {
    if (player) {
        server->mixer->wake(player);
    }
}

void GndSfxServer::begin(Player *p_player) {
    if (!p_player->live) {
        p_player->live = true;
        live.push_back(p_player);
        place(p_player, 0.0);
    }
    mixer->begin(p_player);
}

// The bank's recordings are decoded here, on the main thread, before anything asks for them
void GndSfxServer::prepare_bank(Player *p_player) {
    for (uint32_t i = 0; p_player->bank.is_valid() && i < p_player->bank->events.items.size(); i++) {
        if (p_player->bank->events.items[i].is_valid()) {
            mixer->prepare(p_player, p_player->bank->events.items[i]);
        }
    }
}

void GndSfxServer::set_bus(Player *p_player) {
    if (running) {
        mixer->set_client_bus(p_player, get_bus(p_player->bus_name));
    }
}

void GndSfxServer::set_attenuation(Player *p_player) {
    p_player->attenuation.panning_strength = p_player->panning_strength * panning_strength;
    p_player->moved = true;
}

RID GndSfxServer::player_create() {
    SfxLock lock;
    Player *player = memnew(Player);
    player->runtime.instantiate();
    player->runtime->set_triggers_enabled(!editor());
    player->runtime->set_slot_capacity(player->max_tracks);
    set_attenuation(player);
    set_bus(player);
    return player_owner.make_rid(player);
}

void GndSfxServer::player_free(const RID &p_player) {
    SfxLock lock;
    Player *player = player_owner.get_or_null(p_player);
    ERR_FAIL_NULL(player);
    mixer->remove(player);
    if (player->live) {
        live.erase(player);
    }
    player_owner.free(p_player);
    memdelete(player);
}

void GndSfxServer::player_set_bank(const RID &p_player, const Ref<SfxBank> &p_bank) {
    {
        Access access(this, p_player);
        ERR_FAIL_NULL(access.player);
        access.player->bank = p_bank;
        access.player->runtime->set_bank(p_bank);
        access.player->sources.clear();
    }
    prepare_bank(player_owner.get_or_null(p_player));
}

Ref<SfxBank> GndSfxServer::player_get_bank(const RID &p_player) {
    SfxLock lock;
    Player *player = player_owner.get_or_null(p_player);
    ERR_FAIL_NULL_V(player, Ref<SfxBank>());
    return player->bank;
}

void GndSfxServer::player_set_max_tracks(const RID &p_player, int p_max_tracks) {
    {
        SfxLock lock;
        Player *player = player_owner.get_or_null(p_player);
        ERR_FAIL_NULL(player);
        player->max_tracks = p_max_tracks;
    }
    player_sync(p_player, true);
}

int GndSfxServer::player_get_max_tracks(const RID &p_player) {
    SfxLock lock;
    Player *player = player_owner.get_or_null(p_player);
    ERR_FAIL_NULL_V(player, 0);
    return player->max_tracks;
}

void GndSfxServer::player_set_bus(const RID &p_player, const StringName &p_bus) {
    SfxLock lock;
    Player *player = player_owner.get_or_null(p_player);
    ERR_FAIL_NULL(player);
    player->bus_name = p_bus;
    set_bus(player);
}

StringName GndSfxServer::player_get_bus(const RID &p_player) {
    SfxLock lock;
    Player *player = player_owner.get_or_null(p_player);
    ERR_FAIL_NULL_V(player, StringName());
    return player->bus_name;
}

void GndSfxServer::player_set_viewport(const RID &p_player, Viewport *p_viewport) {
    SfxLock lock;
    Player *player = player_owner.get_or_null(p_player);
    ERR_FAIL_NULL(player);
    player->viewport = p_viewport ? ObjectID(p_viewport->get_instance_id()) : ObjectID();
    place(player, 0.0);
}

void GndSfxServer::player_set_transform(const RID &p_player, const Transform3D &p_transform) {
    SfxLock lock;
    Player *player = player_owner.get_or_null(p_player);
    ERR_FAIL_NULL(player);
    player->spatial = player->moved = true;
    player->transform = p_transform;
}

void GndSfxServer::player_set_param(const RID &p_player, PlayerParam p_param, double p_value) {
    SfxLock lock;
    Player *player = player_owner.get_or_null(p_player);
    ERR_FAIL_NULL(player);
    switch (p_param) {
        case PLAYER_PARAM_ATTENUATION_MODEL:
            player->attenuation.model = int(p_value);
            break;
        case PLAYER_PARAM_UNIT_SIZE:
            player->attenuation.unit_size = p_value;
            break;
        case PLAYER_PARAM_MAX_DISTANCE:
            player->attenuation.max_distance = p_value;
            break;
        case PLAYER_PARAM_PANNING_STRENGTH:
            player->panning_strength = p_value;
            break;
        case PLAYER_PARAM_HARD_CUT_ENABLED:
            player->hard_cut = p_value > 0.0;
            player->distance_cut = player->distance_cut && player->hard_cut;
            update_cut(player);
            break;
        case PLAYER_PARAM_OCCLUSION_ENABLED:
            player->occlusion_enabled = p_value > 0.0;
            break;
        case PLAYER_PARAM_OCCLUSION_RADIUS:
            player->occlusion_radius = MAX(p_value, 0.0);
            break;
    }
    set_attenuation(player);
}

double GndSfxServer::player_get_param(const RID &p_player, PlayerParam p_param) {
    SfxLock lock;
    Player *player = player_owner.get_or_null(p_player);
    ERR_FAIL_NULL_V(player, 0.0);
    switch (p_param) {
        case PLAYER_PARAM_ATTENUATION_MODEL:
            return player->attenuation.model;
        case PLAYER_PARAM_UNIT_SIZE:
            return player->attenuation.unit_size;
        case PLAYER_PARAM_MAX_DISTANCE:
            return player->attenuation.max_distance;
        case PLAYER_PARAM_PANNING_STRENGTH:
            return player->panning_strength;
        case PLAYER_PARAM_HARD_CUT_ENABLED:
            return player->hard_cut;
        case PLAYER_PARAM_OCCLUSION_ENABLED:
            return player->occlusion_enabled;
        case PLAYER_PARAM_OCCLUSION_RADIUS:
            return player->occlusion_radius;
    }
    return 0.0;
}

void GndSfxServer::player_set_paused(const RID &p_player, bool p_paused) {
    SfxLock lock;
    Player *player = player_owner.get_or_null(p_player);
    ERR_FAIL_NULL(player);
    mixer->set_paused(player, p_paused);
}

void GndSfxServer::player_set_cut(const RID &p_player, bool p_cut) {
    SfxLock lock;
    Player *player = player_owner.get_or_null(p_player);
    ERR_FAIL_NULL(player);
    player->forced_cut = p_cut;
    update_cut(player);
}

bool GndSfxServer::player_get_cut(const RID &p_player) {
    SfxLock lock;
    Player *player = player_owner.get_or_null(p_player);
    ERR_FAIL_NULL_V(player, false);
    return player->forced_cut;
}

void GndSfxServer::player_check_hard_cut(const RID &p_player, Camera3D *p_camera) {
    SfxLock lock;
    Player *player = player_owner.get_or_null(p_player);
    ERR_FAIL_NULL(player);
    check_hard_cut(player, p_camera);
}

void GndSfxServer::player_set_finished_callback(const RID &p_player, const Callable &p_callback) {
    SfxLock lock;
    Player *player = player_owner.get_or_null(p_player);
    ERR_FAIL_NULL(player);
    player->finished = p_callback;
}

void GndSfxServer::player_sync(const RID &p_player, bool p_rebuild) {
    Player *player = player_owner.get_or_null(p_player);
    ERR_FAIL_NULL(player);
    prepare_bank(player);
    Access access(this, p_player);
    if (p_rebuild) {
        player->runtime->clear();
        player->runtime->release_slots();
    }
    player->runtime->set_slot_capacity(player->max_tracks);
}

void GndSfxServer::player_play(const RID &p_player, const StringName &p_event, const Variant &p_offset_or_parameters, const Dictionary &p_parameters) {
    Player *player = player_owner.get_or_null(p_player);
    ERR_FAIL_NULL(player);
    check_hard_cut(player);
    Ref<SfxEvent> event = player->bank.is_valid() ? player->bank->get_event(p_event) : Ref<SfxEvent>();
    if (event.is_null() || player->is_cut()) {
        return;
    }
    mixer->prepare(player, event); // a clip may have got another stream meanwhile
    Access access(this, p_player);
    bool dictionary = p_offset_or_parameters.get_type() == Variant::DICTIONARY;
    double offset = !dictionary && p_offset_or_parameters.booleanize() ? double(p_offset_or_parameters) : 0.0;
    player->runtime->play(event, offset, dictionary ? Dictionary(p_offset_or_parameters) : p_parameters);
}

void GndSfxServer::player_stop(const RID &p_player, const Variant &p_event_or_immediate, bool p_immediate) {
    Access access(this, p_player);
    ERR_FAIL_NULL(access.player);
    access.player->runtime->stop(p_event_or_immediate, p_immediate);
}

void GndSfxServer::player_clear(const RID &p_player) {
    Access access(this, p_player);
    ERR_FAIL_NULL(access.player);
    access.player->runtime->clear();
}

void GndSfxServer::player_seek(const RID &p_player, const StringName &p_event, double p_offset) {
    Access access(this, p_player);
    ERR_FAIL_NULL(access.player);
    access.player->runtime->seek(p_event, p_offset);
}

void GndSfxServer::player_modulate(const RID &p_player, const StringName &p_event, const Dictionary &p_parameters) {
    Access access(this, p_player);
    ERR_FAIL_NULL(access.player);
    access.player->runtime->modulate(p_event, p_parameters);
}

void GndSfxServer::player_set_parameters(const RID &p_player, const Dictionary &p_parameters) {
    Access access(this, p_player);
    ERR_FAIL_NULL(access.player);
    access.player->runtime->set_parameters(p_parameters);
}

void GndSfxServer::player_set_parameter_values(const RID &p_player, const PackedFloat64Array &p_values) {
    Access access(this, p_player);
    ERR_FAIL_NULL(access.player);
    access.player->runtime->set_parameter_values(p_values);
}

void GndSfxServer::player_play_automation(const RID &p_player, const StringName &p_event, const StringName &p_automation, double p_value, bool p_restart) {
    Access access(this, p_player);
    ERR_FAIL_NULL(access.player);
    Ref<SfxEvent> event = access.player->bank.is_valid() ? access.player->bank->get_event(p_event) : Ref<SfxEvent>();
    if (event.is_valid()) {
        access.player->runtime->play_automation(event, p_automation, p_value, p_restart);
    }
}

void GndSfxServer::player_stop_automation(const RID &p_player, const StringName &p_event, const StringName &p_automation, bool p_immediate) {
    Access access(this, p_player);
    ERR_FAIL_NULL(access.player);
    Ref<SfxEvent> event = access.player->bank.is_valid() ? access.player->bank->get_event(p_event) : Ref<SfxEvent>();
    if (event.is_valid()) {
        access.player->runtime->stop_automation(event, p_automation, p_immediate);
    }
}

void GndSfxServer::player_set_parameter(const RID &p_player, const StringName &p_name, double p_value) {
    Access access(this, p_player);
    ERR_FAIL_NULL(access.player);
    if (!access.player->runtime->set_parameter(p_name, p_value)) {
        WARN_PRINT_ONCE(vformat("gnd_sfx: the bank %s declares no parameter %s", access.player->bank.is_valid() ? access.player->bank->get_path() : String("<none>"), p_name));
    }
}

double GndSfxServer::player_get_parameter(const RID &p_player, const StringName &p_name) {
    SfxLock lock;
    Player *player = player_owner.get_or_null(p_player);
    ERR_FAIL_NULL_V(player, 0.0);
    return player->runtime->get_parameter(p_name);
}

bool GndSfxServer::player_has_parameter(const RID &p_player, const StringName &p_name) {
    SfxLock lock;
    Player *player = player_owner.get_or_null(p_player);
    ERR_FAIL_NULL_V(player, false);
    return player->runtime->has_parameter(p_name);
}

bool GndSfxServer::player_is_playing(const RID &p_player, const StringName &p_event) {
    SfxLock lock;
    Player *player = player_owner.get_or_null(p_player);
    ERR_FAIL_NULL_V(player, false);
    return player->runtime->is_playing(p_event);
}

Dictionary GndSfxServer::player_get_event_visualization_state(const RID &p_player, const StringName &p_event) {
    Access access(this, p_player);
    ERR_FAIL_NULL_V(access.player, Dictionary());
    return access.player->runtime->get_event_visualization_state(p_event);
}

// --- 3D ----------------------------------------------------------------------------------------

// The audio listener of its viewport, else its camera; a preview is heard from the editor's own view
static Node3D *ear_of(Viewport *p_viewport) {
    Node3D *ear = p_viewport->get_audio_listener_3d();
    ear = ear ? ear : p_viewport->get_camera_3d();
    if (!ear && editor()) {
        if (Object *interface = Engine::get_singleton()->get_singleton("EditorInterface")) {
            Viewport *view = Object::cast_to<Viewport>(interface->call("get_editor_viewport_3d", 0));
            ear = view ? view->get_camera_3d() : nullptr;
        }
    }
    return ear;
}

// Where it is heard from, and how: once per frame, and as it begins (no time gone by)
void GndSfxServer::place(Player *p_player, double p_delta) {
    Viewport *viewport = Object::cast_to<Viewport>(ObjectDB::get_instance(p_player->viewport));
    if (!p_player->spatial || !viewport) { // a place, but no one to hear it there
        p_player->moved = p_player->moved || p_player->listened;
        p_player->listened = false;
        return;
    }
    Node3D *ear = ear_of(viewport);
    Transform3D listener = ear ? ear->get_global_transform() : p_player->listener;
    double distance = p_player->transform.origin.distance_to(listener.origin), pitch = p_player->doppler;
    if (doppler && p_delta > 0.0 && p_player->listened && ear) {
        pitch = CLAMP(343.0 / MAX(343.0 + (distance - p_player->distance) / p_delta, 1.0), 0.5, 2.0);
    }
    p_player->moved = p_player->moved || !(p_player->listened == bool(ear) && p_player->listener == listener && p_player->doppler == pitch);
    p_player->listened = ear;
    p_player->listener = listener;
    p_player->distance = distance;
    p_player->doppler = pitch;
    if (p_delta <= 0.0 && occlusion) {
        occlude(p_player);
    }
    float low = Math::move_toward(p_player->low, occlusion ? p_player->low_goal : 1.0f, float(p_delta / OCCLUSION_TIME));
    float high = Math::move_toward(p_player->high, occlusion ? p_player->high_goal : 1.0f, float(p_delta / OCCLUSION_TIME));
    p_player->moved = p_player->moved || !(p_player->low == low && p_player->high == high);
    p_player->low = low;
    p_player->high = high;
}

RID GndSfxServer::occlusion_listener_create() {
    SfxLock lock;
    return occlusion_listener_owner.make_rid(memnew(OcclusionListener));
}

void GndSfxServer::occlusion_listener_free(const RID &p_listener) {
    SfxLock lock;
    OcclusionListener *listener = occlusion_listener_owner.get_or_null(p_listener);
    ERR_FAIL_NULL(listener);
    occlusion_listener_set_viewport(p_listener, nullptr);
    occlusion_listener_owner.free(p_listener);
    memdelete(listener);
}

void GndSfxServer::occlusion_listener_set_viewport(const RID &p_listener, Viewport *p_viewport) {
    SfxLock lock;
    OcclusionListener *listener = occlusion_listener_owner.get_or_null(p_listener);
    ERR_FAIL_NULL(listener);
    if (listener->current) {
        occlusion_listeners.erase(listener->viewport);
    }
    listener->viewport = p_viewport ? ObjectID(p_viewport->get_instance_id()) : ObjectID();
    Ref<World3D> world = p_viewport ? p_viewport->find_world_3d() : Ref<World3D>();
    listener->world = world.is_valid() ? ObjectID(world->get_instance_id()) : ObjectID();
    occlusion_listener_set_current(p_listener, listener->current);
}

void GndSfxServer::occlusion_listener_set_position(const RID &p_listener, const Vector3 &p_position) {
    SfxLock lock;
    OcclusionListener *listener = occlusion_listener_owner.get_or_null(p_listener);
    ERR_FAIL_NULL(listener);
    listener->position = p_position;
}

void GndSfxServer::occlusion_listener_set_current(const RID &p_listener, bool p_current) {
    SfxLock lock;
    OcclusionListener *listener = occlusion_listener_owner.get_or_null(p_listener);
    ERR_FAIL_NULL(listener);
    OcclusionListener **now = occlusion_listeners.getptr(listener->viewport);
    if (now && (p_current || *now == listener)) {
        (*now)->current = false;
        occlusion_listeners.erase(listener->viewport);
    }
    listener->current = p_current;
    if (p_current && listener->viewport.is_valid()) {
        occlusion_listeners[listener->viewport] = listener;
    }
}

bool GndSfxServer::occlusion_listener_is_current(const RID &p_listener) {
    SfxLock lock;
    OcclusionListener *listener = occlusion_listener_owner.get_or_null(p_listener);
    ERR_FAIL_NULL_V(listener, false);
    return listener->current;
}

void GndSfxServer::occlusion_listener_set_param(const RID &p_listener, OcclusionListenerParam p_param, const Variant &p_value) {
    SfxLock lock;
    OcclusionListener *listener = occlusion_listener_owner.get_or_null(p_listener);
    ERR_FAIL_NULL(listener);
    switch (p_param) {
        case OCCLUSION_LISTENER_PARAM_MODE:
            listener->rays.volumetric = int(p_value) == 1;
            break;
        case OCCLUSION_LISTENER_PARAM_RAY_COUNT:
            listener->rays.count = MAX(int(p_value), 1);
            break;
        case OCCLUSION_LISTENER_PARAM_SHAPE:
            listener->rays.sphere = int(p_value) == 1;
            break;
        case OCCLUSION_LISTENER_PARAM_DISC_NORMAL:
            listener->rays.disc_normal = p_value;
            break;
        case OCCLUSION_LISTENER_PARAM_ARC:
            listener->rays.arc = CLAMP(double(p_value), 0.0, 360.0);
            break;
        case OCCLUSION_LISTENER_PARAM_ARC_DIRECTION:
            listener->rays.arc_direction = p_value;
            break;
    }
}

Variant GndSfxServer::occlusion_listener_get_param(const RID &p_listener, OcclusionListenerParam p_param) {
    SfxLock lock;
    OcclusionListener *listener = occlusion_listener_owner.get_or_null(p_listener);
    ERR_FAIL_NULL_V(listener, Variant());
    switch (p_param) {
        case OCCLUSION_LISTENER_PARAM_MODE:
            return int(listener->rays.volumetric);
        case OCCLUSION_LISTENER_PARAM_RAY_COUNT:
            return listener->rays.count;
        case OCCLUSION_LISTENER_PARAM_SHAPE:
            return int(listener->rays.sphere);
        case OCCLUSION_LISTENER_PARAM_DISC_NORMAL:
            return listener->rays.disc_normal;
        case OCCLUSION_LISTENER_PARAM_ARC:
            return listener->rays.arc;
        case OCCLUSION_LISTENER_PARAM_ARC_DIRECTION:
            return listener->rays.arc_direction;
    }
    return Variant();
}

RID GndSfxServer::occluder_create() {
    SfxLock lock;
    SfxOccluder *occluder = memnew(SfxOccluder);
    occluders.push_back(occluder);
    return occluder_owner.make_rid(occluder);
}

void GndSfxServer::occluder_free(const RID &p_occluder) {
    SfxLock lock;
    SfxOccluder *occluder = occluder_owner.get_or_null(p_occluder);
    ERR_FAIL_NULL(occluder);
    follow_shape(occluder->shape, false);
    occluders.erase(occluder);
    occluder_owner.free(p_occluder);
    memdelete(occluder);
}

void GndSfxServer::occluder_set_enabled(const RID &p_occluder, bool p_enabled) {
    SfxLock lock;
    SfxOccluder *occluder = occluder_owner.get_or_null(p_occluder);
    ERR_FAIL_NULL(occluder);
    occluder->enabled = p_enabled;
}

bool GndSfxServer::occluder_is_enabled(const RID &p_occluder) {
    const SfxOccluder *occluder = occluder_owner.get_or_null(p_occluder);
    ERR_FAIL_NULL_V(occluder, false);
    return occluder->enabled;
}

void GndSfxServer::occluder_set_world(const RID &p_occluder, const Ref<World3D> &p_world) {
    SfxLock lock;
    SfxOccluder *occluder = occluder_owner.get_or_null(p_occluder);
    ERR_FAIL_NULL(occluder);
    occluder->world = p_world.is_valid() ? ObjectID(p_world->get_instance_id()) : ObjectID();
}

void GndSfxServer::occluder_set_transform(const RID &p_occluder, const Transform3D &p_transform) {
    SfxLock lock;
    SfxOccluder *occluder = occluder_owner.get_or_null(p_occluder);
    ERR_FAIL_NULL(occluder);
    occluder->transform = p_transform;
    occluder->read_transform();
}

// One connection per shape, counted, however many occluders share it
void GndSfxServer::follow_shape(const Ref<Shape3D> &p_shape, bool p_follow) {
    if (p_shape.is_valid()) {
        Callable changed = callable_mp(this, &GndSfxServer::occluder_shape_changed).bind(p_shape->get_instance_id());
        if (p_follow) {
            p_shape->connect("changed", changed, CONNECT_REFERENCE_COUNTED);
        } else {
            p_shape->disconnect("changed", changed);
        }
    }
}

void GndSfxServer::occluder_shape_changed(uint64_t p_shape) {
    SfxLock lock;
    for (SfxOccluder *occluder : occluders) {
        if (occluder->shape.is_valid() && occluder->shape->get_instance_id() == p_shape) {
            occluder->read_shape();
            occluder->read_transform();
        }
    }
}

void GndSfxServer::occluder_set_shape(const RID &p_occluder, const Ref<Shape3D> &p_shape) {
    SfxLock lock;
    SfxOccluder *occluder = occluder_owner.get_or_null(p_occluder);
    ERR_FAIL_NULL(occluder);
    follow_shape(occluder->shape, false);
    follow_shape(p_shape, true);
    occluder->shape = p_shape;
    occluder->read_shape();
    occluder->read_transform();
}

Ref<Shape3D> GndSfxServer::occluder_get_shape(const RID &p_occluder) {
    const SfxOccluder *occluder = occluder_owner.get_or_null(p_occluder);
    ERR_FAIL_NULL_V(occluder, Ref<Shape3D>());
    return occluder->shape;
}

void GndSfxServer::occluder_set_material(const RID &p_occluder, const Ref<SfxOccluderMaterial> &p_material) {
    SfxLock lock;
    SfxOccluder *occluder = occluder_owner.get_or_null(p_occluder);
    ERR_FAIL_NULL(occluder);
    occluder->material = p_material;
}

Ref<SfxOccluderMaterial> GndSfxServer::occluder_get_material(const RID &p_occluder) {
    const SfxOccluder *occluder = occluder_owner.get_or_null(p_occluder);
    ERR_FAIL_NULL_V(occluder, Ref<SfxOccluderMaterial>());
    return occluder->material;
}

void GndSfxServer::find_near(const ObjectID &p_world, const AABB &p_region) {
    near.clear();
    near_triangles.clear();
    for (const SfxOccluder *occluder : occluders) {
        if (!occluder->enabled || !occluder->solid || !(occluder->world == p_world) || !occluder->bounds.intersects(p_region)) {
            continue;
        }
        uint32_t begin = near_triangles.size();
        AABB region = occluder->triangles.is_empty() ? AABB() : occluder->inverse.xform(p_region);
        for (uint32_t i = 0; i + 2 < occluder->triangles.size(); i += 3) {
            const Vector3 *corners = &occluder->triangles[i];
            if (region.intersects(AABB(corners[0], Vector3()).expand(corners[1]).expand(corners[2]).grow(0.001))) {
                near_triangles.push_back(corners[0]);
                near_triangles.push_back(corners[1]);
                near_triangles.push_back(corners[2]);
            }
        }
        near.push_back(Near{ occluder, begin, near_triangles.size() });
    }
}

bool GndSfxServer::passes(const Vector3 &p_from, const Vector3 &p_to, bool p_through, double &r_low, double &r_high) const {
    bool clear = true;
    for (const Near &entry : near) {
        const SfxOccluder *occluder = entry.occluder;
        Vector3 from = occluder->inverse.xform(p_from), to = occluder->inverse.xform(p_to);
        bool crossed = !occluder->planes.is_empty() && occluder->crosses_body(from, to, p_through);
        for (uint32_t i = entry.begin; i < entry.end && !crossed; i += 3) {
            crossed = SfxOccluder::crosses_triangle(&near_triangles[i], from, to);
        }
        if (crossed) {
            clear = false;
            r_low *= occluder->material.is_valid() ? occluder->material->transmission_low : transmission_low;
            r_high *= occluder->material.is_valid() ? occluder->material->transmission_high : transmission_high;
        }
    }
    return clear;
}

// How much of a player the occluders let through to the viewport's SfxOcclusionListener3D; without
// one nothing is looked for
bool GndSfxServer::occlude(Player *p_player) {
    uint64_t now = Time::get_singleton()->get_ticks_msec(), since = now - p_player->occluded_at;
    Vector3 here = p_player->transform.origin;
    double limit = p_player->attenuation.max_distance;
    if (!p_player->spatial || !p_player->listened || since < OCCLUSION_INTERVAL || (limit > 0.0 && p_player->distance > limit)) {
        return false;
    }
    OcclusionListener *const *current = p_player->occlusion_enabled ? occlusion_listeners.getptr(p_player->viewport) : nullptr;
    const OcclusionListener *listener = current ? *current : nullptr;
    double low = 0.0, high = 0.0;
    int reached = 0;
    if (listener) {
        find_near(listener->world, AABB(here, Vector3()).expand(listener->position).grow(p_player->occlusion_radius + 0.001));
        Vector3 way = here.direction_to(listener->position);
        for (int i = 0; !near.is_empty() && i < listener->rays.size(); i++) {
            Vector3 point = here + listener->rays.point(i, p_player->occlusion_radius, way);
            double point_low = 1.0, point_high = 1.0, ignored = 1.0;
            if (i > 0 && !passes(here, point, false, ignored, ignored)) {
                continue; // in or behind a wall the sound stands at: not a part of it
            }
            passes(point, listener->position, true, point_low, point_high);
            low += point_low;
            high += point_high;
            reached++;
        }
    }
    p_player->low_goal = reached ? float(low / reached) : 1.0f;
    p_player->high_goal = reached ? float(high / reached) : 1.0f;
    if (since > OCCLUSION_INTERVAL * 3) { // it begins to play: as it is, not on its way there
        p_player->low = p_player->low_goal;
        p_player->high = p_player->high_goal;
        p_player->moved = true;
    }
    p_player->occluded_at = now;
    return true;
}

// --- Cuts --------------------------------------------------------------------------------------

// A cut player stops everything at once and starts nothing; when it comes back its open gates
// start their events again (past their opening, SfxParameterTrigger.resume_offset)
void GndSfxServer::update_cut(Player *p_player) {
    bool cut = p_player->forced_cut || p_player->distance_cut;
    if (p_player->is_cut() == cut) {
        return;
    }
    SfxLock lock;
    begin(p_player);
    p_player->runtime->set_triggers_enabled(!cut && !editor());
    if (cut) {
        p_player->runtime->clear();
    }
    mixer->set_cut(p_player, cut);
    mixer->wake(p_player);
}

// A player beyond the distance falls silent and stops its triggers until it comes back
void GndSfxServer::check_hard_cut(Player *p_player, Camera3D *p_camera) {
    Viewport *viewport = Object::cast_to<Viewport>(ObjectDB::get_instance(p_player->viewport));
    if (!p_player->hard_cut || !p_player->spatial || !viewport || editor()) {
        return;
    }
    p_camera = p_camera ? p_camera : viewport->get_camera_3d();
    SfxLock lock;
    p_player->distance_cut = p_camera && p_player->transform.origin.distance_to(p_camera->get_global_position()) > hard_cut_distance;
    update_cut(p_player);
}

// Every hard_cut_check_interval; a camera switched or moved far since the last check is checked at
// once: what a jump to another place brings into earshot is not heard seconds late. Only the live
// players are looked at - an idle one has nothing to cut, and its play() checks for itself
void GndSfxServer::check_hard_cuts(double p_delta) {
    hard_cut_elapsed += p_delta;
    SceneTree *tree = Object::cast_to<SceneTree>(Engine::get_singleton()->get_main_loop());
    Camera3D *camera = tree && tree->get_root() ? tree->get_root()->get_camera_3d() : nullptr;
    ObjectID id = camera ? ObjectID(camera->get_instance_id()) : ObjectID();
    Vector3 position = camera ? camera->get_global_position() : Vector3();
    if (hard_cut_elapsed < hard_cut_interval && id == hard_cut_camera && position.distance_to(hard_cut_position) <= hard_cut_jump) {
        return;
    }
    hard_cut_elapsed = 0.0;
    hard_cut_camera = id;
    hard_cut_position = position;
    for (Player *player : live) {
        check_hard_cut(player); // from its own viewport's camera
    }
}

void GndSfxServer::_bind_methods() {
    ClassDB::bind_method(D_METHOD("player_create"), &GndSfxServer::player_create);
    ClassDB::bind_method(D_METHOD("player_free", "player"), &GndSfxServer::player_free);
    ClassDB::bind_method(D_METHOD("player_set_bank", "player", "bank"), &GndSfxServer::player_set_bank);
    ClassDB::bind_method(D_METHOD("player_get_bank", "player"), &GndSfxServer::player_get_bank);
    ClassDB::bind_method(D_METHOD("player_set_max_tracks", "player", "max_tracks"), &GndSfxServer::player_set_max_tracks);
    ClassDB::bind_method(D_METHOD("player_get_max_tracks", "player"), &GndSfxServer::player_get_max_tracks);
    ClassDB::bind_method(D_METHOD("player_set_bus", "player", "bus"), &GndSfxServer::player_set_bus);
    ClassDB::bind_method(D_METHOD("player_get_bus", "player"), &GndSfxServer::player_get_bus);
    ClassDB::bind_method(D_METHOD("player_set_viewport", "player", "viewport"), &GndSfxServer::player_set_viewport);
    ClassDB::bind_method(D_METHOD("player_set_transform", "player", "transform"), &GndSfxServer::player_set_transform);
    ClassDB::bind_method(D_METHOD("player_set_param", "player", "param", "value"), &GndSfxServer::player_set_param);
    ClassDB::bind_method(D_METHOD("player_get_param", "player", "param"), &GndSfxServer::player_get_param);
    ClassDB::bind_method(D_METHOD("player_set_paused", "player", "paused"), &GndSfxServer::player_set_paused);
    ClassDB::bind_method(D_METHOD("player_set_cut", "player", "cut"), &GndSfxServer::player_set_cut);
    ClassDB::bind_method(D_METHOD("player_get_cut", "player"), &GndSfxServer::player_get_cut);
    ClassDB::bind_method(D_METHOD("player_check_hard_cut", "player", "camera"), &GndSfxServer::player_check_hard_cut, DEFVAL(Variant()));
    ClassDB::bind_method(D_METHOD("player_set_finished_callback", "player", "callback"), &GndSfxServer::player_set_finished_callback);
    ClassDB::bind_method(D_METHOD("player_sync", "player", "rebuild"), &GndSfxServer::player_sync, DEFVAL(false));
    ClassDB::bind_method(D_METHOD("player_play", "player", "event", "offset_or_parameters", "parameters"), &GndSfxServer::player_play, DEFVAL(Variant()), DEFVAL(Dictionary()));
    ClassDB::bind_method(D_METHOD("player_stop", "player", "event_or_immediate", "immediate"), &GndSfxServer::player_stop, DEFVAL(Variant()), DEFVAL(false));
    ClassDB::bind_method(D_METHOD("player_clear", "player"), &GndSfxServer::player_clear);
    ClassDB::bind_method(D_METHOD("player_is_playing", "player", "event"), &GndSfxServer::player_is_playing);
    ClassDB::bind_method(D_METHOD("player_seek", "player", "event", "offset"), &GndSfxServer::player_seek);
    ClassDB::bind_method(D_METHOD("player_modulate", "player", "event", "parameters"), &GndSfxServer::player_modulate);
    ClassDB::bind_method(D_METHOD("player_play_automation", "player", "event", "automation", "value", "restart"), &GndSfxServer::player_play_automation, DEFVAL(0.0), DEFVAL(false));
    ClassDB::bind_method(D_METHOD("player_stop_automation", "player", "event", "automation", "immediate"), &GndSfxServer::player_stop_automation, DEFVAL(false));
    ClassDB::bind_method(D_METHOD("player_set_parameter", "player", "name", "value"), &GndSfxServer::player_set_parameter);
    ClassDB::bind_method(D_METHOD("player_set_parameters", "player", "parameters"), &GndSfxServer::player_set_parameters);
    ClassDB::bind_method(D_METHOD("player_set_parameter_values", "player", "values"), &GndSfxServer::player_set_parameter_values);
    ClassDB::bind_method(D_METHOD("player_get_parameter", "player", "name"), &GndSfxServer::player_get_parameter);
    ClassDB::bind_method(D_METHOD("player_has_parameter", "player", "name"), &GndSfxServer::player_has_parameter);
    ClassDB::bind_method(D_METHOD("player_get_event_visualization_state", "player", "event"), &GndSfxServer::player_get_event_visualization_state);
    ClassDB::bind_method(D_METHOD("occlusion_listener_create"), &GndSfxServer::occlusion_listener_create);
    ClassDB::bind_method(D_METHOD("occlusion_listener_free", "listener"), &GndSfxServer::occlusion_listener_free);
    ClassDB::bind_method(D_METHOD("occlusion_listener_set_viewport", "listener", "viewport"), &GndSfxServer::occlusion_listener_set_viewport);
    ClassDB::bind_method(D_METHOD("occlusion_listener_set_position", "listener", "position"), &GndSfxServer::occlusion_listener_set_position);
    ClassDB::bind_method(D_METHOD("occlusion_listener_set_current", "listener", "current"), &GndSfxServer::occlusion_listener_set_current);
    ClassDB::bind_method(D_METHOD("occlusion_listener_is_current", "listener"), &GndSfxServer::occlusion_listener_is_current);
    ClassDB::bind_method(D_METHOD("occlusion_listener_set_param", "listener", "param", "value"), &GndSfxServer::occlusion_listener_set_param);
    ClassDB::bind_method(D_METHOD("occlusion_listener_get_param", "listener", "param"), &GndSfxServer::occlusion_listener_get_param);
    ClassDB::bind_method(D_METHOD("occluder_create"), &GndSfxServer::occluder_create);
    ClassDB::bind_method(D_METHOD("occluder_free", "occluder"), &GndSfxServer::occluder_free);
    ClassDB::bind_method(D_METHOD("occluder_set_enabled", "occluder", "enabled"), &GndSfxServer::occluder_set_enabled);
    ClassDB::bind_method(D_METHOD("occluder_is_enabled", "occluder"), &GndSfxServer::occluder_is_enabled);
    ClassDB::bind_method(D_METHOD("occluder_set_world", "occluder", "world"), &GndSfxServer::occluder_set_world);
    ClassDB::bind_method(D_METHOD("occluder_set_transform", "occluder", "transform"), &GndSfxServer::occluder_set_transform);
    ClassDB::bind_method(D_METHOD("occluder_set_shape", "occluder", "shape"), &GndSfxServer::occluder_set_shape);
    ClassDB::bind_method(D_METHOD("occluder_get_shape", "occluder"), &GndSfxServer::occluder_get_shape);
    ClassDB::bind_method(D_METHOD("occluder_set_material", "occluder", "material"), &GndSfxServer::occluder_set_material);
    ClassDB::bind_method(D_METHOD("occluder_get_material", "occluder"), &GndSfxServer::occluder_get_material);
    ClassDB::bind_method(D_METHOD("recordings_reload"), &GndSfxServer::recordings_reload);
    ClassDB::bind_method(D_METHOD("wait_for_tick"), &GndSfxServer::wait_for_tick);
    ClassDB::bind_method(D_METHOD("get_stats"), &GndSfxServer::get_stats);
    BIND_ENUM_CONSTANT(PLAYER_PARAM_ATTENUATION_MODEL);
    BIND_ENUM_CONSTANT(PLAYER_PARAM_UNIT_SIZE);
    BIND_ENUM_CONSTANT(PLAYER_PARAM_MAX_DISTANCE);
    BIND_ENUM_CONSTANT(PLAYER_PARAM_PANNING_STRENGTH);
    BIND_ENUM_CONSTANT(PLAYER_PARAM_HARD_CUT_ENABLED);
    BIND_ENUM_CONSTANT(PLAYER_PARAM_OCCLUSION_ENABLED);
    BIND_ENUM_CONSTANT(PLAYER_PARAM_OCCLUSION_RADIUS);
    BIND_ENUM_CONSTANT(OCCLUSION_LISTENER_PARAM_MODE);
    BIND_ENUM_CONSTANT(OCCLUSION_LISTENER_PARAM_RAY_COUNT);
    BIND_ENUM_CONSTANT(OCCLUSION_LISTENER_PARAM_SHAPE);
    BIND_ENUM_CONSTANT(OCCLUSION_LISTENER_PARAM_DISC_NORMAL);
    BIND_ENUM_CONSTANT(OCCLUSION_LISTENER_PARAM_ARC);
    BIND_ENUM_CONSTANT(OCCLUSION_LISTENER_PARAM_ARC_DIRECTION);
}

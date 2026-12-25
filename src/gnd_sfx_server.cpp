#include "gnd_sfx_server.hpp"

#include "sfx_mixer_stream.hpp"

#include <godot_cpp/classes/audio_listener3d.hpp>
#include <godot_cpp/classes/audio_server.hpp>
#include <godot_cpp/classes/audio_stream_player.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/physics_direct_space_state3d.hpp>
#include <godot_cpp/classes/physics_ray_query_parameters3d.hpp>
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
    define(OCCLUSION_MASK_SETTING, 1, "", PROPERTY_HINT_LAYERS_3D_PHYSICS);
}

GndSfxServer *GndSfxServer::get_singleton() {
    return Object::cast_to<GndSfxServer>(Engine::get_singleton()->get_singleton(SINGLETON));
}

GndSfxServer::GndSfxServer() {
    mixer.instantiate();
    read_settings();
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
    occlusion_mask = settings->get_setting(OCCLUSION_MASK_SETTING);
    physics_apart = settings->get_setting("physics/3d/run_on_separate_thread", false);
    panning_strength = settings->get_setting("audio/general/3d_panning_strength", 0.5);
    mixer->set_lookahead(double(settings->get_setting(LOOKAHEAD_SETTING)) / 1000.0);
    mixer->set_decode_max_seconds(settings->get_setting(DECODE_MAX_SETTING));
}

// --- Main loop ---------------------------------------------------------------------------------

void GndSfxServer::start() {
    ProjectSettings::get_singleton()->connect("settings_changed", callable_mp(this, &GndSfxServer::read_settings));
    SceneTree *tree = Object::cast_to<SceneTree>(Engine::get_singleton()->get_main_loop());
    if (!tree) {
        return; // a tool of the engine, no game
    }
    tree->connect("physics_frame", callable_mp(this, &GndSfxServer::physics_frame));
    way_box.instantiate();
    way_query.instantiate();
    get_bus("Master");
    running = true;
    thread.instantiate();
    thread->start(callable_mp(this, &GndSfxServer::run), Thread::PRIORITY_HIGH);
}

void GndSfxServer::stop() {
    if (!running) {
        return;
    }
    running = false;
    thread->wait_to_finish();
    thread.unref();
    ProjectSettings::get_singleton()->disconnect("settings_changed", callable_mp(this, &GndSfxServer::read_settings));
    if (Object *master = ObjectDB::get_instance(master_output)) { // else gone with the scene tree
        memdelete(master); // and the others with it
    }
    outputs.clear();
    way_box.unref();
    way_query.unref();
    // the audio thread's next turn lets go of their streams; nothing else waits for it
    float burst = mixer->get_voices().burst.load();
    OS::get_singleton()->delay_usec(int32_t((burst > 0.0f ? burst : 4096.0f) * 1.2e6 / AudioServer::get_singleton()->get_mix_rate()) + 5000);
}

// The control thread
void GndSfxServer::run() {
    while (running) {
        {
            SfxLock lock;
            mixer->control();
        }
        OS::get_singleton()->delay_usec(2000);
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
    LocalVector<ObjectID> finished;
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
                finished.push_back(player->node);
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
    for (ObjectID id : finished) { // whose handlers may free players
        if (Object *node = ObjectDB::get_instance(id)) {
            node->emit_signal("finished");
        }
    }
    if (!editor()) {
        check_hard_cuts(delta);
    }
}

void GndSfxServer::physics_frame() {
    SfxLock lock;
    if (!occlusion) {
        return;
    }
    // as many as keep everyone's turn at OCCLUSION_INTERVAL, not all of them in one frame
    int looks = int(live.size() * 1000 / (OCCLUSION_INTERVAL * Engine::get_singleton()->get_physics_ticks_per_second())) + 1;
    for (uint32_t i = 0; looks > 0 && i < live.size(); i++) {
        occlusion_turn = (occlusion_turn + 1) % live.size();
        looks -= occlude(live[occlusion_turn]);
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

GndSfxServer::Player *GndSfxServer::create_player(Node *p_node) {
    Player *player = memnew(Player);
    player->node = ObjectID(p_node->get_instance_id());
    player->runtime.instantiate();
    player->runtime->set_triggers_enabled(!editor());
    return player;
}

void GndSfxServer::free_player(Player *p_player) {
    SfxLock lock;
    mixer->remove(p_player);
    if (p_player->live) {
        live.erase(p_player);
    }
    memdelete(p_player);
}

void GndSfxServer::begin(Player *p_player) {
    if (!p_player->live) {
        p_player->live = true;
        live.push_back(p_player);
        place(p_player, 0.0);
    }
    mixer->begin(p_player);
}

void GndSfxServer::set_player_viewport(Player *p_player, Viewport *p_viewport) {
    SfxLock lock;
    p_player->viewport = p_viewport ? ObjectID(p_viewport->get_instance_id()) : ObjectID();
    place(p_player, 0.0);
}

void GndSfxServer::set_player_paused(Player *p_player, bool p_paused) {
    SfxLock lock;
    mixer->set_paused(p_player, p_paused);
}

void GndSfxServer::set_player_bus(Player *p_player, const StringName &p_bus) {
    SfxLock lock;
    if (running) {
        mixer->set_client_bus(p_player, get_bus(p_bus));
    }
}

void GndSfxServer::set_player_transform(Player *p_player, const Transform3D &p_transform) {
    SfxLock lock;
    p_player->spatial = p_player->moved = true;
    p_player->transform = p_transform;
}

void GndSfxServer::set_player_attenuation(Player *p_player, SfxAttenuation p_attenuation) {
    SfxLock lock;
    p_attenuation.panning_strength *= panning_strength;
    p_player->moved = true;
    p_player->attenuation = p_attenuation;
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
    if (!p_player->spatial || !viewport) {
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
    if (p_delta <= 0.0 && occlusion && (!physics_apart || Engine::get_singleton()->is_in_physics_frame())) {
        occlude(p_player);
    }
    double through = Math::move_toward(p_player->occlusion, occlusion ? p_player->occluded : 0.0, p_delta / OCCLUSION_TIME);
    p_player->moved = p_player->moved || !(p_player->occlusion == through);
    p_player->occlusion = through;
}

void GndSfxServer::set_occlusion_listener(const Viewport *p_viewport, const Node *p_node, const Vector3 &p_position) {
    occlusion_listeners[p_viewport->get_instance_id()] = OcclusionListener{ ObjectID(p_node->get_instance_id()), p_position };
}

void GndSfxServer::clear_occlusion_listener(const Viewport *p_viewport, const Node *p_node) {
    if (is_occlusion_listener(p_viewport, p_node)) {
        occlusion_listeners.erase(p_viewport->get_instance_id());
    }
}

bool GndSfxServer::is_occlusion_listener(const Viewport *p_viewport, const Node *p_node) const {
    const OcclusionListener *listener = occlusion_listeners.getptr(p_viewport->get_instance_id());
    return listener && listener->node == ObjectID(p_node->get_instance_id());
}

// How much of a player something solid hides from the viewport's SfxOcclusionListener3D; without
// one nothing is looked for. A ray does not see the shape it
// starts in, so one goes each way: what holds the sound (a door's own slab) or the listener (the
// hero's body) is met by one of them only and is no wall; a wall is entered before it is left
bool GndSfxServer::occlude(Player *p_player) {
    uint64_t now = Time::get_singleton()->get_ticks_msec(), since = now - p_player->occluded_at;
    Vector3 here = p_player->transform.origin;
    double limit = p_player->attenuation.max_distance;
    Viewport *viewport = Object::cast_to<Viewport>(ObjectDB::get_instance(p_player->viewport));
    if (!viewport || !p_player->spatial || !p_player->listened || since < OCCLUSION_INTERVAL || (limit > 0.0 && p_player->distance > limit)) {
        return false;
    }
    const OcclusionListener *listener = occlusion_listeners.getptr(p_player->viewport);
    if (!listener) {
        p_player->occluded = 0.0;
        return false;
    }
    Vector3 ear = listener->position;
    PhysicsDirectSpaceState3D *space = viewport->find_world_3d()->get_direct_space_state();
    Ref<PhysicsRayQueryParameters3D> query = PhysicsRayQueryParameters3D::create(here, ear, occlusion_mask);
    auto hit = [&](const Vector3 &p_from, const Vector3 &p_to) {
        query->set_from(p_from);
        query->set_to(p_to);
        return space->intersect_ray(query);
    };
    auto blocked = [&](const Vector3 &p_from, const Vector3 &p_to) {
        Dictionary in = hit(p_from, p_to), out = in.is_empty() ? in : hit(p_to, p_from);
        return !out.is_empty() && p_from.distance_to(out["position"]) >= p_from.distance_to(in["position"]) - 0.01;
    };
    // points spread evenly over a disc that faces the ear, the source itself the first of them
    Vector3 way = here.direction_to(ear);
    Vector3 side = way.cross(Math::abs(way.y) < 0.9 ? Vector3(0, 1, 0) : Vector3(1, 0, 0)).normalized(), up = side.cross(way);
    // one question first: is there anything at all along the way
    double width = MAX(p_player->occlusion_radius, 0.01) * 2.0;
    way_box->set_size(Vector3(width, width, MAX(here.distance_to(ear), 0.01)));
    way_query->set_shape(way_box);
    way_query->set_collision_mask(occlusion_mask);
    way_query->set_transform(Transform3D(Basis(side, up, way), (here + ear) / 2.0));
    bool open = way.is_zero_approx() || space->intersect_shape(way_query, 1).is_empty();
    int samples = open ? 0 : p_player->occlusion_radius > 0.0 ? OCCLUSION_SAMPLES : 1, reached = 0, hidden = 0;
    for (int i = 0; i < samples; i++) {
        double radius = p_player->occlusion_radius * Math::sqrt(double(i) / OCCLUSION_SAMPLES), angle = i * 2.399963; // the golden angle
        Vector3 point = here + side * (radius * Math::cos(angle)) + up * (radius * Math::sin(angle));
        if (i > 0 && blocked(here, point)) {
            continue; // behind a wall the sound stands at: not a part of it
        }
        reached++;
        hidden += blocked(point, ear);
    }
    p_player->occluded = open ? 0.0 : double(hidden) / reached;
    if (since > OCCLUSION_INTERVAL * 3) { // it begins to play: as it is, not on its way there
        p_player->occlusion = p_player->occluded;
        p_player->moved = true;
    }
    p_player->occluded_at = now;
    return true;
}

// --- Cuts --------------------------------------------------------------------------------------

void GndSfxServer::set_player_cut(Player *p_player, bool p_cut) {
    p_player->forced_cut = p_cut;
    update_cut(p_player);
}

// A cut player stops everything at once and starts nothing; when it comes back its open gates
// start their events again (past their opening, SfxParameterTrigger.resume_offset)
void GndSfxServer::update_cut(Player *p_player) {
    bool cut = p_player->forced_cut || p_player->distance_cut;
    if (p_player->is_cut() == cut) {
        return;
    }
    SfxLock lock;
    begin(p_player);
    p_player->runtime->set_triggers_enabled(!cut);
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
        check_hard_cut(player, camera);
    }
}

void GndSfxServer::_bind_methods() {
    ClassDB::bind_method(D_METHOD("wait_for_tick"), &GndSfxServer::wait_for_tick);
    ClassDB::bind_method(D_METHOD("get_stats"), &GndSfxServer::get_stats);
}

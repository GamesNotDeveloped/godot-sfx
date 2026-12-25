#include "sfx_player_core.hpp"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/viewport.hpp>

using namespace godot;

static bool editor() {
    return Engine::get_singleton()->is_editor_hint();
}

SfxPlayerCore::SfxPlayerCore(Node *p_owner) :
        owner(p_owner), server(GndSfxServer::get_singleton()), player(server->create_player(p_owner)) {
    player->runtime->set_slot_capacity(max_tracks);
}

SfxPlayerCore::~SfxPlayerCore() {
    server->free_player(player);
}

SfxPlayerCore::Access::Access(SfxPlayerCore *p_core) :
        core(p_core) {
    core->server->begin(core->player);
}

SfxPlayerCore::Access::~Access() {
    core->server->get_mixer()->wake(core->player);
}

// The bank's recordings are decoded here, on the main thread, before anything asks for them
void SfxPlayerCore::prepare_bank() {
    for (uint32_t i = 0; bank.is_valid() && i < bank->events.items.size(); i++) {
        if (bank->events.items[i].is_valid()) {
            server->get_mixer()->prepare(player, bank->events.items[i]);
        }
    }
}

void SfxPlayerCore::notification(int p_what) {
    switch (p_what) {
        case Node::NOTIFICATION_ENTER_TREE:
            preview_enabled = false;
            preview_effect = preview_automation = StringName();
            preview_value = 0.0;
            if (editor()) {
                playback_enabled = false;
                notify_playback_property_list_changed();
            }
            server->set_player_viewport(player, owner->get_viewport());
            server->set_player_paused(player, !owner->can_process());
            break;
        case Node::NOTIFICATION_READY:
            watch_sources(true);
            prepare_bank();
            sync_values(true); // a bank with triggers or derived parameters has work before any play()
            break;
        case Node::NOTIFICATION_EXIT_TREE: // it is silent and its time stands; back in, it plays on
            watch_sources(false);
            server->set_player_paused(player, true);
            server->set_player_viewport(player, nullptr);
            break;
        case Node::NOTIFICATION_PAUSED:
        case Node::NOTIFICATION_UNPAUSED:
        case Node::NOTIFICATION_DISABLED:
        case Node::NOTIFICATION_ENABLED:
            server->set_player_paused(player, !owner->is_inside_tree() || !owner->can_process());
            break;
    }
}

void SfxPlayerCore::set_bank(const Ref<SfxBank> &p_bank) {
    watch_sources(false);
    {
        Access access(this);
        bank = p_bank;
        player->runtime->set_bank(bank);
        player->sources.clear();
    }
    prepare_bank();
    watch_sources(owner->is_inside_tree());
    sanitize_playback_selection();
    notify_playback_property_list_changed();
    owner->notify_property_list_changed();
}

void SfxPlayerCore::set_max_tracks(int p_value) {
    max_tracks = p_value;
    sync_values(true);
}

void SfxPlayerCore::set_bus(const StringName &p_value) {
    bus = p_value;
    server->set_player_bus(player, bus);
}

void SfxPlayerCore::set_playback_enabled(bool p_value) {
    playback_enabled = p_value;
    sync_values();
}

void SfxPlayerCore::set_playback_effect(const StringName &p_value) {
    playback_effect = p_value == StringName(NONE_OPTION) ? StringName() : p_value;
    sanitize_playback_selection();
    notify_playback_property_list_changed();
    sync_values();
}

void SfxPlayerCore::set_playback_automation(const StringName &p_value) {
    playback_automation = p_value == StringName(NONE_OPTION) ? StringName() : p_value;
    sync_values();
}

void SfxPlayerCore::set_playback_automation_value(double p_value) {
    playback_automation_value = p_value;
    sync_values();
}

void SfxPlayerCore::sync_values(bool p_rebuild) {
    {
        Access access(this);
        if (p_rebuild) {
            player->runtime->clear();
            player->runtime->release_slots();
        }
        player->runtime->set_slot_capacity(max_tracks);
    }
    set_bus(bus);
    sync_editor_playback();
}

Ref<SfxEvent> SfxPlayerCore::find_event(const StringName &p_name) const {
    return bank.is_valid() && !p_name.is_empty() ? bank->get_event(p_name) : Ref<SfxEvent>();
}

void SfxPlayerCore::play(const StringName &p_event_name, const Variant &p_offset_or_parameters, const Dictionary &p_parameters) {
    Ref<SfxEvent> event = find_event(p_event_name);
    if (event.is_null() || player->is_cut()) {
        return;
    }
    server->get_mixer()->prepare(player, event); // a clip may have got another stream meanwhile
    Access access(this);
    bool dictionary = p_offset_or_parameters.get_type() == Variant::DICTIONARY;
    double offset = !dictionary && p_offset_or_parameters.booleanize() ? double(p_offset_or_parameters) : 0.0;
    player->runtime->play(event, offset, dictionary ? Dictionary(p_offset_or_parameters) : p_parameters);
}

void SfxPlayerCore::seek(const StringName &p_event_name, double p_offset) {
    Access access(this);
    player->runtime->seek(p_event_name, p_offset);
}

void SfxPlayerCore::modulate(const StringName &p_event_name, const Dictionary &p_parameters) {
    Access access(this);
    player->runtime->modulate(p_event_name, p_parameters);
}

void SfxPlayerCore::set_parameters(const Dictionary &p_parameters) {
    Access access(this);
    player->runtime->set_parameters(p_parameters);
}

void SfxPlayerCore::set_parameter(const StringName &p_name, double p_value) {
    Access access(this);
    if (!player->runtime->set_parameter(p_name, p_value)) {
        WARN_PRINT_ONCE(vformat("%s: the bank declares no parameter %s", owner->get_name(), p_name));
    }
}

void SfxPlayerCore::set_parameter_values(const PackedFloat64Array &p_values) {
    Access access(this);
    player->runtime->set_parameter_values(p_values);
}

double SfxPlayerCore::get_parameter(const StringName &p_name) {
    SfxLock lock;
    return player->runtime->get_parameter(p_name);
}

void SfxPlayerCore::stop(const Variant &p_event_name_or_immediate, bool p_immediate) {
    Access access(this);
    player->runtime->stop(p_event_name_or_immediate, p_immediate);
}

bool SfxPlayerCore::is_playing(const StringName &p_event_name) {
    SfxLock lock;
    return player->runtime->is_playing(p_event_name);
}

Dictionary SfxPlayerCore::get_event_visualization_state(const StringName &p_event_name) {
    Access access(this);
    return player->runtime->get_event_visualization_state(p_event_name);
}

void SfxPlayerCore::play_automation(const StringName &p_event_name, const StringName &p_automation, double p_value, bool p_restart) {
    Access access(this);
    Ref<SfxEvent> event = find_event(p_event_name);
    if (event.is_valid()) {
        player->runtime->play_automation(event, p_automation, p_value, p_restart);
    }
}

void SfxPlayerCore::stop_automation(const StringName &p_event_name, const StringName &p_automation, bool p_immediate) {
    Access access(this);
    Ref<SfxEvent> event = find_event(p_event_name);
    if (event.is_valid()) {
        player->runtime->stop_automation(event, p_automation, p_immediate);
    }
}

void SfxPlayerCore::clear() {
    Access access(this);
    player->runtime->clear();
}

// --- Inspector ---------------------------------------------------------------------------------

static const char *PARAMETERS_PREFIX = "parameters/";

void SfxPlayerCore::validate_property(PropertyInfo &p_property) const {
    if (p_property.name != StringName("playback_effect") && p_property.name != StringName("playback_automation")) {
        return;
    }
    PackedStringArray options;
    options.push_back(NONE_OPTION);
    if (p_property.name == StringName("playback_effect")) {
        for (uint32_t i = 0; bank.is_valid() && i < bank->events.items.size(); i++) {
            const Ref<SfxEvent> &event = bank->events.items[i];
            if (event.is_valid() && !event->event_name.is_empty()) {
                options.push_back(event->event_name);
            }
        }
    } else if (Ref<SfxEvent> event = find_event(playback_effect); event.is_valid()) {
        for (const Ref<SfxAutomation> &automation : event->automations.items) {
            if (automation.is_valid() && !automation->parameter_name.is_empty()) {
                options.push_back(automation->parameter_name);
            }
        }
        for (const Ref<SfxParameterModulation> &modulation : event->parameter_modulations.items) {
            if (modulation.is_valid() && !modulation->parameter_name.is_empty() && !options.has(modulation->parameter_name)) {
                options.push_back(modulation->parameter_name);
            }
        }
    }
    p_property.hint = PROPERTY_HINT_ENUM;
    p_property.hint_string = String(",").join(options);
}

void SfxPlayerCore::get_property_list(List<PropertyInfo> *p_list) const {
    if (bank.is_null()) {
        return;
    }
    for (const Ref<SfxParameter> &parameter : bank->parameters.items) {
        if (parameter.is_valid() && !parameter->parameter_name.is_empty()) {
            p_list->push_back(PropertyInfo(Variant::FLOAT, String(PARAMETERS_PREFIX) + parameter->parameter_name, PROPERTY_HINT_RANGE,
                    vformat("%f,%f,0.001,or_less,or_greater", parameter->min_value, parameter->max_value), PROPERTY_USAGE_EDITOR));
        }
    }
}

bool SfxPlayerCore::set(const StringName &p_name, const Variant &p_value) {
    String name = p_name;
    if (!name.begins_with(PARAMETERS_PREFIX)) {
        return false;
    }
    set_parameter(name.substr(strlen(PARAMETERS_PREFIX)), p_value);
    return true;
}

bool SfxPlayerCore::get(const StringName &p_name, Variant &r_ret) {
    String name = p_name;
    if (!name.begins_with(PARAMETERS_PREFIX) || !player->runtime->has_parameter(name.substr(strlen(PARAMETERS_PREFIX)))) {
        return false;
    }
    r_ret = get_parameter(name.substr(strlen(PARAMETERS_PREFIX)));
    return true;
}

// --- Editor preview ----------------------------------------------------------------------------

void SfxPlayerCore::sanitize_playback_selection() {
    Ref<SfxEvent> event = find_event(playback_effect);
    if (!playback_effect.is_empty() && event.is_null()) {
        playback_effect = playback_automation = StringName();
        return;
    }
    if (playback_automation.is_empty() || event.is_null()) {
        return;
    }
    for (const Ref<SfxAutomation> &automation : event->automations.items) {
        if (automation.is_valid() && automation->parameter_name == playback_automation) {
            return;
        }
    }
    for (const Ref<SfxParameterModulation> &modulation : event->parameter_modulations.items) {
        if (modulation.is_valid() && modulation->parameter_name == playback_automation) {
            return;
        }
    }
    playback_automation = StringName();
}

void SfxPlayerCore::notify_playback_property_list_changed() {
    if (editor()) {
        owner->notify_property_list_changed();
    }
}

// The editor preview follows edits of the bank's events and automations
void SfxPlayerCore::watch_sources(bool p_watch) {
    Callable changed(owner, "_sfx_source_changed");
    for (const Ref<Resource> &resource : watched) {
        if (resource.is_valid() && resource->is_connected("changed", changed)) {
            resource->disconnect("changed", changed);
        }
    }
    watched.clear();
    if (!p_watch || !editor() || bank.is_null()) {
        return;
    }
    for (const Ref<SfxEvent> &event : bank->events.items) {
        if (event.is_null()) {
            continue;
        }
        watched.push_back(event);
        for (const Ref<SfxAutomation> &automation : event->automations.items) {
            if (automation.is_valid()) {
                watched.push_back(automation);
            }
        }
    }
    for (const Ref<Resource> &resource : watched) {
        if (!resource->is_connected("changed", changed)) {
            resource->connect("changed", changed);
        }
    }
}

void SfxPlayerCore::source_changed() {
    sanitize_playback_selection();
    prepare_bank();
    sync_values();
}

void SfxPlayerCore::sync_editor_playback() {
    if (!editor() || !owner->is_inside_tree()) {
        return;
    }
    bool config_changed = playback_enabled != preview_enabled || playback_effect != preview_effect || playback_automation != preview_automation;
    bool value_changed = !Math::is_equal_approx(playback_automation_value, preview_value);
    if (!config_changed && !value_changed) {
        return;
    }
    bool was_playing = preview_enabled && !preview_effect.is_empty();
    StringName was_effect = preview_effect;
    preview_enabled = playback_enabled;
    preview_effect = playback_effect;
    preview_automation = playback_automation;
    preview_value = playback_automation_value;
    if (!playback_enabled || playback_effect.is_empty()) {
        if (was_playing) {
            stop(was_effect, false);
        } else {
            clear();
        }
        return;
    }
    Dictionary parameters;
    if (!playback_automation.is_empty()) {
        parameters[playback_automation] = playback_automation_value;
    }
    if (config_changed) {
        clear();
        play(playback_effect, 0.0, parameters);
    } else if (!playback_automation.is_empty()) {
        modulate(playback_effect, parameters);
    }
}

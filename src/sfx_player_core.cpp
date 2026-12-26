#include "sfx_player_core.hpp"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/viewport.hpp>

using namespace godot;

static bool editor() {
    return Engine::get_singleton()->is_editor_hint();
}

SfxPlayerCore::SfxPlayerCore(Node *p_owner) :
        owner(p_owner), server(GndSfxServer::get_singleton()), player(server->player_create()) {
    server->player_set_finished_callback(player, Callable(p_owner, "emit_signal").bind(StringName("finished")));
    server->player_set_paused(player, true); // until it is in the tree
}

SfxPlayerCore::~SfxPlayerCore() {
    server->player_free(player);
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
            server->player_set_viewport(player, owner->get_viewport());
            server->player_set_paused(player, !owner->can_process());
            break;
        case Node::NOTIFICATION_READY:
            watch_sources(true);
            sync_values(true); // a bank with triggers or derived parameters has work before any play()
            break;
        case Node::NOTIFICATION_EXIT_TREE: // it is silent and its time stands; back in, it plays on
            watch_sources(false);
            server->player_set_paused(player, true);
            server->player_set_viewport(player, nullptr);
            break;
        case Node::NOTIFICATION_PAUSED:
        case Node::NOTIFICATION_UNPAUSED:
        case Node::NOTIFICATION_DISABLED:
        case Node::NOTIFICATION_ENABLED:
            server->player_set_paused(player, !owner->is_inside_tree() || !owner->can_process());
            break;
    }
}

void SfxPlayerCore::set_bank(const Ref<SfxBank> &p_bank) {
    watch_sources(false);
    server->player_set_bank(player, p_bank);
    watch_sources(owner->is_inside_tree());
    sanitize_playback_selection();
    owner->notify_property_list_changed();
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
    server->player_sync(player, p_rebuild);
    sync_editor_playback();
}

Ref<SfxEvent> SfxPlayerCore::find_event(const StringName &p_name) const {
    Ref<SfxBank> bank = server->player_get_bank(player);
    return bank.is_valid() && !p_name.is_empty() ? bank->get_event(p_name) : Ref<SfxEvent>();
}

// --- Inspector ---------------------------------------------------------------------------------

static const char *PARAMETERS_PREFIX = "parameters/";

void SfxPlayerCore::validate_property(PropertyInfo &p_property) const {
    if (p_property.name != StringName("playback_effect") && p_property.name != StringName("playback_automation")) {
        return;
    }
    Ref<SfxBank> bank = server->player_get_bank(player);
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
    Ref<SfxBank> bank = server->player_get_bank(player);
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
    server->player_set_parameter(player, name.substr(strlen(PARAMETERS_PREFIX)), p_value);
    return true;
}

bool SfxPlayerCore::get(const StringName &p_name, Variant &r_ret) {
    String name = p_name;
    if (!name.begins_with(PARAMETERS_PREFIX) || !server->player_has_parameter(player, name.substr(strlen(PARAMETERS_PREFIX)))) {
        return false;
    }
    r_ret = server->player_get_parameter(player, name.substr(strlen(PARAMETERS_PREFIX)));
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
    Ref<SfxBank> bank = server->player_get_bank(player);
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
            server->player_stop(player, was_effect);
        } else {
            server->player_clear(player);
        }
        return;
    }
    Dictionary parameters;
    if (!playback_automation.is_empty()) {
        parameters[playback_automation] = playback_automation_value;
    }
    if (config_changed) {
        server->player_clear(player);
        server->player_play(player, playback_effect, parameters);
    } else if (!playback_automation.is_empty()) {
        server->player_modulate(player, playback_effect, parameters);
    }
}

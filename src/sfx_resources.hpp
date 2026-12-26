#pragma once

// The data of a sound bank. Plain values with public fields: the playback runtime reads them
// directly on the control thread, the setters (main thread, editor/inspector) store under SfxLock
// and emit `changed`. Arrays of resources keep a C++ mirror (RefList) so a tick never converts Variants.

#include "sfx_lock.hpp"

#include <godot_cpp/classes/audio_stream.hpp>
#include <godot_cpp/classes/audio_stream_generator_playback.hpp>
#include <godot_cpp/classes/curve.hpp>
#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/gdvirtual.gen.inc>
#include <godot_cpp/templates/hash_map.hpp>
#include <godot_cpp/templates/local_vector.hpp>
#include <godot_cpp/variant/typed_array.hpp>

#include <random>

namespace godot {

// A resource array as the inspector sees it plus the same refs for C++. Assign, never mutate in place
template <class T> struct RefList {
    TypedArray<T> array;
    LocalVector<Ref<T>> items;
    void set(const TypedArray<T> &p_array) {
        array = p_array;
        items.clear();
        for (int64_t i = 0; i < p_array.size(); i++) {
            items.push_back(p_array[i]);
        }
    }
};

#define SFX_VALUE(m_type, m_name, m_default)                                                       \
public:                                                                                            \
    m_type m_name = m_default;                                                                     \
    void set_##m_name(m_type p_value) {                                                            \
        {                                                                                          \
            SfxLock lock;                                                                          \
            m_name = p_value;                                                                      \
        }                                                                                          \
        emit_changed();                                                                            \
    }                                                                                              \
    m_type get_##m_name() const { return m_name; }

// A Curve is the engine's: the inspector and the game change it with no lock of ours. The control thread
// reads a copy, made anew after every change
#define SFX_CURVE(m_name)                                                                          \
public:                                                                                            \
    Ref<Curve> m_name, m_name##_source;                                                            \
    void read_##m_name() {                                                                         \
        Ref<Curve> copy = m_name##_source.is_valid() ? m_name##_source->duplicate() : Ref<Resource>();\
        SfxLock lock;                                                                              \
        m_name = copy;                                                                             \
    }                                                                                              \
    void set_##m_name(const Ref<Curve> &p_value) {                                                 \
        Callable changed = callable_mp(this, &self_type::read_##m_name);                           \
        if (m_name##_source.is_valid()) {                                                          \
            m_name##_source->disconnect("changed", changed);                                       \
        }                                                                                          \
        m_name##_source = p_value;                                                                 \
        if (p_value.is_valid()) {                                                                  \
            p_value->connect("changed", changed);                                                  \
        }                                                                                          \
        read_##m_name();                                                                           \
        emit_changed();                                                                            \
    }                                                                                              \
    Ref<Curve> get_##m_name() const { return m_name##_source; }

#define SFX_LIST(m_type, m_name)                                                                   \
public:                                                                                            \
    RefList<m_type> m_name;                                                                        \
    void set_##m_name(const TypedArray<m_type> &p_value) {                                         \
        {                                                                                          \
            SfxLock lock;                                                                          \
            m_name.set(p_value);                                                                   \
        }                                                                                          \
        emit_changed();                                                                            \
    }                                                                                              \
    TypedArray<m_type> get_##m_name() const { return m_name.array; }

// Mixer channel of clips: mute/solo/volume and an ADSR of its own
class SfxTrack : public Resource {
    GDCLASS(SfxTrack, Resource);
    SFX_VALUE(StringName, track_name, StringName())
    SFX_VALUE(double, volume_db, 0.0)
    SFX_VALUE(bool, mute, false)
    SFX_VALUE(bool, solo, false)
    SFX_VALUE(bool, adsr_enabled, false)
    SFX_VALUE(double, attack, 0.0)
    SFX_VALUE(double, decay, 0.0)
    SFX_VALUE(double, sustain, 1.0)
    SFX_VALUE(double, release, 0.0)

protected:
    static void _bind_methods();
};

// The part of its stream a clip plays; `anchor` (seconds into it) falls on the clip's offset
struct SfxTake {
    double start = 0.0, length = 0.0; // length 0: to the stream's end
    double anchor = 0.0, gain = 1.0, pitch = 1.0;
    double rate = 1.0; // of the way to the anchor: `pitch` and the clip's pitch_curve
    bool loop = false; // it laps until stopped, the end of a lap mixed over `crossfade` into the next
    double crossfade = 0.0;
};

class SfxClip : public Resource {
    GDCLASS(SfxClip, Resource);

public:
    enum TriggerMode { TRIGGER_TIMELINE, TRIGGER_SUSTAIN };
    // an SfxGeneratorPlayback (declared after this class, which it takes as an argument)
    SFX_VALUE(Ref<Resource>, generator_playback, Ref<Resource>())
    SFX_VALUE(double, offset, 0.0)
    SFX_VALUE(double, length, 0.0)
    SFX_VALUE(double, stream_offset, 0.0)
    SFX_VALUE(double, phase_offset, 0.0)
    SFX_CURVE(fade_in_curve)
    SFX_CURVE(fade_out_curve)
    SFX_CURVE(pitch_curve)
    SFX_VALUE(TriggerMode, trigger_mode, TRIGGER_TIMELINE)
    SFX_VALUE(bool, bookend, false)
    SFX_VALUE(bool, cut, true)
    // a looping timeline clip cut short by its length fades out towards that end too
    SFX_VALUE(bool, fade_at_length, false)
    SFX_VALUE(Ref<SfxTrack>, track, Ref<SfxTrack>())

public:
    Ref<AudioStream> stream;
    void set_stream(const Ref<AudioStream> &p_stream);
    Ref<AudioStream> get_stream() const { return stream; }
    // Where a take begins on the timeline
    double begin(const SfxTake &p_take) const { return offset - p_take.anchor / p_take.rate; }
    // What an editor draws of the stream, the same every time
    virtual SfxTake slice() const { return SfxTake{ MAX(stream_offset, 0.0), MAX(length, 0.0) }; }
    // What the next voice plays; under SfxLock
    virtual SfxTake take() { return slice(); }
    virtual bool is_random() const { return false; }
    Vector2 get_slice() const { return Vector2(slice().start, slice().length); }

protected:
    static void _bind_methods();
};

// One take in a recording that holds several
class SfxRegion : public Resource {
    GDCLASS(SfxRegion, Resource);
    SFX_VALUE(double, start, 0.0)
    SFX_VALUE(double, length, 0.0)
    SFX_VALUE(double, anchor, 0.0)
    SFX_VALUE(double, gain_db, 0.0)
    SFX_VALUE(double, weight, 1.0) // how often against the others; 0: never
    SFX_VALUE(bool, loop, false) // whatever the stream's own loop is
    SFX_VALUE(double, loop_crossfade, 0.0)

public:
    SfxTake take() const {
        return SfxTake{ MAX(start, 0.0), MAX(length, 0.0), MAX(anchor, 0.0), Math::db_to_linear(gain_db), 1.0, 1.0, loop, MAX(loop_crossfade, 0.0) };
    }

protected:
    static void _bind_methods();
};

// A clip whose every voice plays one region of the one stream, chosen by playback_mode.
// The regions stand in for stream_offset and, on a timeline, for length
class SfxRandomClip : public SfxClip {
    GDCLASS(SfxRandomClip, SfxClip);

public:
    // SHUFFLE: every region once before any comes back; SEQUENTIAL: in their order, over and over
    enum PlaybackMode { RANDOM_NO_REPEATS, RANDOM, SHUFFLE, SEQUENTIAL };
    SFX_VALUE(PlaybackMode, playback_mode, RANDOM_NO_REPEATS)
    SFX_LIST(SfxRegion, regions)
    SFX_VALUE(double, random_pitch, 1.0) // times 1 / random_pitch .. random_pitch
    std::minstd_rand generator{ std::random_device{}() };
    Ref<SfxRegion> last;
    LocalVector<Ref<SfxRegion>> played; // of this round of SHUFFLE

protected:
    LocalVector<Ref<SfxRegion>> choices();

public:
    SfxTake slice() const override;
    SfxTake take() override;
    bool is_random() const override { return true; }

protected:
    static void _bind_methods();
};

class SfxAutomation : public Resource {
    GDCLASS(SfxAutomation, Resource);

public:
    enum CrossfadeMode { LINEAR, EQUAL_POWER };
    SFX_VALUE(CrossfadeMode, crossfade_mode, LINEAR)
    SFX_VALUE(StringName, parameter_name, StringName())
    SFX_LIST(SfxClip, clips)
    SFX_VALUE(double, min_domain, 0.0)
    SFX_VALUE(double, max_domain, 1.0)
    SFX_CURVE(pitch_curve)
    SFX_VALUE(bool, phase_locked, false)
    SFX_VALUE(double, phase_period, 0.0)
    SFX_VALUE(bool, latch_on_start, false)

protected:
    static void _bind_methods();
};

class SfxParameterModulation : public Resource {
    GDCLASS(SfxParameterModulation, Resource);

public:
    enum Target { GAIN, PITCH, UNIT_SIZE };
    SFX_VALUE(StringName, parameter_name, StringName())
    SFX_VALUE(Target, target, GAIN)
    SFX_VALUE(double, min_domain, 0.0)
    SFX_VALUE(double, max_domain, 1.0)
    SFX_VALUE(double, default_value, 0.0)
    SFX_CURVE(curve)

protected:
    static void _bind_methods();
};

class SfxSpatialConfig : public Resource {
    GDCLASS(SfxSpatialConfig, Resource);
    SFX_VALUE(Vector3, position, Vector3())
    SFX_VALUE(int, attenuation_model, 0)
    SFX_VALUE(double, unit_size, 10.0)
    SFX_VALUE(double, max_distance, -1.0)
    SFX_VALUE(double, panning_strength, 1.0)

protected:
    static void _bind_methods();
};

// Starts or stops its event from a parameter of the player (see SfxEvent.triggers)
class SfxParameterTrigger : public Resource {
    GDCLASS(SfxParameterTrigger, Resource);

public:
    enum Mode { GATE, CROSS, STEP, EVERY };
    enum Direction { BOTH, UP, DOWN };
    SFX_VALUE(StringName, parameter, StringName())
    SFX_VALUE(Mode, mode, GATE)
    SFX_VALUE(double, on_threshold, 0.0)
    SFX_VALUE(double, off_threshold, 0.0)
    SFX_VALUE(double, step, 1.0)
    SFX_VALUE(Direction, direction, BOTH)
    SFX_VALUE(double, min_interval, 0.0)
    SFX_VALUE(double, resume_offset, 0.0)
    // A fire is skipped while the event still plays (MaSzyna's exclusive sounds)
    SFX_VALUE(bool, exclusive, false)

protected:
    static void _bind_methods();
};

class SfxEvent : public Resource {
    GDCLASS(SfxEvent, Resource);
    SFX_LIST(SfxClip, clips)
    SFX_LIST(SfxTrack, tracks)
    SFX_VALUE(Ref<SfxTrack>, master_track, Ref<SfxTrack>())
    SFX_VALUE(bool, polyphony_enabled, true)
    SFX_VALUE(bool, adsr_enabled, false)
    SFX_VALUE(double, attack, 0.0)
    SFX_VALUE(double, decay, 0.0)
    SFX_VALUE(double, sustain, 1.0)
    SFX_VALUE(double, release, 0.0)
    SFX_VALUE(StringName, event_name, StringName())
    SFX_LIST(SfxAutomation, automations)
    SFX_LIST(SfxParameterModulation, parameter_modulations)
    SFX_LIST(SfxParameterTrigger, triggers)
    SFX_VALUE(Ref<SfxSpatialConfig>, spatial_config, Ref<SfxSpatialConfig>())
    SFX_VALUE(double, start_fraction, 0.0)
    SFX_VALUE(double, pitch_variation, 1.0)

public:
    // Every clip of its timeline and its automations
    template <class F> void each_clip(F p_visit) const {
        for (const Ref<SfxClip> &clip : clips.items) {
            if (clip.is_valid()) {
                p_visit(clip);
            }
        }
        for (const Ref<SfxAutomation> &automation : automations.items) {
            for (uint32_t i = 0; automation.is_valid() && i < automation->clips.items.size(); i++) {
                if (automation->clips.items[i].is_valid()) {
                    p_visit(automation->clips.items[i]);
                }
            }
        }
    }

protected:
    static void _bind_methods();
};

// A parameter of the player, declared by the bank: every event of the bank reads it
class SfxParameter : public Resource {
    GDCLASS(SfxParameter, Resource);
    SFX_VALUE(StringName, parameter_name, StringName())
    SFX_VALUE(double, min_value, 0.0)
    SFX_VALUE(double, max_value, 1.0)
    SFX_VALUE(double, default_value, 0.0)

protected:
    static void _bind_methods();
};

// A parameter computed from others: an Expression of `inputs` (plus `previous`, its own last value,
// and `delta`, the seconds since), then a filter over time
class SfxDerivedParameter : public Resource {
    GDCLASS(SfxDerivedParameter, Resource);

public:
    enum Filter { NONE, SMOOTH, DERIVATIVE };
    SFX_VALUE(StringName, parameter_name, StringName())
    SFX_VALUE(String, expression, String())
    SFX_VALUE(PackedStringArray, inputs, PackedStringArray())
    SFX_VALUE(Filter, filter, NONE)
    SFX_VALUE(double, time_constant, 0.1)

protected:
    static void _bind_methods();
};

class SfxBank : public Resource {
    GDCLASS(SfxBank, Resource);
    SFX_LIST(SfxParameter, parameters)
    SFX_LIST(SfxDerivedParameter, derived_parameters)

public:
    RefList<SfxEvent> events;
    HashMap<StringName, Ref<SfxEvent>> event_cache;
    void set_events(const TypedArray<SfxEvent> &p_events);
    TypedArray<SfxEvent> get_events() const { return events.array; }
    Ref<SfxEvent> get_event(const StringName &p_name) const;

protected:
    static void _bind_methods();
};

// Base of a synthesized clip (an AudioStreamGenerator stream). One resource may serve many voices
// at once, so per-voice state lives in what _create_state returns. _update runs on the control thread
class SfxGeneratorPlayback : public Resource {
    GDCLASS(SfxGeneratorPlayback, Resource);

public:
    GDVIRTUAL2R(Variant, _create_state, Ref<AudioStreamGeneratorPlayback>, Ref<SfxClip>)
    GDVIRTUAL2(_update, Variant, Dictionary)
    GDVIRTUAL1(_cleanup, Variant)

protected:
    static void _bind_methods();
};

// Loop handling of the stream types that have one (WAV, Ogg Vorbis, MP3)
class SfxStreamLoopSupport : public Object {
    GDCLASS(SfxStreamLoopSupport, Object);

public:
    static bool is_looping(const Ref<AudioStream> &p_stream);
    static void set_looping(const Ref<AudioStream> &p_stream, bool p_enabled);
    static bool supports_persisted_loop_offset(const Ref<AudioStream> &p_stream);
    static bool set_persisted_loop_offset(const Ref<AudioStream> &p_stream, double p_offset);
    // Where a looping stream wraps, in seconds: x the loop start, y its end
    static Vector2 get_loop_region(const Ref<AudioStream> &p_stream);

protected:
    static void _bind_methods();
};

} // namespace godot

VARIANT_ENUM_CAST(SfxClip::TriggerMode);
VARIANT_ENUM_CAST(SfxRandomClip::PlaybackMode);
VARIANT_ENUM_CAST(SfxAutomation::CrossfadeMode);
VARIANT_ENUM_CAST(SfxParameterModulation::Target);
VARIANT_ENUM_CAST(SfxParameterTrigger::Mode);
VARIANT_ENUM_CAST(SfxParameterTrigger::Direction);
VARIANT_ENUM_CAST(SfxDerivedParameter::Filter);

#pragma once

// The audio-thread half of the mixer: voices as plain structs, rendered to the sample. Nothing here
// allocates, locks or touches a Ref while it mixes. The control side (SfxMixer) sends commands that
// carry the frame they happen at; a voice executes its own in order. What a command points to (PCM,
// a ring) is kept alive by the control side until the voice's id comes back through pop_freed().

#include "sfx_source.hpp"

#include <atomic>
#include <chrono>
#include <memory>

namespace godot {

// Single producer, single consumer
template <class T, uint32_t N> class SfxQueue {
    std::unique_ptr<T[]> items{ new T[N] };
    std::atomic<uint32_t> head{ 0 }, tail{ 0 };

public:
    bool push(const T &p_item) {
        uint32_t at = tail.load(std::memory_order_relaxed);
        if (at - head.load(std::memory_order_acquire) == N) {
            return false;
        }
        items[at % N] = p_item;
        tail.store(at + 1, std::memory_order_release);
        return true;
    }
    bool pop(T &r_item) {
        uint32_t at = head.load(std::memory_order_relaxed);
        if (at == tail.load(std::memory_order_acquire)) {
            return false;
        }
        r_item = items[at % N];
        head.store(at + 1, std::memory_order_release);
        return true;
    }
};

// Decoded ahead by the control side, read by one voice. Frames are counted from the ring's start
struct SfxRing {
    static constexpr uint64_t FRAMES = 16384;
    std::unique_ptr<SfxStereo[]> data{ new SfxStereo[FRAMES] };
    std::atomic<uint64_t> read{ 0 }, write{ 0 };
    std::atomic<bool> ended{ false };
};

// How a voice is heard: from its place in the world, or straight through
struct SfxPan {
    float left = 1.0f, right = 1.0f;
    bool spatial = false; // the quieter it is heard, the duller
    float low = 1.0f, high = 1.0f; // how much of the lows and the highs what stands in the way lets through
};

struct SfxCommand {
    enum Type { START, STOP, GAIN, RATE, RELEASE_LOOP, PAN, BUS, PAUSE, RESUME };
    Type type = STOP;
    int voice = 0;
    int64_t at = 0; // frame of the mixer's clock
    int ramp = 0; // frames GAIN and PAN take to get there
    int bus = 0;
    float gain = 0.0f;
    double rate = 1.0; // source frames per output frame
    double position = 0.0; // START: source frames
    bool loop = false;
    int64_t loop_begin = 0, loop_end = 0;
    int64_t loop_crossfade = 0; // the frames before loop_begin mixed into those before loop_end
    const SfxPcm *pcm = nullptr;
    SfxRing *ring = nullptr;
    SfxPan pan;
};

class SfxVoiceMixer {
public:
    static constexpr int MAX_VOICES = 1024, MAX_BUSES = 32, MAX_BLOCK = 4096;
    static constexpr int EDGE = 64; // frames a cut or a pause takes, so that it does not click
    static constexpr uint32_t COMMANDS = 16384;
    static constexpr double SHELF_HZ = 5000.0; // AudioStreamPlayer3D.attenuation_filter_cutoff_hz
    static constexpr double SHELF_DB = -24.0; // AudioStreamPlayer3D.attenuation_filter_db
    static constexpr double OCCLUDED_HZ = 800.0; // where a wall's lows end and its highs begin

    SfxVoiceMixer();

    // Control side
    void configure(double p_mix_rate, int p_max_real_voices);
    bool push(const SfxCommand &p_command) { return commands.push(p_command); }
    bool pop_freed(int &r_voice) { return freed.pop(r_voice); }
    int64_t get_clock() const { return clock.load(std::memory_order_acquire); }
    void add_bus(int p_bus); // before anything is sent to it

    // Audio side: one bus's part of the block. r_position is the caller's own, 0 at first; whoever
    // comes first in a pass renders the block of every bus
    void pull(int p_bus, SfxStereo *r_frames, int p_frames, int64_t &r_position);

    // Counters, read by anyone
    std::atomic<uint32_t> late{ 0 }, underruns{ 0 }, playing{ 0 }, audible{ 0 };
    // Frames the audio driver takes in one go (several blocks at once, more often than not): what is
    // sent less than this ahead may come too late. Forgets a one-off, like the driver's first fill
    std::atomic<float> burst{ 0.0f };

private:
    struct Ramp {
        float value = 0.0f, target = 0.0f, step = 0.0f;
        int left = 0;
        void set(float p_value) {
            value = target = p_value;
            left = 0;
        }
        void go(float p_target, int p_frames) {
            target = p_target;
            left = p_frames;
            step = p_frames > 0 ? (p_target - value) / float(p_frames) : 0.0f;
            value = p_frames > 0 ? value : p_target;
        }
        float next() {
            float now = value;
            if (left > 0) {
                value = --left == 0 ? target : value + step;
            }
            return now;
        }
        void skip(int p_frames) {
            int frames = MIN(p_frames, left);
            left -= frames;
            value = left == 0 ? target : value + step * float(frames);
        }
        float peak() const { return MAX(value, target); }
    };
    // A high shelf (the engine's AudioFilterSW::HIGHSHELF at resonance 1), tuned once per segment
    struct Shelf {
        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
        SfxStereo x1, x2, y1, y2;
        void tune(double p_hz, double p_gain, double p_rate);
        SfxStereo run(const SfxStereo &p_in) {
            SfxStereo out;
            out.left = b0 * p_in.left + b1 * x1.left + b2 * x2.left - a1 * y1.left - a2 * y2.left;
            out.right = b0 * p_in.right + b1 * x1.right + b2 * x2.right - a1 * y1.right - a2 * y2.right;
            x2 = x1;
            x1 = p_in;
            y2 = y1;
            y1 = out;
            return out;
        }
    };
    struct Node {
        SfxCommand command;
        int next = -1;
    };
    struct Voice {
        int first = -1, last = -1; // its commands not executed yet
        bool used = false, ended = false, paused = false, stopping = false, loop = false, wrapped = false;
        bool primed = false; // a ring that has delivered: running dry from then on is an underrun
        const SfxPcm *pcm = nullptr;
        SfxRing *ring = nullptr;
        int bus = 0;
        int64_t loop_begin = 0, loop_end = 0, loop_crossfade = 0;
        double position = 0.0, rate = 1.0;
        Ramp gain, left, right, low, high;
        bool spatial = false;
        float edge = 1.0f;
        float weight = 1.0f, weight_target = 1.0f; // 0: virtual, it only keeps its place
        Shelf distance, wall;
        float loudness() const { return gain.peak() * MAX(left.peak(), right.peak()) * MAX(low.peak(), high.peak()); }
    };

    std::unique_ptr<Voice[]> voices{ new Voice[MAX_VOICES] };
    std::unique_ptr<Node[]> nodes{ new Node[COMMANDS] };
    std::unique_ptr<SfxStereo[]> buses[MAX_BUSES];
    std::unique_ptr<float[]> loudness{ new float[MAX_VOICES] };
    int free_node = 0;
    SfxQueue<SfxCommand, COMMANDS> commands;
    SfxQueue<int, MAX_VOICES * 2> freed;
    std::atomic<int64_t> clock{ 0 };
    int64_t block_begin = 0;
    int current_burst = 0;
    std::chrono::steady_clock::time_point rendered_at;
    std::atomic<double> mix_rate{ 44100.0 };
    std::atomic<int> max_real_voices{ 128 };

    void render(int p_frames);
    void measure_burst(int p_frames);
    void drain();
    void choose_audible();
    void execute(Voice &r_voice, int p_index, const SfxCommand &p_command, int64_t p_now);
    void render_voice(Voice &r_voice, int p_index, int p_frames);
    void render_segment(Voice &r_voice, int p_index, SfxStereo *r_out, int p_frames, float p_weight_step);
    void skip_segment(Voice &r_voice, int p_index, int p_frames);
    bool step_edge(Voice &r_voice, int p_index, int p_frames);
    bool fetch(Voice &r_voice, SfxStereo &r_frame);
    void advance(Voice &r_voice, double p_frames);
    void release(Voice &r_voice, int p_index);
};

} // namespace godot

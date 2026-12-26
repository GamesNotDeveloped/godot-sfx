#include "sfx_voice_mixer.hpp"

#include <godot_cpp/core/math.hpp>

#include <algorithm>
#include <cstring>

using namespace godot;

SfxVoiceMixer::SfxVoiceMixer() {
    for (uint32_t i = 0; i < COMMANDS; i++) {
        nodes[i].next = i + 1 < COMMANDS ? int(i + 1) : -1;
    }
}

void SfxVoiceMixer::configure(double p_mix_rate, int p_max_real_voices) {
    mix_rate.store(p_mix_rate, std::memory_order_relaxed);
    max_real_voices.store(p_max_real_voices, std::memory_order_relaxed);
}

void SfxVoiceMixer::add_bus(int p_bus) {
    buses[p_bus].reset(new SfxStereo[MAX_BLOCK]);
}

void SfxVoiceMixer::pull(int p_bus, SfxStereo *r_frames, int p_frames, int64_t &r_position) {
    while (p_frames > 0) {
        int64_t now = clock.load(std::memory_order_relaxed);
        // an output that joined late, or was not mixed for a while, falls in with the others
        r_position = r_position < block_begin || r_position > now ? block_begin : r_position;
        if (r_position == now) {
            render(MIN(p_frames, MAX_BLOCK));
            now = clock.load(std::memory_order_relaxed);
        }
        int frames = int(MIN(int64_t(p_frames), now - r_position));
        memcpy(r_frames, &buses[p_bus][r_position - block_begin], frames * sizeof(SfxStereo));
        r_position += frames;
        r_frames += frames;
        p_frames -= frames;
    }
}

void SfxVoiceMixer::measure_burst(int p_frames) {
    std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    bool same = std::chrono::duration<double>(now - rendered_at).count() < 0.5 * p_frames / mix_rate.load(std::memory_order_relaxed);
    current_burst = (same ? current_burst : 0) + p_frames;
    rendered_at = now;
    float largest = burst.load(std::memory_order_relaxed), frames = float(MIN(current_burst, 16384));
    burst.store(frames >= largest ? frames : largest - (largest - frames) / 2048.0f, std::memory_order_relaxed);
}

void SfxVoiceMixer::render(int p_frames) {
    measure_burst(p_frames);
    drain();
    block_begin = clock.load(std::memory_order_relaxed);
    for (std::unique_ptr<SfxStereo[]> &bus : buses) {
        if (bus) {
            std::fill_n(bus.get(), p_frames, SfxStereo());
        }
    }
    choose_audible();
    for (int i = 0; i < MAX_VOICES; i++) {
        if (voices[i].used || voices[i].first != -1) {
            render_voice(voices[i], i, p_frames);
        }
    }
    clock.store(block_begin + p_frames, std::memory_order_release);
}

// Hands every command to its voice; with no node left the rest waits in the queue
void SfxVoiceMixer::drain() {
    while (free_node != -1) {
        int index = free_node;
        if (!commands.pop(nodes[index].command)) {
            return;
        }
        free_node = nodes[index].next;
        nodes[index].next = -1;
        Voice &voice = voices[nodes[index].command.voice];
        (voice.first == -1 ? voice.first : nodes[voice.last].next) = index;
        voice.last = index;
    }
}

// The loudest are mixed, the others only keep their place and come back where they would have been
void SfxVoiceMixer::choose_audible() {
    int count = 0;
    for (int i = 0; i < MAX_VOICES; i++) {
        const Voice &voice = voices[i];
        if (voice.used && !voice.ended && !voice.paused) {
            loudness[count++] = voice.loudness();
        }
    }
    int limit = max_real_voices.load(std::memory_order_relaxed);
    float threshold = 0.0f;
    int ties = 0; // of the voices just as loud as the threshold, how many there is still room for
    if (count > limit) {
        std::nth_element(loudness.get(), loudness.get() + limit, loudness.get() + count, [](float a, float b) { return a > b; });
        threshold = loudness[limit];
        ties = int(std::count(loudness.get(), loudness.get() + limit, threshold));
    }
    int heard = 0;
    for (int i = 0; i < MAX_VOICES; i++) {
        Voice &voice = voices[i];
        if (voice.used) {
            bool plays = !voice.ended && !voice.paused;
            bool chosen = count <= limit || voice.loudness() > threshold || (plays && voice.loudness() == threshold && ties-- > 0);
            voice.weight_target = chosen ? 1.0f : 0.0f;
            heard += chosen && plays;
        }
    }
    playing.store(count, std::memory_order_relaxed);
    audible.store(heard, std::memory_order_relaxed);
}

void SfxVoiceMixer::execute(Voice &r_voice, int p_index, const SfxCommand &p_command, int64_t p_now) {
    switch (p_command.type) {
        case SfxCommand::START: {
            r_voice.used = true;
            r_voice.ended = r_voice.paused = r_voice.stopping = r_voice.wrapped = r_voice.primed = false;
            r_voice.pcm = p_command.pcm;
            r_voice.ring = p_command.ring;
            r_voice.bus = p_command.bus;
            r_voice.loop = p_command.loop;
            r_voice.loop_begin = p_command.loop_begin;
            r_voice.loop_end = p_command.loop_end;
            r_voice.loop_crossfade = p_command.loop_crossfade;
            r_voice.position = p_command.position;
            r_voice.rate = p_command.rate;
            r_voice.gain.set(p_command.gain);
            r_voice.left.set(p_command.pan.left);
            r_voice.right.set(p_command.pan.right);
            r_voice.low.set(p_command.pan.low);
            r_voice.high.set(p_command.pan.high);
            r_voice.spatial = p_command.pan.spatial;
            r_voice.weight = r_voice.weight_target = 1.0f;
            r_voice.distance = r_voice.wall = Shelf();
            if (p_now > p_command.at) {
                // late: it joins where it should be by now, in step with what started on time
                late.fetch_add(1, std::memory_order_relaxed);
                advance(r_voice, double(p_now - p_command.at) * r_voice.rate);
            }
            // a recording's own beginning is left alone, one joined in the middle does not click
            r_voice.edge = r_voice.position >= 1.0 ? 0.0f : 1.0f;
        } break;
        case SfxCommand::STOP:
            r_voice.stopping = true;
            if (r_voice.ended || r_voice.edge <= 0.0f || r_voice.weight <= 0.0f || r_voice.gain.value <= 0.0f) {
                release(r_voice, p_index);
            }
            break;
        case SfxCommand::GAIN:
            r_voice.gain.go(p_command.gain, p_command.ramp);
            break;
        case SfxCommand::RATE:
            r_voice.rate = p_command.rate;
            break;
        case SfxCommand::RELEASE_LOOP:
            r_voice.loop = false;
            if (r_voice.position <= double(r_voice.loop_end - r_voice.loop_crossfade)) {
                r_voice.loop_crossfade = 0; // one under way is finished
            }
            break;
        case SfxCommand::PAN:
            r_voice.left.go(p_command.pan.left, p_command.ramp);
            r_voice.right.go(p_command.pan.right, p_command.ramp);
            r_voice.low.go(p_command.pan.low, p_command.ramp);
            r_voice.high.go(p_command.pan.high, p_command.ramp);
            r_voice.spatial = p_command.pan.spatial;
            break;
        case SfxCommand::BUS:
            r_voice.bus = p_command.bus;
            break;
        case SfxCommand::PAUSE:
            r_voice.paused = true;
            break;
        case SfxCommand::RESUME:
            r_voice.paused = false;
            break;
    }
}

void SfxVoiceMixer::release(Voice &r_voice, int p_index) {
    r_voice.used = false;
    r_voice.pcm = nullptr;
    r_voice.ring = nullptr;
    freed.push(p_index); // holds twice the ids there are: never full
}

void SfxVoiceMixer::render_voice(Voice &r_voice, int p_index, int p_frames) {
    float weight_step = (r_voice.weight_target - r_voice.weight) / float(p_frames);
    for (int done = 0; done < p_frames;) {
        while (r_voice.first != -1 && nodes[r_voice.first].command.at <= block_begin + done) {
            int index = r_voice.first;
            bool starts = nodes[index].command.type == SfxCommand::START;
            r_voice.first = nodes[index].next;
            execute(r_voice, p_index, nodes[index].command, block_begin + done);
            weight_step = starts ? 0.0f : weight_step;
            nodes[index].next = free_node;
            free_node = index;
        }
        int frames = p_frames - done;
        if (r_voice.first != -1) {
            frames = int(MIN(int64_t(frames), nodes[r_voice.first].command.at - block_begin - done));
        }
        if (r_voice.used && !r_voice.ended) {
            if (r_voice.paused && r_voice.edge <= 0.0f) {
                // frozen where it is
            } else if ((r_voice.weight <= 0.0f && weight_step <= 0.0f) || r_voice.loudness() <= 0.0f) {
                skip_segment(r_voice, p_index, frames);
            } else {
                render_segment(r_voice, p_index, &buses[r_voice.bus][done], frames, weight_step);
            }
        }
        done += frames;
    }
    r_voice.weight = r_voice.weight_target;
}

// The short fades of a cut, a pause and a start in the middle. False: the voice is gone
bool SfxVoiceMixer::step_edge(Voice &r_voice, int p_index, int p_frames) {
    bool down = r_voice.stopping || r_voice.paused;
    r_voice.edge = CLAMP(r_voice.edge + (down ? -1.0f : 1.0f) * float(p_frames) / float(EDGE), 0.0f, 1.0f);
    if (r_voice.stopping && r_voice.edge <= 0.0f) {
        release(r_voice, p_index);
        return false;
    }
    return true;
}

void SfxVoiceMixer::skip_segment(Voice &r_voice, int p_index, int p_frames) {
    r_voice.gain.skip(p_frames);
    r_voice.left.skip(p_frames);
    r_voice.right.skip(p_frames);
    r_voice.low.skip(p_frames);
    r_voice.high.skip(p_frames);
    advance(r_voice, p_frames * r_voice.rate);
    if (step_edge(r_voice, p_index, p_frames) && r_voice.ended && r_voice.stopping) {
        release(r_voice, p_index);
    }
}

void SfxVoiceMixer::advance(Voice &r_voice, double p_frames) {
    r_voice.position += p_frames;
    if (r_voice.ring) {
        uint64_t written = r_voice.ring->write.load(std::memory_order_acquire);
        if (r_voice.position >= double(written)) {
            r_voice.position = double(written);
            r_voice.ended = r_voice.ring->ended.load(std::memory_order_acquire);
        }
        r_voice.ring->read.store(uint64_t(MAX(r_voice.position - 1.0, 0.0)), std::memory_order_release);
        return;
    }
    if (r_voice.loop && r_voice.position >= double(r_voice.loop_end)) {
        double length = double(MAX(r_voice.loop_end - r_voice.loop_begin, int64_t(1)));
        r_voice.position = double(r_voice.loop_begin) + std::fmod(r_voice.position - double(r_voice.loop_begin), length);
        r_voice.wrapped = true;
    }
    r_voice.ended = !r_voice.loop && r_voice.position >= double(r_voice.pcm->frames);
}

// Cubic between p_at[1] and p_at[2], exact on them
static SfxStereo interpolate(const SfxStereo *p_at, float p_mu, bool p_stereo) {
    if (p_mu <= 0.0f) {
        return p_at[1];
    }
    auto cubic = [p_mu](float y0, float y1, float y2, float y3) {
        float a = 0.5f * (3.0f * (y1 - y2) + y3 - y0), b = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3, c = 0.5f * (y2 - y0);
        return ((a * p_mu + b) * p_mu + c) * p_mu + y1;
    };
    SfxStereo frame;
    frame.left = cubic(p_at[0].left, p_at[1].left, p_at[2].left, p_at[3].left);
    frame.right = p_stereo ? cubic(p_at[0].right, p_at[1].right, p_at[2].right, p_at[3].right) : frame.left;
    return frame;
}

static SfxStereo read(const SfxPcm &p_pcm, double p_position) {
    int64_t index = int64_t(p_position);
    SfxStereo at[4];
    if (index > 0 && index + 2 < p_pcm.frames) {
        p_pcm.get4(index - 1, at);
    } else {
        for (int i = 0; i < 4; i++) {
            at[i] = p_pcm.get(index - 1 + i);
        }
    }
    return interpolate(at, float(p_position - double(index)), p_pcm.stereo);
}

// The frame at the voice's position, cubic between the recording's own (exact on them). False: a
// ring that has not got it yet
bool SfxVoiceMixer::fetch(Voice &r_voice, SfxStereo &r_frame) {
    if (r_voice.pcm && r_voice.loop_crossfade > 0) { // the recording runs on across the seam
        r_frame = read(*r_voice.pcm, r_voice.position);
        double way = (r_voice.position - double(r_voice.loop_end - r_voice.loop_crossfade)) / double(r_voice.loop_crossfade);
        if (way > 0.0) {
            r_frame = sfx_crossfade(r_frame, read(*r_voice.pcm, r_voice.position - double(r_voice.loop_end - r_voice.loop_begin)), float(MIN(way, 1.0)));
        }
        return true;
    }
    int64_t index = int64_t(r_voice.position);
    float mu = float(r_voice.position - double(index));
    SfxStereo at[4];
    if (r_voice.ring) {
        int64_t written = int64_t(r_voice.ring->write.load(std::memory_order_acquire));
        if (index + 2 >= written && !r_voice.ring->ended.load(std::memory_order_acquire)) {
            return false;
        }
        for (int i = 0; i < 4; i++) {
            int64_t frame = index - 1 + i;
            at[i] = frame < 0 || frame >= written ? SfxStereo() : r_voice.ring->data[frame % SfxRing::FRAMES];
        }
        r_voice.primed = true;
    } else if (index > (r_voice.wrapped ? r_voice.loop_begin : 0) && index + 2 < (r_voice.loop ? r_voice.loop_end : r_voice.pcm->frames)) {
        r_voice.pcm->get4(index - 1, at); // nearly always: no edge in sight
    } else {
        for (int i = 0; i < 4; i++) {
            int64_t frame = index - 1 + i;
            int64_t length = r_voice.loop_end - r_voice.loop_begin;
            if (r_voice.loop && frame >= r_voice.loop_end) {
                frame = r_voice.loop_begin + (frame - r_voice.loop_end) % MAX(length, int64_t(1));
            } else if (r_voice.wrapped && frame < r_voice.loop_begin) {
                frame += length;
            }
            at[i] = r_voice.pcm->get(frame);
        }
    }
    r_frame = interpolate(at, mu, !r_voice.pcm || r_voice.pcm->stereo);
    return true;
}

void SfxVoiceMixer::Shelf::tune(double p_hz, double p_gain, double p_rate) {
    double omega = Math::TAU * MIN(p_hz, p_rate * 0.49) / p_rate, s = std::sin(omega), c = std::cos(omega), g = p_gain, beta = std::sqrt(g);
    double a0 = (g + 1.0) - (g - 1.0) * c + beta * s;
    b0 = float(g * ((g + 1.0) + (g - 1.0) * c + beta * s) / a0);
    b1 = float(-2.0 * g * ((g - 1.0) + (g + 1.0) * c) / a0);
    b2 = float(g * ((g + 1.0) + (g - 1.0) * c - beta * s) / a0);
    a1 = float(2.0 * ((g - 1.0) - (g + 1.0) * c) / a0);
    a2 = float(((g + 1.0) - (g - 1.0) * c - beta * s) / a0);
}

void SfxVoiceMixer::render_segment(Voice &r_voice, int p_index, SfxStereo *r_out, int p_frames, float p_weight_step) {
    // As AudioStreamPlayer3D has it, the quieter a sound is heard, for its gain and its distance (left and
    // right share its power), the duller; what stands in the way has a shelf of its own
    bool filtered = r_voice.spatial, walled = filtered && MIN(r_voice.low.value, r_voice.high.value) < 0.999f;
    if (filtered) {
        double rate = mix_rate.load(std::memory_order_relaxed), level = r_voice.gain.value * std::hypot(r_voice.left.value, r_voice.right.value);
        r_voice.distance.tune(SHELF_HZ, Math::db_to_linear((1.0 - MIN(1.0, level)) * SHELF_DB), rate);
        r_voice.wall.tune(OCCLUDED_HZ, std::sqrt(CLAMP(r_voice.high.value / MAX(r_voice.low.value, 1e-6f), 0.001f, 1000.0f)), rate); // the engine's formula squares it
        r_voice.high.skip(p_frames);
    }
    double edge = r_voice.ring ? 0.0 : double(r_voice.loop ? r_voice.loop_end : r_voice.pcm->frames);
    for (int i = 0; i < p_frames; i++) {
        SfxStereo frame;
        bool ready = fetch(r_voice, frame);
        if (!ready && r_voice.primed) {
            underruns.fetch_add(1, std::memory_order_relaxed);
            r_voice.primed = false;
        }
        if (filtered) {
            frame = r_voice.distance.run(frame);
            SfxStereo muffled = r_voice.wall.run(frame); // always, so that it does not click when it sets in
            frame = walled ? muffled : frame;
        }
        float gain = r_voice.gain.next() * r_voice.low.next() * r_voice.edge * r_voice.weight;
        r_out[i].left += frame.left * gain * r_voice.left.next();
        r_out[i].right += frame.right * gain * r_voice.right.next();
        r_voice.weight += p_weight_step;
        if (!r_voice.ring && r_voice.position + r_voice.rate < edge) {
            r_voice.position += r_voice.rate;
        } else if (ready) {
            advance(r_voice, r_voice.rate);
        }
        if ((r_voice.edge < 1.0f || r_voice.stopping || r_voice.paused) && !step_edge(r_voice, p_index, 1)) {
            return;
        }
        if (r_voice.ended || (r_voice.paused && r_voice.edge <= 0.0f)) {
            break;
        }
    }
    if (r_voice.ended && r_voice.stopping) {
        release(r_voice, p_index);
    }
}

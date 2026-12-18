#pragma once
#include <stdint.h>
#include <stddef.h>

// Laboratory scheduling model only. No ESP32 or medical-device API dependency.
namespace fes {
constexpr uint32_t SLOT_US = 100, GAP_TICKS = 200 / SLOT_US, TICKS_PER_SEC = 1000000 / SLOT_US;
using Tick = uint64_t;
constexpr Tick NEVER = UINT64_MAX;
constexpr unsigned N = 8;
struct Params {
    uint16_t cma = 0, hz = 50, width = 300;
};
inline bool valid(Params p) {
    return p.cma <= 8000 && p.hz >= 1 && p.hz <= 100 && p.width >= 100 && p.width <= 300;
}
inline uint16_t widthTicks(Params p) { return (p.width + SLOT_US / 2) / SLOT_US; }
inline uint16_t dacCode(uint16_t cma) { return uint16_t((uint32_t(cma) * 866 + 1650) / 3300); }
struct Channel {
    Params req{}, applied{};
    bool want = false;
    uint8_t phase = 0;               // 0=rest, 1=push, 2=gap, 3=pull
    uint16_t verified = 0, frac = 0; // verified nominal current, in centi-mA
    Tick due = NEVER, nextStart = NEVER, base = 0;
    uint32_t cycles = 0, edges = 0, reconfigs = 0, slips = 0;
};
struct Edge {
    uint8_t ch = 0, phase = 0;
    Tick tick = 0;
};
struct Batch {
    uint8_t a = 0, b = 0, n = 0;
    Edge e[N]{};
    Tick tick = NEVER;
};
struct DacJob {
    uint8_t ch = 0;
    uint16_t cma = 0;
};
class Core {
  public:
    Channel c[N]{};
    uint8_t a = 0, b = 0;
    bool pending = false;
    DacJob job{};
    Tick stopTick = NEVER;
    bool set(unsigned mask, Params p) {
        if (!mask || mask > 255 || !valid(p)) {
            return false;
        }
        for (unsigned i = 0; i < N; i++) {
            if (mask & (1u << i)) {
                c[i].req = p;
            }
        }
        return true;
    }
    bool enable(unsigned mask, bool on) {
        if (!mask || mask > 255) {
            return false;
        }
        for (unsigned i = 0; i < N; i++) {
            if (mask & (1u << i)) {
                c[i].want = on;
            }
        }
        return true;
    }
    void resetRuntime() {
        a = b = 0;
        pending = false;
        job = {};
        stopTick = NEVER;
        rr = 0;
        for (auto &v : c) {
            Params p = v.req;
            bool w = v.want;
            v = Channel{};
            v.req = p;
            v.want = w;
        }
    }
    void clearWanted() { enable(255, false); }
    Tick earliest() const {
        Tick t = NEVER;
        for (const auto &v : c) {
            if (v.due < t) {
                t = v.due;
            }
        }
        return t;
    }
    Tick earliestOff() const {
        Tick t = NEVER;
        for (const auto &v : c) {
            if ((v.phase == 1 || v.phase == 3) && v.due < t) {
                t = v.due;
            }
        }
        return t;
    }
    bool allOff() const { return a == 0 && b == 0; }
    bool drained() const {
        for (const auto &v : c) {
            if (v.phase != 0 || v.due != NEVER) {
                return false;
            }
        }
        return true;
    }
    // Called at safe scheduling boundaries. A channel never changes its DAC
    // during either polarity or the gap. Other channels are not reconfigured.
    void service(Tick tick) {
        for (unsigned i = 0; i < N; i++) {
            auto &v = c[i];
            if (v.phase) {
                continue;
            }
            bool waitJob = pending && job.ch == i;
            uint16_t target = v.want ? v.req.cma : 0;
            if (!v.want || waitJob || v.verified != target) {
                v.due = NEVER;
                if (!v.want) {
                    v.nextStart = NEVER;
                    v.frac = 0;
                }
                continue;
            }
            if (v.due == NEVER) {
                Tick candidate = v.nextStart;
                bool slipped = candidate != NEVER && candidate <= tick;
                if (candidate == NEVER || slipped) {
                    candidate = tick + 2;
                }
                if (stopTick != NEVER && (candidate >= stopTick ||
                                          stopTick - candidate <= 2 * widthTicks(v.req) + GAP_TICKS + 4)) {
                    continue;
                }
                if (slipped) {
                    ++v.slips;
                }
                v.due = v.nextStart = candidate;
            }
            if (stopTick != NEVER &&
                (v.due >= stopTick || stopTick - v.due <= 2 * widthTicks(v.req) + GAP_TICKS + 4)) {
                v.due = NEVER;
            }
        }
    }
    bool takeDac(DacJob &out) {
        if (pending) {
            return false;
        }
        // Round-robin avoids starvation by repeated updates to one channel.
        for (unsigned j = 0; j < N; j++) {
            unsigned i = (rr + j) % N;
            auto &v = c[i];
            if (v.phase != 0) {
                continue;
            }
            uint16_t target = v.want ? v.req.cma : 0;
            if (v.verified != target) {
                v.due = NEVER;
                job = {uint8_t(i), target};
                out = job;
                pending = true;
                rr = (i + 1) % N;
                return true;
            }
        }
        return false;
    }
    bool dacDone(DacJob d) {
        if (!pending || job.ch != d.ch || job.cma != d.cma || d.ch >= N || c[d.ch].phase != 0) {
            return false;
        }
        c[d.ch].verified = d.cma;
        pending = false;
        return true;
    }
    // Commit a single exact slot. Never merge different nominal timestamps.
    // Consumer must abort on physical transfer failure; never retry an ON edge.
    bool collect(Tick tick, Batch &out) {
        out.n = 0;
        out.a = a;
        out.b = b;
        out.tick = tick;
        if (tick == NEVER) {
            return false;
        }
        // Validate all candidates before touching any channel.
        for (unsigned i = 0; i < N; i++) {
            const auto &v = c[i];
            if (v.due < tick) {
                return false;
            }
            if (v.due == tick && (v.phase > 3 || (v.phase == 0 && (!v.want || v.verified != v.req.cma ||
                                                                   (pending && job.ch == i))))) {
                return false;
            }
        }
        for (unsigned i = 0; i < N; i++) {
            auto &v = c[i];
            if (v.due != tick) {
                continue;
            }
            const uint8_t p = v.phase;
            uint8_t pair = 0;
            out.e[out.n++] = {uint8_t(i), p, tick};
            v.edges++;
            if (p == 0) {
                if (v.applied.cma != v.req.cma || v.applied.hz != v.req.hz ||
                    v.applied.width != v.req.width) {
                    if (v.applied.hz != v.req.hz) {
                        v.frac = 0;
                    }
                    v.applied = v.req;
                    v.reconfigs++;
                }
                v.base = tick;
                v.phase = 1;
                v.due = tick + widthTicks(v.applied);
                pair = 1;
                uint32_t num = TICKS_PER_SEC + v.frac;
                v.nextStart = tick + num / v.applied.hz;
                v.frac = num % v.applied.hz;
            } else if (p == 1) {
                v.phase = 2;
                v.due = tick + GAP_TICKS;
            } else if (p == 2) {
                v.phase = 3;
                v.due = tick + widthTicks(v.applied);
                pair = 2;
            } else {
                v.phase = 0;
                v.due = NEVER;
                ++v.cycles;
            }
            uint8_t &port = i < 4 ? out.b : out.a;
            unsigned sh = (i % 4) * 2;
            port = uint8_t((port & ~(3u << sh)) | (pair << sh));
        }
        a = out.a;
        b = out.b;
        return out.n != 0;
    }

  private:
    unsigned rr = 0;
};
} // namespace fes

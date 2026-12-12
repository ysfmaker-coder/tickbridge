#include "tickbridge.hpp"

#include <algorithm>

namespace tb {
namespace {

class Accumulator {
    Stats stats;
    std::vector<u32> samples;
    u32 last_tick{};
    u32 streak{};
public:
    void add(const Tick& t, u32 number, u32 budget) {
        ++stats.count;
        samples.push_back(t.work_us);
        stats.sum += t.work_us;
        stats.peak_players = std::max(stats.peak_players, u32(t.players));
        stats.peak_chunks = std::max(stats.peak_chunks, u32(t.chunks));
        stats.peak_heap = std::max(stats.peak_heap, t.heap_mib);
        if (t.work_us > stats.peak) {
            stats.peak = t.work_us;
            stats.peak_tick = number;
        }
        // Re-entering a phase after other phases must not join two separate incidents.
        if (last_tick + 1 != number) streak = 0;
        last_tick = number;
        if (t.work_us <= budget) {
            streak = 0;
            return;
        }
        ++stats.missed;
        stats.overrun += t.work_us - budget;
        if (++streak > stats.longest) {
            stats.longest = streak;
            stats.longest_start = number - streak + 1;
        }
    }

    Stats finish() {
        if (samples.empty()) return stats;
        std::sort(samples.begin(), samples.end());
        const auto percentile = [&](u32 p) { return samples[(p * stats.count + 99) / 100 - 1]; };
        stats.p50 = percentile(50);
        stats.p95 = percentile(95);
        stats.p99 = percentile(99);
        return stats;
    }
};
} // namespace

Report analyse(const Session& data, u32 width) {
    if (width < 20 || width > 100'000 || data.ticks.empty())
        throw std::invalid_argument("expected non-empty session and window of 20..100000 ticks");
    Report result;
    result.width = width;
    result.budget_us = data.budget_us;
    result.skipped = data.skipped;
    Accumulator all, window;
    std::array<Accumulator, phase_names.size()> phases;
    u32 n = 0, first = 1;
    for (const auto& t : data.ticks) {
        ++n;
        all.add(t, n, data.budget_us);
        phases.at(t.phase).add(t, n, data.budget_us);
        window.add(t, n, data.budget_us);
        if (n % width == 0 || n == data.ticks.size()) {
            result.windows.push_back({first, window.finish()});
            if (result.windows.back().stats.overrun > result.windows[result.worst].stats.overrun)
                result.worst = result.windows.size() - 1;
            window = Accumulator{};
            first = n + 1;
        }
    }
    result.all = all.finish();
    for (std::size_t i = 0; i < phases.size(); ++i) result.phases[i] = phases[i].finish();
    return result;
}

} // namespace tb

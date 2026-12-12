#pragma once

#include <array>
#include <cstdint>
#include <iosfwd>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace tb {

using u32 = std::uint32_t;
using u64 = std::uint64_t;
inline constexpr std::array<std::string_view, 4> phase_names = {"NORMAL", "SAVE", "EXPLORE", "RAID"};

struct Tick {
    u32 work_us, heap_mib;
    std::uint16_t players, chunks;
    std::uint8_t phase;
};

struct Session {
    u32 budget_us{};
    u32 skipped{};
    std::vector<Tick> ticks;
};

struct Invalid : std::runtime_error { using std::runtime_error::runtime_error; };
Session decode(std::istream& in);

struct Stats {
    u32 count{}, missed{}, p50{}, p95{}, p99{}, peak{}, peak_tick{};
    u32 peak_heap{}, peak_players{}, peak_chunks{};
    u32 longest{}, longest_start{};
    u64 sum{}, overrun{};
};

struct Window {
    u32 first{};
    Stats stats;
};

struct Report {
    u32 budget_us{}, skipped{}, width{};
    Stats all;
    std::array<Stats, phase_names.size()> phases;
    std::vector<Window> windows;
    std::size_t worst{};
};

Report analyse(const Session& data, u32 width);
void text(std::ostream& out, const Report& report);
void json(std::ostream& out, const Report& report);
void html(std::ostream& out, const Report& report);

} // namespace tb

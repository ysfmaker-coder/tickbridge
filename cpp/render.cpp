#include "tickbridge.hpp"

#include <algorithm>
#include <iomanip>
#include <ostream>

namespace tb {
namespace {
double ms(u64 us) { return static_cast<double>(us) / 1000.0; }
double share(const Stats& s) { return 100.0 * s.missed / s.count; }
u32 end(const Window& w) { return w.first + w.stats.count - 1; }

void fields(std::ostream& out, const Stats& s) {
    out << "\"count\":" << s.count << ",\"missed\":" << s.missed
        << ",\"sum_us\":" << s.sum << ",\"overrun_us\":" << s.overrun
        << ",\"p50_us\":" << s.p50 << ",\"p95_us\":" << s.p95
        << ",\"p99_us\":" << s.p99 << ",\"peak_us\":" << s.peak
        << ",\"peak_tick\":" << s.peak_tick << ",\"peak_players\":" << s.peak_players
        << ",\"peak_chunks\":" << s.peak_chunks << ",\"peak_heap_mib\":" << s.peak_heap
        << ",\"longest\":" << s.longest << ",\"longest_start\":" << s.longest_start;
}

void chart(std::ostream& out, const Report& r) {
    // At most 96 bars; each bar is the highest *window p95* in a contiguous group.
    const std::size_t n = r.windows.size(), size = std::min<std::size_t>(96, n);
    std::array<u32, 96> bars{};
    u32 ceiling = r.budget_us;
    for (std::size_t i = 0; i < size; ++i) {
        for (std::size_t j = n * i / size; j < n * (i + 1) / size; ++j)
            bars[i] = std::max(bars[i], r.windows[j].stats.p95);
        ceiling = std::max(ceiling, bars[i]);
    }
    const double stride = 960.0 / static_cast<double>(size);
    out << R"(<svg viewBox="0 0 960 185" role="img" aria-label="p95 по времени; пунктир показывает бюджет">)";
    for (std::size_t i = 0; i < size; ++i) {
        const double height = std::max(0.7, bars[i] * 165.0 / ceiling);
        out << "<rect x=\"" << stride * static_cast<double>(i) + stride * 0.08
            << "\" y=\"" << 175.0 - height << "\" width=\"" << stride * 0.84
            << "\" height=\"" << height << "\" rx=\"2\" fill=\""
            << (bars[i] > r.budget_us ? "#ce502e" : "#12756c") << "\"><title>Тики "
            << r.windows[n * i / size].first << "–" << end(r.windows[n * (i + 1) / size - 1])
            << ": " << ms(bars[i]) << " мс</title></rect>";
    }
    const double line = 175.0 - r.budget_us * 165.0 / ceiling;
    out << "<path d=\"M0 " << line << "h960\" stroke=\"#172b36\" stroke-width=\"2\" "
        << "stroke-dasharray=\"6 5\"/></svg><div class=\"legend\"><span>Тик 1</span>"
        << "<span>Бюджет " << ms(r.budget_us) << " мс · верх шкалы " << ms(ceiling)
        << " мс</span><span>Тик " << r.all.count << "</span></div>";
    if (size < n) out << "<p>Показан максимум p95 соседних окон в каждой из 96 групп.</p>";
}

void row(std::ostream& out, std::string_view name, const Stats& s) {
    out << "<tr><th scope=\"row\">" << name << "</th><td>" << s.count
        << "</td><td>" << ms(s.p50) << "</td><td>" << ms(s.p95)
        << "</td><td>" << ms(s.p99) << "</td><td>" << s.missed
        << "</td><td>" << ms(s.overrun) << "</td></tr>";
}
} // namespace

void json(std::ostream& out, const Report& r) {
    out << "{\"schema\":1,\"budget_us\":" << r.budget_us << ",\"skipped_frames\":"
        << r.skipped << ",\"window_ticks\":" << r.width
        << ",\"worst_window_first\":" << r.windows[r.worst].first << ",\"all\":{";
    fields(out, r.all);
    out << "},\"phases\":{";
    bool comma = false;
    for (std::size_t i = 0; i < r.phases.size(); ++i) {
        if (!r.phases[i].count) continue;
        if (comma) out << ',';
        out << '"' << phase_names[i] << "\":{";
        fields(out, r.phases[i]);
        out << '}';
        comma = true;
    }
    out << "},\"windows\":[";
    for (const auto& w : r.windows) {
        if (w.first != 1) out << ',';
        out << "{\"first\":" << w.first << ',';
        fields(out, w.stats);
        out << '}';
    }
    out << "]}\n";
}

void text(std::ostream& out, const Report& r) {
    const Stats& a = r.all;
    const Window& w = r.windows[r.worst];
    out << std::fixed << std::setprecision(3)
        << "TickBridge 1 | ticks " << a.count << " | budget " << ms(r.budget_us)
        << " ms | skipped optional frames " << r.skipped << '\n'
        << "work ms: avg " << ms(a.sum) / a.count << "  p50 " << ms(a.p50)
        << "  p95 " << ms(a.p95) << "  p99 " << ms(a.p99)
        << "  peak " << ms(a.peak) << " at #" << a.peak_tick << '\n'
        << "over budget: " << a.missed << " (" << share(a) << "%)  cumulative excess "
        << ms(a.overrun) << " ms  longest run " << a.longest;
    if (a.longest) out << " at #" << a.longest_start;
    out << "\npeaks: " << a.peak_players << " players, " << a.peak_chunks << " chunks, "
        << a.peak_heap << " MiB heap\n";
    if (a.missed) out << "most excess: #" << w.first << ".." << end(w) << " ("
                      << ms(w.stats.overrun) << " ms)\n";
    for (std::size_t i = 0; i < r.phases.size(); ++i) {
        const auto& s = r.phases[i];
        if (s.count) out << phase_names[i] << ": " << s.count << " ticks  p95 " << ms(s.p95)
                         << " ms  missed " << s.missed << "  excess " << ms(s.overrun) << " ms\n";
    }
}

void html(std::ostream& out, const Report& r) {
    const Stats& a = r.all;
    const Window& w = r.windows[r.worst];
    out << std::fixed << std::setprecision(3);
    out << R"HTML(<!doctype html><html lang="ru"><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>TickBridge · разбор тиков</title>
<style>
*{box-sizing:border-box}body{margin:0;background:#f4f3ed;color:#172b36;font:16px/1.55 system-ui,sans-serif;font-variant-numeric:tabular-nums}
main{max-width:1030px;margin:auto;padding:4vw 4vw 3em}header,.legend{display:flex;justify-content:space-between;gap:8px}
header{color:#126259;border-bottom:2px solid;padding-bottom:.7em;letter-spacing:.08em;font-weight:bold}
h1{font-size:clamp(26px,4vw,46px);line-height:1.12;letter-spacing:-.04em;margin:1em 0 .35em}
h2{font-size:1.15em;margin:1.8em 0 .7em}p{max-width:78ch}small,.legend{font-size:13px;color:#495d60}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(155px,1fr));gap:12px;margin-top:1.8em}
article{padding:1em;background:white;border-radius:12px}strong{display:block;font-size:1.55em;letter-spacing:-.04em}
svg{display:block;width:100%}.scroll{overflow:auto}table{border-collapse:collapse;width:100%;font-size:.92em}
th,td{text-align:right;padding:.65em .4em;border-bottom:1px solid #c6cfce;white-space:nowrap}
th:first-child{text-align:left}tfoot{font-weight:bold}aside{border-left:4px solid #12756c;padding-left:1em;margin:2em 0}
@media print{body{background:white;font-size:11pt}main{padding:0}article,table,aside{break-inside:avoid}.scroll{overflow:visible}.grid{grid-template-columns:repeat(4,1fr)}}
</style><main><header><span>TICKBRIDGE / 01</span><span>РАЗБОР ТИКОВ</span></header>)HTML";
    out << "<h1>Выше бюджета: " << a.missed << " из " << a.count << "</h1>"
        << "<p>Порог " << ms(r.budget_us) << " мс. Средняя длительность работы "
        << ms(a.sum) / a.count << " мс. Пиковая нагрузка: тик №" << a.peak_tick << ".</p>"
        << "<div class=\"grid\"><article>p95, мс<strong>" << ms(a.p95)
        << "</strong></article><article>Максимум, мс<strong>" << ms(a.peak)
        << "</strong></article><article>Превышения, %<strong>" << share(a)
        << "</strong></article><article>Сверх бюджета, мс<strong>" << ms(a.overrun)
        << "</strong></article></div><h2>Как менялся p95 по окнам из " << r.width
        << " тиков</h2><article>";
    chart(out, r);
    out << "</article>";
    if (a.missed)
        out << "<aside><b>Окно для проверки: тики " << w.first << "–" << end(w)
            << ".</b> Это окно накопило " << ms(w.stats.overrun) << " мс сверх бюджета. "
            << "Самая длинная серия во всей записи: " << a.longest << " подряд, с №"
            << a.longest_start << " по №" << a.longest_start + a.longest - 1 << ".</aside>";
    out << R"(<h2>Сравнение фаз</h2><div class="scroll"><table><thead><tr><th>Фаза</th><th>Тики</th><th>p50, мс</th><th>p95, мс</th><th>p99, мс</th><th>Выше порога</th><th>Избыток, мс</th></tr></thead><tbody>)";
    for (std::size_t i = 0; i < r.phases.size(); ++i)
        if (r.phases[i].count) row(out, phase_names[i], r.phases[i]);
    out << "</tbody><tfoot>";
    row(out, "Итого", a);
    out << "</tfoot></table></div><p>Пиковые значения: игроки — " << a.peak_players << ", загруженные чанки — "
        << a.peak_chunks << ", занятая куча — " << a.peak_heap << " МиБ. "
        << "Значения могли наблюдаться в разные моменты.</p>"
        << "<small>Фаза указывает контекст, а не причину задержки. По времени работы нельзя "
        << "восстановить фактический TPS. Пропущено необязательных кадров: " << r.skipped
        << ".</small></main></html>\n";
}
} // namespace tb

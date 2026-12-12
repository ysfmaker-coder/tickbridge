#include "tickbridge.hpp"

#include <charconv>
#include <fstream>
#include <iostream>
#include <locale>
#include <string>

namespace {
constexpr auto usage =
    "usage: tickbridge FILE.tkb [--format text|json|html] [--window 20..100000] "
    "[--max-p95-us 1..60000000]\n";

tb::u32 number(std::string_view value, tb::u32 lo, tb::u32 hi) {
    tb::u32 result{};
    const auto end = value.data() + value.size();
    const auto parsed = std::from_chars(value.data(), end, result);
    if (parsed.ec != std::errc{} || parsed.ptr != end || result < lo || result > hi)
        throw std::invalid_argument("numeric option outside allowed range");
    return result;
}
} // namespace

int main(int argc, char** argv) {
    std::cout.imbue(std::locale::classic());
    if (argc == 2 && std::string_view(argv[1]) == "--help") {
        std::cout << usage;
        return 0;
    }
    try {
        if (argc < 2 || argc % 2 != 0) throw std::invalid_argument("expected option/value pairs");
        tb::u32 window = 0, threshold = 0;
        using Renderer = void (*)(std::ostream&, const tb::Report&);
        Renderer render = nullptr;
        for (int i = 2; i < argc; i += 2) {
            const std::string_view name = argv[i], value = argv[i + 1];
            if (name == "--format" && !render) {
                if (value == "text") render = tb::text;
                else if (value == "json") render = tb::json;
                else if (value == "html") render = tb::html;
                else throw std::invalid_argument("unknown format");
            } else if (name == "--window" && !window) window = number(value, 20, 100'000);
            else if (name == "--max-p95-us" && !threshold) threshold = number(value, 1, 60'000'000);
            else throw std::invalid_argument("unknown or repeated option");
        }
        std::ifstream stream(argv[1], std::ios::binary);
        if (!stream) throw std::ios_base::failure("could not open input");
        const tb::Report report = tb::analyse(tb::decode(stream), window ? window : 100);
        (render ? render : tb::text)(std::cout, report);
        std::cout.flush();
        if (!std::cout) throw std::ios_base::failure("could not write output");
        if (threshold && report.all.p95 > threshold) {
            std::cerr << "p95 " << report.all.p95 << " us exceeds limit " << threshold << " us\n";
            return 4;
        }
        return 0;
    } catch (const std::invalid_argument& e) {
        std::cerr << e.what() << '\n' << usage;
        return 2;
    } catch (const tb::Invalid& e) {
        std::cerr << "invalid recording: " << e.what() << '\n';
        return 1;
    } catch (const std::exception& e) {
        std::cerr << "runtime error: " << e.what() << '\n';
        return 3;
    }
}

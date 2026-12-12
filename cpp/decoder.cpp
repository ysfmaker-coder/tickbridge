#include "tickbridge.hpp"

#include <istream>
#include <limits>
#include <span>
#include <string>

namespace tb {
namespace {

using Byte = unsigned char;
static_assert(std::numeric_limits<Byte>::digits == 8);
constexpr u32 byte_limit = 64U * 1024U * 1024U;
constexpr u32 tick_limit = 1'000'000;
constexpr u32 frame_limit = 2'100'000;
constexpr u32 payload_limit = 4096;

// CRC-32/ISO-HDLC, also used by java.util.zip.CRC32 and zlib.crc32.
constexpr auto crc_table = [] {
    std::array<u32, 256> table{};
    for (u32 index = 0; index < table.size(); ++index) {
        u32 c = index;
        for (int b = 0; b < 8; ++b) c = (c >> 1) ^ ((c & 1) ? 0xedb88320U : 0U);
        table[index] = c;
    }
    return table;
}();

class Crc {
    u32 state = 0xffffffffU;
public:
    void add(std::span<const Byte> bytes) {
        for (Byte b : bytes) state = (state >> 8) ^ crc_table[(state ^ b) & 255U];
    }
    u32 get() const { return state ^ 0xffffffffU; }
};

// Never cast untrusted bytes directly to a packed struct: layout and byte order vary.
std::uint16_t le16(const Byte* p) {
    return static_cast<std::uint16_t>(u32(p[0]) | (u32(p[1]) << 8));
}
u32 le32(const Byte* p) {
    return u32(le16(p)) | (u32(le16(p + 2)) << 16);
}

class Reader {
    std::istream& input;
    u32 offset{};
    u32 start{};
    Crc session_crc;
    std::array<Byte, 8 + payload_limit + 4> block{};

    [[noreturn]] void reject(const char* why) const {
        throw Invalid("offset " + std::to_string(start) + ": " + why);
    }

    void read(Byte* into, u32 n) {
        if (n > byte_limit - offset) reject("64 MiB input limit exceeded");
        input.read(reinterpret_cast<char*>(into), n);
        if (input.bad()) throw std::ios_base::failure("read error");
        if (input.gcount() != n) reject("truncated stream or missing END");
        offset += n;
    }

    void verify(u32 length) const {
        Crc crc;
        crc.add({block.data(), length});
        if (crc.get() != le32(block.data() + length)) reject("CRC mismatch");
    }

public:
    explicit Reader(std::istream& in) : input(in) {}

    Session run() {
        Session data;
        Byte* b = block.data();
        read(b, 16);
        verify(12);
        if (le32(b) != 0x47524254U) reject("bad magic");
        if (b[4] != 1 || b[5] != 0) reject("unsupported protocol version");
        if (le16(b + 6) != 0) reject("unsupported header flags");
        data.budget_us = le32(b + 8);
        if (data.budget_us < 1000 || data.budget_us > 1'000'000) reject("invalid tick budget");
        session_crc.add({b, 16});

        Byte phase = 0;
        bool awaiting_sample = false;
        for (u32 seq = 0; seq < frame_limit; ++seq) {
            start = offset;
            read(b, 8);
            const Byte kind = b[0], flags = b[1];
            const u32 size = le16(b + 2);
            if (size > payload_limit) reject("payload limit exceeded");
            read(b + 8, size + 4);
            verify(8 + size);
            if (seq != le32(b + 4)) reject("sequence gap or replay");
            if (flags > 1) reject("unsupported frame flags");
            const Byte* p = b + 8;
            if (kind != 255) session_crc.add({b, 12 + size});

            switch (kind) {
            case 1: {
                if (flags != 1 || size != 12) reject("bad TICK frame");
                if (data.ticks.size() >= tick_limit) reject("tick limit exceeded");
                Tick tick{le32(p), le32(p + 8), le16(p + 4), le16(p + 6), phase};
                if (!tick.work_us || tick.work_us > 60'000'000 || tick.players > 5000 ||
                    !tick.heap_mib || tick.heap_mib > 16'777'216)
                    reject("TICK field out of range");
                data.ticks.push_back(tick);
                awaiting_sample = false;
                break;
            }
            case 2:
                if (flags != 1 || size != 1 || p[0] >= phase_names.size()) reject("bad PHASE frame");
                if (awaiting_sample || p[0] == phase) reject("redundant PHASE");
                phase = p[0];
                awaiting_sample = true;
                break;
            case 255:
                if (flags != 1 || size != 8) reject("bad END frame");
                if (data.ticks.empty() || awaiting_sample || le32(p) != data.ticks.size())
                    reject("incomplete sample set");
                if (le32(p + 4) != session_crc.get()) reject("session CRC mismatch");
                if (input.peek() != std::char_traits<char>::eof()) reject("data after END");
                if (input.bad() || !input.eof()) throw std::ios_base::failure("EOF check failed");
                return data;
            default:
                if (flags == 1) reject("unknown critical frame");
                ++data.skipped;
                break;
            }
        }
        reject("frame limit exceeded");
    }
};
} // namespace

Session decode(std::istream& in) { return Reader(in).run(); }

} // namespace tb

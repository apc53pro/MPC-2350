// Out-of-tree RTL replay of an MC10 GPU command trace (u32 type,a,b + data).
// Times every pass on the board-clock core: SUBMIT_PASS -> FENCE reply.
// Usage (from the GPU repo root): rtl-replay trace.bin [profiled_last_passes] [frame.raw [present_number]]
// frame.raw.<n> receives the 640x480 RGB565 framebuffer of every present n
// >= N (default: only the last one), read back from the RTL's memory after
// that PRESENT.
//
// Stream mode sends the commands as the game does, overlapped, instead of one
// at a time:  rtl-replay trace.bin stream CPU_MS early|late frame.raw
// Every frame's commands are spread over CPU_MS. early: PRESENT right after the
// frame's pass (Build 76). late: just before the next frame's (earlier builds).
// Prints when each frame reached the screen; frame.raw is the last one.
#define main rtl_harness_main
#include "reference/rtl/main.cpp" /* -I <GPU checkout> from build.py --root */
#undef main
#include <cstdio>
#ifndef REPLAY_CORE_KHZ
#define REPLAY_CORE_KHZ 58500.0 /* build.py passes --core-hz / 1000 */
#endif
static int stream(const std::vector<std::array<uint32_t, 3>>& cmds, const std::vector<std::vector<uint8_t>>& data,
                  double cpu_ms, bool late, const char* path) {
    Simulation sim("");
    sim.expected_scanout.clear();
    const auto front = [&] { return static_cast<int>(sim.dut.rootp->nano_gpu_core__DOT__front_id); };
    const auto ms = [&] { return sim.cycles / REPLAY_CORE_KHZ; };
    std::vector<double> begun, shown;
    int seen = front();
    const auto look = [&] { if (front() != seen) { seen = front(); shown.push_back(ms()); } };
    uint32_t seq = 1, open = 0, frame = 0;
    std::array<uint32_t, 3> held{};
    const auto words = [&](hw::Opcode op, std::vector<uint32_t> v) {
        std::vector<uint8_t> p(4 * v.size());
        for (size_t i = 0; i < v.size(); ++i) hw::write_u32(p, 4 * i, v[i]);
        sim.send(hw::encode_packet(op, seq, p)); look(); return seq++;
    };
    const auto finish = [&] { if (open) { (void)sim.reply(hw::Opcode::Present, open); open = 0; look(); } };
    const auto present = [&](const std::array<uint32_t, 3>& c) { finish(); open = words(hw::Opcode::Present, {c[1], c[2]}); };
    for (size_t i = 0; i < cmds.size();) {
        size_t end = i;
        while (end < cmds.size() && cmds[end][0] != 0x108) ++end;
        if (end == cmds.size()) break;
        const double start = ms(), step = cpu_ms / (end - i);
        begun.push_back(start);
        for (size_t k = i; k < end; ++k) {
            while (ms() < start + step * (k - i)) { sim.tick(); look(); }
            if (cmds[k][0] == 4) {
                if (late && held[0]) { present(held); held[0] = 0; }
                words(hw::Opcode::SubmitPass, {cmds[k][1]});
            } else if (cmds[k][0] == 5) {
                finish();
                sim.send(hw::encode_packet(hw::Opcode::CopyRect, seq++, data[k]));
            } else if (cmds[k][0] != 6) {
                sim.send(hw::encode_packet(hw::Opcode::WriteHeap, seq++,
                                           hw::encode_heap_upload(cmds[k][1], data[k], cmds[k][0] == 0x10B)));
                look();
            }
        }
        if (late) held = cmds[end]; else present(cmds[end]);
        ++frame; i = end + 1;
    }
    if (held[0]) present(held);
    finish();
    for (size_t n = 0; n < begun.size() && n < shown.size(); ++n)
        std::printf("frame %zu: begun %.1f ms, shown %.1f ms, latency %.1f ms, interval %.1f ms\n", n, begun[n], shown[n],
                    shown[n] - begun[n], n ? shown[n] - shown[n - 1] : 0.0);
    std::vector<uint8_t> out;
    for (uint32_t at = 0; at < 640u * 480u * 2u; at += 4) {
        const uint32_t w = sim.memory.inspect_word(front() * 0x96000u + at);
        for (int b = 0; b < 4; ++b) out.push_back(uint8_t(w >> (8 * b)));
    }
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<char*>(out.data()), out.size());
    std::printf("%u frames sent, scanout underflows %u\n", frame, (unsigned)sim.scanout_underflows());
    return 0;
}

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    std::ifstream in(argv[1], std::ios::binary);
    const int profile_last = argc > 2 ? std::atoi(argv[2]) : 0;
    std::vector<std::array<uint32_t, 3>> cmds;
    std::vector<std::vector<uint8_t>> data;
    uint32_t f[3];
    while (in.read(reinterpret_cast<char*>(f), 12)) {
        std::vector<uint8_t> d;
        if (f[0] == 3 || f[0] == 5 || f[0] == 0x10B) { d.resize(f[2]); in.read(reinterpret_cast<char*>(d.data()), f[2]); }
        cmds.push_back({f[0], f[1], f[2]});
        data.push_back(std::move(d));
    }
    if (argc > 5 && std::string(argv[2]) == "stream") {
        try { return stream(cmds, data, std::atof(argv[3]), std::string(argv[4]) == "late", argv[5]); }
        catch (const std::exception& e) { std::fprintf(stderr, "stream: %s\n", e.what()); return 1; }
    }
    unsigned total_passes = 0, total_presents = 0, presents = 0;
    for (auto& c : cmds) { total_passes += c[0] == 4; total_presents += c[0] == 0x108; }
    const char* frame_path = argc > 3 ? argv[3] : nullptr;
    const unsigned frame_present = argc > 4 ? (unsigned)std::atoi(argv[4]) : total_presents;
    size_t current = 0;
    try {
        Simulation sim("");
        uint32_t seq = 1, pass_index = 0;
        uint64_t upload_cycles = 0, upload_bytes = 0;
        std::vector<uint8_t> token(4);
        for (size_t i = 0; i < cmds.size(); ++i) {
            auto& c = cmds[i];
            current = i;
            if (c[0] == 3 || c[0] == 0x10B) {  // each pass is timed alone, so both uploads are plain here
                auto payload = hw::encode_heap_upload(c[1], data[i]);
                upload_bytes += payload.size() + 16;
                auto t0 = sim.cycles;
                sim.send(hw::encode_packet(hw::Opcode::WriteHeap, seq++, payload));
                upload_cycles += sim.cycles - t0;
            } else if (c[0] == 5) {  // COPY_RECT, its 14 words are the payload
                sim.send(hw::encode_packet(hw::Opcode::CopyRect, seq++, data[i]));
            } else if (c[0] == 4) {
                const bool last = pass_index + profile_last >= total_passes;
                if (last) {
                    sim.profiling = true;
                    sim.core_states.fill(0); sim.tile_states.fill(0); sim.memory_states.fill(0); sim.raster_cycles.fill(0);
                }
                std::vector<uint8_t> p(4);
                hw::write_u32(p, 0, c[1]);
                auto t0 = sim.cycles;
                sim.send(hw::encode_packet(hw::Opcode::SubmitPass, seq++, p));
                hw::write_u32(token, 0, 0x1000 + pass_index);
                uint32_t fs = seq++;
                sim.send(hw::encode_packet(hw::Opcode::Fence, fs, token));
                (void)sim.reply(hw::Opcode::Fence, fs);
                auto pc = sim.cycles - t0;
                std::printf("pass %u: %.2f ms render; preceding uploads %.2f ms, %llu wire bytes\n", pass_index,
                            pc / REPLAY_CORE_KHZ, upload_cycles / REPLAY_CORE_KHZ, (unsigned long long)upload_bytes);
                if (last) {
                    auto& r = sim.raster_cycles;
                    std::printf("  raster: covered=%llu empty=%llu texture_stall=%llu\n", (unsigned long long)r[0],
                                (unsigned long long)r[1], (unsigned long long)r[2]);
                    std::printf("  core states:");
                    for (int s = 0; s < 256; ++s) if (sim.core_states[s] > pc / 50) std::printf(" %d:%.1f%%", s, 100.0 * sim.core_states[s] / pc);
                    std::printf("\n  tile states:");
                    for (int s = 0; s < 256; ++s) if (sim.tile_states[s] > pc / 50) std::printf(" %d:%.1f%%", s, 100.0 * sim.tile_states[s] / pc);
                    std::printf("\n");
                    sim.profiling = false;
                }
                std::fflush(stdout);
                upload_cycles = 0; upload_bytes = 0; ++pass_index;
            }
            else if (c[0] == 0x108) {
                std::vector<uint8_t> p(8);
                hw::write_u32(p, 0, c[1]); hw::write_u32(p, 4, c[2]);
                uint32_t ps = seq++;
                (void)sim.command(hw::Opcode::Present, ps, p);
                if (frame_path && ++presents >= frame_present) {
                    std::vector<uint8_t> frame;
                    for (uint32_t at = 0; at < 640u * 480u * 2u; at += 512) {
                        std::vector<uint8_t> q(12);
                        hw::write_u32(q, 0, c[1] * 0x96000u + at); hw::write_u32(q, 4, 512); hw::write_u32(q, 8, at);
                        auto r = sim.command(hw::Opcode::ReadMemory, seq++, q);
                        if (r.size() != 36 + 512) throw std::runtime_error("frame readback");
                        frame.insert(frame.end(), r.begin() + 36, r.end());
                    }
                    std::ofstream(std::string(frame_path) + "." + std::to_string(presents), std::ios::binary).write(reinterpret_cast<char*>(frame.data()), frame.size());
                    std::printf("frame of present %u (target %u) written\n", presents, c[1]);
                }
            }
            // Fences are issued with every pass above.
        }
        std::printf("replayed %u passes\n", pass_index);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s at command %zu type %u a=%#x b=%u\n", e.what(), current, cmds[current][0],
                     cmds[current][1], cmds[current][2]);
        return 1;
    }
    return 0;
}

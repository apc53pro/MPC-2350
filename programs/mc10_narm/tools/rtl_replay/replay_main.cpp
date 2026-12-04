// Out-of-tree RTL replay of an MC10 GPU command trace (u32 type,a,b + data).
// Times every pass on the board-clock core: SUBMIT_PASS -> FENCE reply.
// Usage (from the GPU repo root): rtl-replay trace.bin [profiled_last_passes]
#define main rtl_harness_main
#include "C:/Users/enzob/OneDrive/Documentos/Tang_Nano_20K_GPU/Nano-20K-GPU/reference/rtl/main.cpp"
#undef main
#include <cstdio>
int main(int argc, char** argv) {
    if (argc < 2) return 2;
    std::ifstream in(argv[1], std::ios::binary);
    const int profile_last = argc > 2 ? std::atoi(argv[2]) : 0;
    std::vector<std::array<uint32_t, 3>> cmds;
    std::vector<std::vector<uint8_t>> data;
    uint32_t f[3];
    while (in.read(reinterpret_cast<char*>(f), 12)) {
        std::vector<uint8_t> d;
        if (f[0] == 3) { d.resize(f[2]); in.read(reinterpret_cast<char*>(d.data()), f[2]); }
        cmds.push_back({f[0], f[1], f[2]});
        data.push_back(std::move(d));
    }
    unsigned total_passes = 0;
    for (auto& c : cmds) total_passes += c[0] == 4;
    size_t current = 0;
    try {
        Simulation sim("");
        uint32_t seq = 1, pass_index = 0;
        uint64_t upload_cycles = 0, upload_bytes = 0;
        std::vector<uint8_t> token(4);
        for (size_t i = 0; i < cmds.size(); ++i) {
            auto& c = cmds[i];
            current = i;
            if (c[0] == 3) {
                auto payload = hw::encode_heap_upload(c[1], data[i]);
                upload_bytes += payload.size() + 16;
                auto t0 = sim.cycles;
                sim.send(hw::encode_packet(hw::Opcode::WriteHeap, seq++, payload));
                upload_cycles += sim.cycles - t0;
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
                            pc / 50400.0, upload_cycles / 50400.0, (unsigned long long)upload_bytes);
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

// Replays a device_bench .gdcmd trace through the firmware NanoGpu client and
// the Nano-20K-GPU clocked system model, and prints one JSON line per presented
// frame with the GPU clocks spent on its passes and copies. Each pass is run to
// completion before the next command, so render_cycles is pure GPU work
// (no overlap with the host link).
//   gpu_cost trace.gdcmd
#define main original_gpu_test_main
#include "tests/gpu/nano_gpu_test.cpp"
#undef main
#include <fstream>
#include <string>

static void drain(Bus &bus) {
    const auto start = bus.model.system_statistics().core_cycles;
    while (bus.model.busy()) {
        bus.model.tick();
        bus.check(start);
    }
}

// Ticks until the GPU has completed `count` passes in all.
static void wait_passes(Bus &bus, uint64_t count) {
    const auto start = bus.model.system_statistics().core_cycles;
    while (bus.model.system_statistics().passes_completed < count) {
        bus.model.tick();
        bus.check(start);
    }
    drain(bus);
}

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    try {
        Bus bus;
        bus.boot();
        NanoGpu gpu;
        if (!gpu.begin(bus.transport(), font)) return 3;
        std::ifstream file(argv[1], std::ios::binary);
        uint32_t command, size;
        unsigned frames = 0;
        uint64_t render = 0, copies = 0, passes = 0, records = 0, misses = 0, hits = 0, refs = 0, tiles = 0,
                 fragments = 0, uploaded = 0, stalls = 0, candidates = 0, tile_cycles = 0, setup = 0, tex_cycles = 0, depth_rej = 0,
                 prefetch_wait = 0, export_wait = 0, export_cycles = 0, record_bytes = 0;
        while (file.read(reinterpret_cast<char *>(&command), 4) &&
               file.read(reinterpret_cast<char *>(&size), 4)) {
            std::vector<uint32_t> words((size + 3) / 4 + 1);
            auto *bytes = reinterpret_cast<uint8_t *>(words.data());
            if (size && !file.read(reinterpret_cast<char *>(bytes), size)) return 4;
            bool ok = true;
            switch (command) {
            case 3:
            case 0x10B:   // Passes are timed alone here, so nothing runs during one
                ok = gpu.write_heap(words[0], bytes + 4, size - 4);
                uploaded += size - 4;
                break;
            case 4: {
                drain(bus);
                const auto target = bus.model.system_statistics().passes_completed + 1;
                const auto s0 = bus.model.system_statistics();
                ok = gpu.submit_pass(words[0]);
                if (ok) wait_passes(bus, target);
                const auto &s = bus.model.system_statistics();
                const auto &r = bus.model.statistics();
                render += s.last_pass_cycles;
                prefetch_wait += s.record_prefetch_wait_cycles - s0.record_prefetch_wait_cycles;
                export_wait += s.tile_export_wait_cycles - s0.tile_export_wait_cycles;
                export_cycles += s.tile_export_cycles - s0.tile_export_cycles;
                record_bytes += s.fetched_record_bytes - s0.fetched_record_bytes;
                ++passes;
                misses += r.hardware_texture_misses;
                hits += r.hardware_texture_hits;
                refs += r.tile_references;
                tiles += r.tiles_processed;
                fragments += r.covered_fragments;
                stalls += r.hardware_stalls;
                candidates += r.candidates; tile_cycles += r.hardware_cycles; setup += r.hardware_setup_cycles;
                tex_cycles += r.hardware_texture_cycles; depth_rej += r.depth_rejected;
                // Records: header word count is not exposed; tile references stand in.
                records += 0;
                break;
            }
            case 5: {
                drain(bus);
                const auto before = bus.model.system_statistics().core_cycles;
                ok = gpu.copy_rect(words.data());
                drain(bus);
                copies += bus.model.system_statistics().core_cycles - before;
                break;
            }
            case 6: ok = gpu.fence(words[0]); break;
            case 7: {
                drain(bus);
                ok = gpu.present(words[0], words[1]);
                std::cout << "{\"frame\": " << frames++ << ", \"render_cycles\": " << render + copies
                          << ", \"pass_cycles\": " << render << ", \"copy_cycles\": " << copies
                          << ", \"passes\": " << passes << ", \"tile_refs\": " << refs
                          << ", \"tiles\": " << tiles << ", \"fragments\": " << fragments
                          << ", \"texture_misses\": " << misses << ", \"texture_hits\": " << hits
                          << ", \"stalls\": " << stalls << ", \"uploaded\": " << uploaded << ", \"candidates\": " << candidates
                          << ", \"tile_cycles\": " << tile_cycles << ", \"setup_cycles\": " << setup
                          << ", \"texture_cycles\": " << tex_cycles << ", \"depth_rejected\": " << depth_rej
                          << ", \"prefetch_wait\": " << prefetch_wait << ", \"export_wait\": " << export_wait
                          << ", \"export_cycles\": " << export_cycles << ", \"record_bytes\": " << record_bytes << "}\n";
                render = copies = passes = records = misses = hits = refs = tiles = fragments = uploaded = stalls = 0;
                candidates = tile_cycles = setup = tex_cycles = depth_rej = 0;
                prefetch_wait = export_wait = export_cycles = record_bytes = 0;
                break;
            }
            default: break;
            }
            if (!ok) { std::cerr << "command " << command << " failed: " << gpu.error() << "\n"; return 5; }
        }
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
    return 0;
}

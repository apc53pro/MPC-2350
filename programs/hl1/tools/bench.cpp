// Replays recorded passes on the Nano-20K-GPU clocked model: GPU clocks and the finished pictures.
//   bench commands.bin OUT_PREFIX
#define main original_gpu_test_main
#include "tests/gpu/nano_gpu_test.cpp"
#undef main
#include <fstream>
#include <string>

int main(int argc, char **argv) {
    if (argc != 3) return 2;
    try {
        Bus bus;
        bus.boot();
        NanoGpu gpu;
        if (!gpu.begin(bus.transport(), font)) return 3;
        std::ifstream file(argv[1], std::ios::binary);
        uint32_t head[2], picture = 0;
        while (file.read(reinterpret_cast<char *>(head), 8)) {
            std::vector<uint32_t> words((head[1] + 3) / 4 + 1);
            if (!file.read(reinterpret_cast<char *>(words.data()), head[1])) return 4;
            bool ok = true;
            if (head[0] == 3) ok = gpu.write_heap(words[0], reinterpret_cast<uint8_t *>(&words[1]), head[1] - 4);
            if (head[0] == 7) {
                ok = gpu.present(words[0], words[1]);
                for (unsigned i = 0; i < 2 * 840000; ++i) bus.model.tick();     // the screen shows it once in full
                const auto &color = bus.model.display_color();
                std::ofstream(std::string(argv[2]) + std::to_string(picture++) + ".565", std::ios::binary)
                    .write(reinterpret_cast<const char *>(color.data()), std::streamsize(color.size() * 2));
            }
            if (head[0] == 4) {
                while (bus.model.busy()) bus.model.tick();
                const auto done = bus.model.system_statistics().passes_completed, start = bus.model.system_statistics().core_cycles;
                ok = gpu.submit_pass(words[0]);
                while (ok && bus.model.system_statistics().passes_completed == done) { bus.model.tick(); bus.check(start); }
                while (bus.model.busy()) bus.model.tick();
                const auto &s = bus.model.statistics();
                std::cout << bus.model.system_statistics().last_pass_cycles << ' ' << s.hardware_texture_misses << ' '
                          << s.covered_fragments << ' ' << s.tile_references << ' ' << s.candidates << ' ' << s.depth_rejected << '\n';
            }
            if (!ok) { std::cerr << "command " << head[0] << ": " << gpu.error() << '\n'; return 5; }
        }
    } catch (const std::exception &e) { std::cerr << e.what() << '\n'; return 1; }
}

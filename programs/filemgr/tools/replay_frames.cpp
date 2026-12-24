// Replay a harness .gdcmd trace through the firmware NanoGpu client and the
// clocked GPU oracle; write every presented frame as raw RGB565.
// Pointer patches read back by the app (READ_MEMORY) were zeros in the
// emulator, so the real bytes are substituted before each pointer restore.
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
        uint32_t command, size;
        unsigned frames = 0;
        uint8_t patch[108] = {};
        unsigned patchRow = 0;
        while (file.read(reinterpret_cast<char *>(&command), 4) &&
               file.read(reinterpret_cast<char *>(&size), 4)) {
            std::vector<uint32_t> words((size + 3) / 4 + 1);
            auto *bytes = reinterpret_cast<uint8_t *>(words.data());
            if (size && !file.read(reinterpret_cast<char *>(bytes), size)) return 4;
            bool ok = true;
            switch (command) {
            case 0x100: break;
            case 3:
            case 0x10B:
                if (words[0] == 0x7fff00u) { ok = true; break; }  // replaced by real patch
                ok = gpu.write_heap(words[0], bytes + 4, size - 4, command == 0x10B); break;
            case 4: ok = gpu.submit_pass(words[0]); break;
            case 5:
                if (words[0] == 1 && words[9] == 0x7fff00u) {
                    ok = gpu.write_heap(0x7fff00u, patch, 108);
                }
                if (ok) ok = gpu.copy_rect(words.data());
                break;
            case 6: ok = gpu.fence(words[0]); break;
            case 7: {
                ok = gpu.present(words[0], words[1]);
                patchRow = 0;
                std::vector<uint8_t> frame(640 * 480 * 2);
                for (uint32_t at = 0; ok && at < frame.size(); at += 512)
                    ok = gpu.read_memory(words[0] * 0x96000u + at, 512, frame.data() + at);
                std::ofstream(std::string(argv[2]) + "/frame" + std::to_string(frames++) + ".raw",
                              std::ios::binary).write(reinterpret_cast<char *>(frame.data()), frame.size());
                break;
            }
            case 8: {
                uint8_t scratch[512];
                ok = gpu.read_memory(words[0], words[1], scratch);
                if (ok && patchRow < 9) {
                    std::memset(patch + patchRow * 12, 0, 12);
                    std::memcpy(patch + patchRow * 12, scratch, words[1] < 12 ? words[1] : 12);
                    ++patchRow;
                }
                break;
            }
            default: throw std::runtime_error("unexpected command " + std::to_string(command));
            }
            if (!ok) { std::cerr << "command " << command << " failed: " << gpu.error() << "\n"; return 5; }
        }
        std::cout << frames << " frames\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
    return 0;
}

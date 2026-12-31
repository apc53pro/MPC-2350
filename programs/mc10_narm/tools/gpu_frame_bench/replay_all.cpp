// Replay a run_bench.py --trace capture through the firmware NanoGpu
// client and the clocked software oracle; print a hash of every presented
// frame (replay_all.exe trace.bin last.raw [N] also writes present N).
#define main nano_gpu_test_main
#include "tests/gpu/nano_gpu_test.cpp"
#undef main
#include <fstream>

int main(int argc, char **argv) {
  if (argc < 3) return 2;
  std::ifstream input(argv[1], std::ios::binary);
  if (!input) return 2;
  try {
    Bus bus; bus.boot(); NanoGpu gpu;
    if (!gpu.begin(bus.transport(), font)) { std::cerr << "begin " << gpu.error() << "\n"; return 3; }
    uint32_t f[3], last = 0; unsigned passes = 0, presents = 0;
    std::vector<uint8_t> bytes;
    while (input.read(reinterpret_cast<char *>(f), sizeof f)) {
      if (f[0] == 3 || f[0] == 0x10B) {
        bytes.resize(f[2]);
        if (!input.read(reinterpret_cast<char *>(bytes.data()), f[2])) return 4;
        if (!gpu.write_heap(f[1], bytes.data(), f[2], f[0] == 0x10B)) { std::cerr << "heap " << gpu.error() << "\n"; return 5; }
      } else if (f[0] == 5) {  // COPY_RECT: 14 words follow
        uint32_t words[14];
        if (!input.read(reinterpret_cast<char *>(words), sizeof words)) return 4;
        if (!gpu.copy_rect(words)) { std::cerr << "copy " << gpu.error() << "\n"; return 11; }
      } else if (f[0] == 4) {
        if (!gpu.submit_pass(f[1])) { std::cerr << "pass " << gpu.error() << "\n"; return 6; }
        ++passes;
      } else if (f[0] == 6) {
        if (!gpu.fence(f[1])) { std::cerr << "fence " << gpu.error() << "\n"; return 7; }
      } else if (f[0] == 0x108) {
        last = f[1]; ++presents;
        if (!gpu.present(f[1], f[2])) { std::cerr << "present " << gpu.error() << "\n"; return 8; }
        {
          std::vector<uint8_t> shown(640 * 480 * 2);
          for (uint32_t at = 0; at < shown.size(); at += 512)
            if (!gpu.read_memory(last * 0x96000u + at, 512, shown.data() + at)) return 10;
          uint64_t h = 1469598103934665603ull;
          for (uint8_t b : shown) h = (h ^ b) * 1099511628211ull;
          std::cout << "present " << presents << " passes " << passes << " hash " << std::hex << h << std::dec << "\n";
          if (argc > 3 && presents == (unsigned)std::stoul(argv[3]))
            std::ofstream(std::string(argv[2]) + ".present.raw", std::ios::binary).write(reinterpret_cast<char *>(shown.data()), shown.size());
        }
      } else return 9;
    }
    std::vector<uint8_t> frame(640 * 480 * 2);
    for (uint32_t at = 0; at < frame.size(); at += 512)
      if (!gpu.read_memory(last * 0x96000u + at, 512, frame.data() + at)) return 10;
    std::ofstream(argv[2], std::ios::binary).write(reinterpret_cast<char *>(frame.data()), frame.size());
    std::cout << "replayed " << passes << " passes, " << presents << " presents; frame target " << last << "\n";
  } catch (const std::exception &e) { std::cerr << e.what() << "\n"; return 1; }
  return 0;
}
// Build from MPC-2350_Firmware (GPU = Nano-20K-GPU checkout with built oracle objects):
//   g++ -std=c++17 -O2 -I . -I $GPU/reference/include programs/mc10_narm/tools/gpu_frame_bench/replay.cpp
//       nano_gpu.cpp font.cpp $GPU/build/{setup,renderer,hw_*}.o -o replay.exe
// Usage: replay.exe trace.bin frame.raw   (writes the last presented 640x480 RGB565 frame)

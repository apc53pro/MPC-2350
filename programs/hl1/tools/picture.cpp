// Draws passes as the GPU would: graphics memory and the pass's address in, the finished pictures out.
//   picture OUT_PREFIX dump...      a dump is 8 MB of graphics memory, then the address of a pass (4 bytes)
// It uses the GPU project's own record decoder and reference renderer, which define what blending does. After that
// project's reference renderer, tests/gpu/replay_effects.cpp of the firmware does the same for a test program.
#include "nano_gpu/hw/protocol.hpp"
#include "nano_gpu/reference.hpp"
#include <cstdio>
#include <fstream>
#include <map>
#include <memory>
#include <string>

using namespace nano_gpu;
using Bytes = std::vector<std::uint8_t>;

static Bytes memory(0x800004);
static Bytes part(std::uint32_t at, std::size_t size) { return {memory.begin() + at, memory.begin() + at + size}; }
static std::uint32_t word(std::uint32_t at) { return memory.at(at) | memory[at + 1] << 8 | memory[at + 2] << 16 | std::uint32_t(memory[at + 3]) << 24; }

int main(int argc, char **argv) {
    try {
        for (int n = 2; n < argc; ++n) {
            std::ifstream file(argv[n], std::ios::binary);
            if (!file.read(reinterpret_cast<char *>(memory.data()), std::streamsize(memory.size()))) return 3;
            const auto source = hw::decode_pass_descriptor(part(word(0x800000), hw::pass_descriptor_bytes));
            Pass pass;
            pass.target = 1;                // the renderer shows 0 at first
            pass.color_load = source.color_load; pass.depth_load = source.depth_load; pass.depth_store = source.depth_store;
            pass.clear_color = source.clear_color; pass.clear_depth = source.clear_depth;
            std::map<std::uint32_t, unsigned> records;          // in memory they are in drawing order
            for (unsigned tile = 0; tile < 300; ++tile) {
                const auto entry = source.tile_table_address + 8 * tile;
                for (std::uint32_t i = 0; i < word(entry + 4); ++i) {
                    const auto reference = word(word(entry) + 4 * i);
                    records[reference & 0x7fffff] = reference >> 24;
                }
            }
            std::map<std::uint64_t, std::shared_ptr<Image>> images;
            unsigned blended = 0;
            for (const auto &[address, words] : records) {
                auto decoded = hw::decode_record(part(address, 4 * words));
                for (auto &primitive : decoded.primitives) {
                    if (decoded.texture) {
                        const auto &t = *decoded.texture;
                        auto &image = images[t.base | std::uint64_t(t.width) << 23 | std::uint64_t(t.height) << 34 | std::uint64_t(t.pitch_bytes) << 45];
                        if (!image) {
                            image = std::make_shared<Image>(int(t.width), int(t.height), int(t.pitch_bytes));
                            for (unsigned y = 0; y < t.height; ++y) for (unsigned x = 0; x < t.width; ++x) {
                                const auto at = t.base + y * t.pitch_bytes + 2 * x;
                                image->at(int(x), int(y)) = std::uint16_t(memory.at(at) | memory.at(at + 1) << 8);
                            }
                        }
                        std::visit([&](auto &item) { item.state.texture = image; }, primitive);
                    }
                    std::visit([&](auto &item) { blended += item.state.blend != Blend::Replace; }, primitive);
                    pass.primitives.push_back(primitive);
                }
            }
            Renderer renderer;
            renderer.render(pass);
            const auto &frame = renderer.color(1);
            std::ofstream(std::string(argv[1]) + std::to_string(n - 2) + ".565", std::ios::binary)
                .write(reinterpret_cast<const char *>(frame.data()), std::streamsize(frame.size() * 2));
            std::printf("%zu records, %u blended\n", records.size(), blended);
        }
    } catch (const std::exception &error) { std::fprintf(stderr, "%s\n", error.what()); return 1; }
}

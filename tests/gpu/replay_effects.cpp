// Replay a .gdcmd trace through the GPU's record decoder and its logical
// reference renderer; write every presented frame as raw RGB565 and print
// every pass's records. The clocked GPU model that replay_frames uses does not
// implement blending or added color; this renderer defines them.
#include "nano_gpu/hw/protocol.hpp"
#include "nano_gpu/reference.hpp"
#include <cstdio>
#include <fstream>
#include <map>
#include <stdexcept>
#include <string>

using namespace nano_gpu;
using Bytes = std::vector<std::uint8_t>;

static Bytes memory(0x800000);
static Bytes part(std::uint32_t at, std::size_t size) {
    return {memory.begin() + at, memory.begin() + at + size};
}
static std::uint32_t word(const std::uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | std::uint32_t(p[3]) << 24; }

static void bind(Primitive &primitive, const hw::TextureDescriptor &texture) {
    auto image = std::make_shared<Image>(int(texture.width), int(texture.height), int(texture.pitch_bytes));
    for (unsigned y = 0; y < texture.height; ++y)
        for (unsigned x = 0; x < texture.width; ++x) {
            const auto *p = &memory.at(texture.base + y * texture.pitch_bytes + 2 * x);
            image->at(int(x), int(y)) = std::uint16_t(p[0] | p[1] << 8);
        }
    std::visit([&](auto &item) { item.state.texture = image; }, primitive);
}

static void draw(Renderer &renderer, std::uint32_t descriptor) {
    const auto source = hw::decode_pass_descriptor(part(descriptor, hw::pass_descriptor_bytes));
    Pass pass;
    pass.target = source.target;
    pass.color_load = source.color_load; pass.depth_load = source.depth_load; pass.depth_store = source.depth_store;
    pass.clear_color = source.clear_color; pass.clear_depth = source.clear_depth;
    std::map<std::uint32_t, unsigned> records; // The SDK packs them in drawing order.
    for (unsigned tile = 0; tile < 300; ++tile) {
        const auto *entry = &memory[source.tile_table_address + 8 * tile];
        // The renderer bins for itself, so it cannot keep an empty tile's old contents.
        if (source.skip_empty_tiles && !word(entry + 4)) throw std::runtime_error("a SKIP pass leaves a tile empty");
        for (std::uint32_t i = 0; i < word(entry + 4); ++i) {
            const auto reference = word(&memory[word(entry) + 4 * i]);
            records[reference & 0x7fffff] = reference >> 24;
        }
    }
    std::printf("pass");
    for (const auto &[address, words] : records) {
        auto decoded = hw::decode_record(part(address, 4 * words));
        std::printf(" %u:%08x", words, word(&memory[address]));
        for (auto &primitive : decoded.primitives) {
            if (decoded.texture) bind(primitive, *decoded.texture);
            pass.primitives.push_back(primitive);
        }
    }
    std::printf("\n");
    renderer.render(pass);
}

int main(int argc, char **argv) {
    if (argc != 3) return 2;
    try {
        Renderer renderer;
        std::ifstream file(argv[1], std::ios::binary);
        std::uint8_t head[8];
        unsigned frames = 0;
        while (file.read(reinterpret_cast<char *>(head), 8)) {
            Bytes data(word(head + 4));
            if (!data.empty() && !file.read(reinterpret_cast<char *>(data.data()), std::streamsize(data.size()))) return 4;
            switch (word(head)) {
            case 0x100: case 6: break;
            case 3: case 0x10B: std::copy(data.begin() + 4, data.end(), memory.begin() + word(data.data())); break;
            case 4: draw(renderer, word(data.data())); break;
            case 7: {
                const auto &frame = renderer.color(int(word(data.data())));
                std::ofstream(std::string(argv[2]) + "/frame" + std::to_string(frames++) + ".raw", std::ios::binary)
                    .write(reinterpret_cast<const char *>(frame.data()), std::streamsize(frame.size() * 2));
                renderer.queue_present(int(word(data.data())));
                renderer.vertical_blank();
                break;
            }
            default: throw std::runtime_error("unexpected command");
            }
        }
    } catch (const std::exception &error) {
        std::printf("%s\n", error.what());
        return 1;
    }
    return 0;
}

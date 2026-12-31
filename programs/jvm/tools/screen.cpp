// The GPU of the board, for the VM on the PC: graphics memory and the GPU project's reference renderer behind a pipe.
//   screen FOLDER[,FRAME...]      shown pictures go to FOLDER/FRAME.bmp, all of them or the ones named; "-": none
// A request is a command, the number of bytes that follow, and those bytes. All but WRITE are answered: a result, a number of
// bytes and the bytes. What the GPU would refuse ends this program with a message.
#include "nano_gpu/hw/protocol.hpp"
#include "nano_gpu/reference.hpp"
#include <bitset>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <io.h>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>

using namespace nano_gpu;
using Bytes = std::vector<std::uint8_t>;
enum { WRITE = 3, PASS = 4, COPY = 5, FENCE = 6, PRESENT = 7, READ = 8, BACK = 0x100, STATISTICS = 0x200, LOSE = 0x201 };
constexpr std::uint32_t HEAP = 0x280000, END = 0x800000, SCREEN_BYTES = 0x96000;

static Bytes memory(END, 0xa5);                     // so that memory nobody wrote shows
static Renderer renderer;
static bool finished[2] = {true, true}, deep = true;       // the pictures and the depth hold something that a pass may go on from
static std::uint32_t records_drawn, passes, copies, written, read_bytes;

static void need(bool good, const char *what) { if (!good) throw std::invalid_argument(what); }
static Bytes part(std::uint32_t at, std::size_t size) { need(at >= HEAP && at + size <= END, "an address outside graphics memory"); return {memory.begin() + at, memory.begin() + std::ptrdiff_t(at + size)}; }
static std::uint32_t word(std::uint32_t at) { std::uint32_t v; need(at >= HEAP && at + 4 <= END && at % 4 == 0, "a bad address in a list"); std::memcpy(&v, &memory[at], 4); return v; }

static std::shared_ptr<Image> image_at(const hw::TextureDescriptor &t) {
    auto image = std::make_shared<Image>(int(t.width), int(t.height), int(t.pitch_bytes));
    for (unsigned y = 0; y < t.height; ++y) for (unsigned x = 0; x < t.width; ++x) {
        const auto at = t.base + y * t.pitch_bytes + 2 * x;
        image->at(int(x), int(y)) = std::uint16_t(memory.at(at) | memory.at(at + 1) << 8);
    }
    return image;
}

// The renderer sorts into tiles by itself. The GPU has only the lists, so a pixel outside its record's tiles is an error.
static void check_tiles(const Primitive &primitive, const std::bitset<300> &listed) {
    const Bounds b = primitive_bounds(primitive);
    if (b.empty()) return;
    for (int ty = b.y0 / 32; ty <= (b.y1 - 1) / 32; ++ty) for (int tx = b.x0 / 32; tx <= (b.x1 - 1) / 32; ++tx) {
        if (listed[std::size_t(ty * 20 + tx)]) continue;
        const Bounds in = intersect(b, {tx * 32, ty * 32, tx * 32 + 32, ty * 32 + 32});
        for (int y = in.y0; y < in.y1; ++y) for (int x = in.x0; x < in.x1; ++x) {
            const auto *triangle = std::get_if<Triangle>(&primitive);
            need(triangle && !covered(*triangle, x, y), "a tile's list lacks a record that draws there");
        }
    }
}

static void render(std::uint32_t at) {
    const auto source = hw::decode_pass_descriptor(part(at, hw::pass_descriptor_bytes));
    Pass pass;
    pass.target = source.target;
    need(source.color_load == LoadOp::Clear || finished[source.target], "a pass that goes on from an unfinished picture");
    need(!source.skip_empty_tiles || finished[source.target], "a pass that leaves tiles of an unfinished picture");
    need(source.depth_load == LoadOp::Clear || deep, "a pass that goes on from an unfinished depth");
    pass.color_load = source.color_load; pass.depth_load = source.depth_load; pass.depth_store = source.depth_store;
    pass.clear_color = source.clear_color; pass.clear_depth = source.clear_depth; pass.skip_empty_tiles = source.skip_empty_tiles;
    struct Record { unsigned words = 0; std::bitset<300> tiles; };
    std::map<std::uint32_t, Record> records;        // in memory they are in drawing order
    for (unsigned tile = 0; tile < 300; ++tile) {
        const auto entry = hw::decode_tile_entry(part(source.tile_table_address + 8 * tile, 8));
        std::uint32_t before = 0;
        for (std::uint32_t i = 0; i < entry.count; ++i) {
            const auto reference = hw::decode_reference(word(entry.address + 4 * i));
            need(reference.address > before, "a tile's list is out of order");
            before = reference.address;
            auto &record = records[reference.address];
            need(!record.words || record.words == reference.words, "two sizes for one record");
            record.words = reference.words;
            record.tiles.set(tile);
        }
    }
    need(records.size() <= hw::maximum_primitive_records, "too many records");
    std::map<std::tuple<std::uint32_t, unsigned, unsigned, unsigned>, std::shared_ptr<Image>> images;
    for (const auto &[address, record] : records) {
        auto decoded = hw::decode_record(part(address, 4 * record.words));
        for (auto &primitive : decoded.primitives) {
            check_tiles(primitive, record.tiles);
            if (decoded.texture) {
                const auto &t = *decoded.texture;
                hw::validate_heap_range(t.base, hw::texture_extent(t));
                auto &image = images[{t.base, unsigned(t.width), unsigned(t.height), unsigned(t.pitch_bytes)}];
                if (!image) image = image_at(t);
                std::visit([&](auto &item) { item.state.texture = image; }, primitive);
            }
            pass.primitives.push_back(primitive);
        }
    }
    renderer.render(pass);
    finished[source.target] = true;
    deep = source.depth_store == StoreOp::Store && (!source.skip_empty_tiles || deep);
    records_drawn += std::uint32_t(records.size());
    ++passes;
}

static void copy(const Bytes &payload) {
    const auto c = hw::decode_copy_command(payload);
    if (hw::copy_command_empty(c)) return;
    need(hw::copy_command_in_bounds(c), "a copy outside the screen or the image");
    if (c.image_source) renderer.copy_image(*image_at(c.image), c.target, c.source_origin, c.destination_origin, c.width, c.height);
    else renderer.copy_rect(c.source, c.target, c.source_origin, c.destination_origin, c.width, c.height);
    if (c.width == 640 && c.height == 480) finished[c.target] = c.image_source || finished[c.source];
    ++copies;
}

// Another program had the screen: its data is everywhere, and it left both pictures and the depth unfinished.
static void lose(bool reset) {
    for (std::size_t i = HEAP; i < END; ++i) memory[i] = std::uint8_t(i * 197 >> 3 ^ 0x55);
    Image rubbish(640, 480, 1280);
    for (int y = 0; y < 480; ++y) for (int x = 0; x < 640; ++x) rubbish.at(x, y) = std::uint16_t(x * 77 ^ y * 1031);
    for (int i = 0; i < 3; ++i) {                   // an odd number: the hidden picture is the other one now
        renderer.copy_image(rubbish, renderer.back_id(), {0, 0}, {0, 0}, 640, 480);
        renderer.queue_present(renderer.back_id());
        renderer.vertical_blank();
    }
    finished[0] = finished[1] = deep = reset;
}

static Bytes read(std::uint32_t at, std::uint32_t count) {
    need(count >= 1 && count <= 512 && at + count <= END, "a bad read");
    Bytes out(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto a = at + i;
        if (a < 2 * SCREEN_BYTES) out[i] = std::uint8_t(renderer.color(int(a / SCREEN_BYTES))[a % SCREEN_BYTES / 2] >> (a & 1) * 8);
        else { need(a >= HEAP, "a read of the depth"); out[i] = memory[a]; }
    }
    read_bytes += count;
    return out;
}

static void save(const std::string &name) {
    std::vector<std::uint8_t> file(54 + 640 * 480 * 3);
    const auto put = [&](std::size_t at, std::uint32_t v) { std::memcpy(&file[at], &v, 4); };
    file[0] = 'B'; file[1] = 'M';
    put(2, std::uint32_t(file.size())); put(10, 54); put(14, 40); put(18, 640); put(22, 480);
    file[26] = 1; file[28] = 24;
    put(34, 640 * 480 * 3);
    const auto &frame = renderer.front_color();
    for (std::size_t y = 0; y < 480; ++y) for (std::size_t x = 0; x < 640; ++x) {
        const Color c = expand_rgb565(frame[(479 - y) * 640 + x]);
        auto *p = &file[54 + (y * 640 + x) * 3];
        p[0] = c.b; p[1] = c.g; p[2] = c.r;
    }
    std::ofstream out(name + ".part", std::ios::binary);
    out.write(reinterpret_cast<const char *>(file.data()), std::streamsize(file.size()));
    out.close();
    need(bool(out), "the picture cannot be written");
    std::remove((name + ".bmp").c_str());
    std::rename((name + ".part").c_str(), (name + ".bmp").c_str());
}

int main(int argc, char **argv) {
    _setmode(0, _O_BINARY);
    _setmode(1, _O_BINARY);
    std::string folder = argc > 1 ? argv[1] : "-";
    std::set<int> wanted;
    for (std::size_t at; (at = folder.rfind(',')) != std::string::npos; folder.resize(at)) wanted.insert(std::atoi(folder.c_str() + at + 1));
    int frame = 0;
    try {
        for (std::uint32_t head[2]; std::fread(head, 4, 2, stdin) == 2;) {
            Bytes in(head[1]), out;
            if (!in.empty() && std::fread(in.data(), 1, in.size(), stdin) != in.size()) break;
            const auto arg = [&](std::size_t i) { need(4 * i + 4 <= in.size(), "words are missing"); return hw::read_u32(in, 4 * i); };
            std::int32_t result = 0;
            switch (head[0]) {
                case WRITE: {
                    const auto at = arg(0), size = std::uint32_t(in.size() - 4);
                    need(size >= 1 && size <= hw::maximum_upload_decoded_bytes, "a bad upload size");
                    need(at >= HEAP && at + size <= END && at % 4 == 0, "a bad upload address");
                    std::memcpy(&memory[at], &in[4], size);
                    written += size;
                    continue;
                }
                case PASS: render(arg(0)); break;
                case COPY: copy(in); break;
                case FENCE: break;
                case LOSE: lose(!in.empty()); break;           // with a word: the GPU was reset
                case PRESENT:
                    need(int(arg(0)) == renderer.back_id(), "the picture shown is not the hidden one");
                    need(finished[arg(0)], "an unfinished picture is shown");
                    renderer.queue_present(int(arg(0)));
                    renderer.vertical_blank();
                    ++frame;
                    if (folder != "-" && (wanted.empty() || wanted.count(frame))) save(folder + "/" + std::to_string(frame));
                    break;
                case READ: out = read(arg(0), arg(1)); break;
                case BACK: result = renderer.back_id(); break;
                case STATISTICS: {
                    const std::uint32_t all[] = {std::uint32_t(frame), passes, records_drawn, copies, written, read_bytes};
                    out.resize(sizeof all);
                    std::memcpy(out.data(), all, sizeof all);
                    break;
                }
                default: need(false, "an unknown command");
            }
            const std::uint32_t reply[2] = {std::uint32_t(result), std::uint32_t(out.size())};
            std::fwrite(reply, 4, 2, stdout);
            std::fwrite(out.data(), 1, out.size(), stdout);
            std::fflush(stdout);
        }
    } catch (const std::exception &error) {
        std::fprintf(stderr, "the GPU refuses: %s\n", error.what());
        return 1;
    }
}

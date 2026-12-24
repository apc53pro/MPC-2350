// Exercise the firmware client with controlled swap timing and real 0.3 replies.
#include "font.h"
#include "nano_gpu.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <deque>

struct Bus {
  uint32_t epoch = 1;
  uint32_t now = 0, completed = 0, front = 0;
  uint32_t sequence = 0, present_sequence = 0, target = 0, token = 0;
  unsigned packets = 0;
  uint16_t opcode = 0;
  bool awaiting_payload = false;
  bool present_pending = false;
  bool allow_swap = false;
  std::deque<uint8_t> replies;

  static uint32_t load(const uint8_t *data) {
    uint32_t value = 0;
    for (unsigned i = 0; i < 4; ++i) value |= uint32_t(data[i]) << (8 * i);
    return value;
  }

  static void store(uint8_t *data, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) data[i] = uint8_t(value >> (8 * i));
  }

  void reply(uint16_t response_opcode, uint32_t response_sequence, uint32_t response_token) {
    uint8_t bytes[28 + 64] = {};
    store(bytes, 0x5550474e);
    bytes[5] = 4;
    bytes[6] = uint8_t(response_opcode);
    bytes[7] = 0x80;
    const unsigned extra = response_opcode == 1 ? 64 : 0;
    store(bytes + 8, 12 + extra);
    store(bytes + 12, response_sequence);
    store(bytes + 16, epoch);
    store(bytes + 24, response_token);
    if (extra) {
      uint8_t *caps = bytes + 28;
      caps[1] = 4;
      caps[2] = 8;
      caps[3] = 32;
      store(caps + 4, 0x800000);
      store(caps + 8, 0x258000);
      store(caps + 12, 1024);
      store(caps + 16, 100);
      store(caps + 52, 640);
      store(caps + 56, 480);
    }
    replies.insert(replies.end(), bytes, bytes + 28 + extra);
  }

  bool write(const uint8_t *data, uint32_t size) {
    if (!awaiting_payload) {
      assert(size == 16);
      opcode = data[6] | (uint16_t(data[7]) << 8);
      assert(!present_pending || opcode == 4);
      sequence = load(data + 12);
      ++packets;
      if (load(data + 8)) {
        awaiting_payload = true;
        return true;
      }
    } else {
      awaiting_payload = false;
    }
    if (opcode == 7) {
      target = load(data);
      token = load(data + 4);
      assert(target == (front ^ 1));
      present_pending = true;
      present_sequence = sequence;
      return true;
    }
    if (opcode == 4) return true; // The test controls when the pass retires.
    if (opcode == 1) reply(opcode, sequence, 0);
    if (opcode == 6) reply(opcode, sequence, load(data));
    completed = sequence;
    return true;
  }

  bool status(uint8_t address, uint8_t *value) {
    ++now;
    if (address == 1 && present_pending && allow_swap) {
      front = target;
      completed = present_sequence;
      reply(7, present_sequence, token);
      present_pending = false;
    }
    *value = 0;
    if (address == 1) *value = replies.empty() ? 1 : 0x11;
    if (address == 2) *value = uint8_t(epoch);
    if (address >= 6 && address <= 9) *value = uint8_t(completed >> ((address - 6) * 8));
    if (address == 14) *value = uint8_t(front);
    constexpr uint8_t fingerprint[] = {0, 4, 8, 32};
    if (address >= 64 && address <= 67) *value = fingerprint[address - 64];
    return true;
  }

  NanoGpuTransport transport() {
    return {this,
      [](void *, uint8_t) { return false; },
      [](void *p, uint8_t *value) {
        auto &replies = static_cast<Bus *>(p)->replies;
        if (replies.empty()) return false;
        *value = replies.front();
        replies.pop_front();
        return true;
      },
      [](void *p, uint8_t a, uint8_t *v) { return static_cast<Bus *>(p)->status(a, v); },
      [](void *p) { return static_cast<Bus *>(p)->now; },
      [](void *p, const uint8_t *d, uint32_t n) { return static_cast<Bus *>(p)->write(d, n); }};
  }
};

void test_cooperative_client() {
  Bus bus;
  NanoGpu client;
  client.set_cooperative();
  assert(client.begin(bus.transport(), font));
  assert(client.busy() && !client.ready() && bus.packets == 0);
  unsigned polls = 0;
  while (client.busy()) {
    const unsigned before = bus.packets;
    client.poll();
    assert(bus.packets - before <= 5 && ++polls < 200);
  }
  assert(client.ready() && polls >= 32 && bus.packets == 130);
  uint8_t capabilities[64] = {};
  assert(client.get_caps(capabilities) && client.busy() && !capabilities[1]);
  client.poll();
  assert(!client.busy() && capabilities[1] == 4);

  char grid[40][60];
  memset(grid, ' ', sizeof(grid));
  assert(client.terminal_present(grid, 0));
  for (unsigned n = 0; !bus.present_pending; ++n) {
    const unsigned before = bus.packets;
    assert(n < 100 && client.busy());
    client.poll();
    assert(bus.packets - before <= 32);
  }
  const unsigned packets = bus.packets;
  for (unsigned i = 0; i < 20; ++i) {
    client.poll();
    assert(client.busy() && !client.presents() && bus.packets == packets);
  }
  bus.allow_swap = true;
  client.poll();
  assert(!client.busy() && client.presents() == 1);
  assert(client.terminal_present(grid, 0) && !client.busy() && bus.packets == packets);
  assert(client.resume_after_abort());
  client.poll();
  assert(client.busy() && !client.ready());
  ++bus.epoch;
  client.poll();
  assert(!client.busy() && client.ready() && bus.packets == packets);
  bus.allow_swap = false;
  assert(client.present_begin(client.back_target(), 123));
  assert(client.frame_ready() == NanoGpu::FrameBusy && client.present_overlapped());
  bus.allow_swap = true;
  assert(client.frame_ready() == NanoGpu::FrameReady);
  bus.now = UINT32_MAX - 50;
  assert(client.fence(123));
  bus.replies.clear();
  client.poll();
  assert(client.busy());
  bus.now += NanoGpu::kReplyDeadlineMs + 1;
  client.poll();
  assert(!client.busy() && !client.ready() && !strcmp(client.error(), "reply wait timeout"));
  puts("PASS cooperative GPU startup, bounded terminal batches, delayed swap, abort and timeout");
}

int main() {
  test_cooperative_client();
  for (bool overlapped : {false, true}) {
    Bus bus;
    NanoGpu client;
    assert(client.begin(bus.transport(), font));
    const uint32_t target = client.back_target();
    if (overlapped) {
      assert(client.present_begin(target, 123));
      assert(client.submit_pass(NanoGpu::kUserHeap));
    } else {
      assert(client.try_present(target, 123) == NanoGpu::FrameReady);
    }

    const unsigned packets = bus.packets;
    const uint32_t now = bus.now;
    client.change_display_owner();
    assert(client.handoff_pending() && client.back_target() == target);
    assert(client.frame_ready() == NanoGpu::FrameBusy);
    assert(bus.now == now + 1 && bus.packets == packets);
    bus.allow_swap = true;
    if (overlapped) {
      assert(client.frame_ready() == NanoGpu::FrameBusy);
      assert(!client.present_pending() && client.handoff_pending());
      assert(client.frame_ready() == NanoGpu::FrameBusy);
      bus.completed = bus.sequence;
    }
    assert(client.frame_ready() == NanoGpu::FrameReady);
    assert(!client.handoff_pending() && client.back_target() == (target ^ 1));
    assert(bus.packets == packets && client.presents() == 1 && bus.replies.empty());

    char grid[40][60];
    memset(grid, ' ', sizeof(grid));
    assert(client.terminal_present(grid, 0));
    assert(client.presents() == 2 && bus.front == (target ^ 1));

    client.set_overlay("NEXT OWNER");
    client.note_app_frame_open();
    assert(client.overlay_present_idle() && client.presents() == 2);
    client.change_display_owner();
    assert(!client.app_frame_open());
    assert(client.frame_ready() == NanoGpu::FrameReady);
    assert(client.overlay_present_idle() && client.presents() == 3);
    client.change_display_owner();
    client.set_overlay(nullptr);
    assert(client.overlay_restore_idle() && client.presents() == 3);
  }

  Bus stalled;
  NanoGpu client;
  assert(client.begin(stalled.transport(), font));
  assert(client.present_begin(client.back_target(), 12));
  client.change_display_owner();
  assert(client.frame_ready() == NanoGpu::FrameBusy);
  stalled.now += NanoGpu::kReplyDeadlineMs;
  assert(client.frame_ready() == NanoGpu::FrameDeviceError);
  assert(!client.handoff_pending() && !client.ready());
  assert(!strcmp(client.error(), "async present timeout"));

  Bus unfinished;
  NanoGpu partial;
  assert(partial.begin(unfinished.transport(), font));
  assert(partial.submit_pass(NanoGpu::kUserHeap));
  partial.change_display_owner();
  assert(partial.handoff_pending() && partial.frame_ready() == NanoGpu::FrameBusy);
  const unsigned packets = unfinished.packets;
  partial.set_overlay("NEXT OWNER");
  assert(partial.overlay_present_idle() && unfinished.packets == packets);
  unfinished.now += NanoGpu::kReplyDeadlineMs;
  assert(partial.frame_ready() == NanoGpu::FrameDeviceError);
  assert(!partial.handoff_pending() && !partial.ready());
  assert(!strcmp(partial.error(), "display handoff timeout"));
  std::puts("PASS GPU focus handoff: both present modes, queued passes, terminal, idle overlay and timeouts");
}

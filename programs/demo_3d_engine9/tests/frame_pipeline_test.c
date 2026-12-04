// frame_pipeline_test.c - check the SDK's pipelined frame calls on the PC.
//
// Drives sdk/narm_gpu_draw.tch against a mock GPU that enforces the rules a
// real double-buffered GPU imposes:
//   - every pass renders into the back buffer, never the displayed one;
//   - every PRESENT names the buffer the frame was rendered into;
//   - frames are presented once each and in submission order.
// Covers the pipelined loop (gpu_draw_submit_frame / gpu_draw_present_submitted),
// the overlapped present with its fallback for older firmware,
// a frame large enough to force a mid-frame flush while a frame is pending,
// mixing in the blocking gpu_draw_present(), and asset invalidation.
//
// Build and run from this directory:
//   gcc -std=gnu17 -O2 -I../../../sdk -I../../../../Compiler_For_NARM
//       frame_pipeline_test.c -o frame_pipeline_test
//   ./frame_pipeline_test
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef unsigned int uint;
#define GD_MAX_RECORDS 64u
#define GD_MAX_REFS 4096u
#include "narm.tch"

static unsigned front = 0;        // Displayed buffer.
static int last_pass_target = -1; // Target of the latest submitted pass.
static int frame_target = -1;     // Target all passes of the current frame use.
static unsigned passes = 0, presents = 0, back_queries = 0, commands = 0;
// Overlapped present, as the firmware implements it: a PRESENT_BEGIN target
// whose reply is unread. Uploads and pass submits pass through; any other
// command reads the reply first, which completes the swap.
static int open_present = -1;
static unsigned overlapped_passes = 0;
static int old_firmware = 0; // No PRESENT_BEGIN: returns unknown (-1).
static void finish_present(void) {
    if (open_present >= 0) { front = (unsigned)open_present; open_present = -1; }
}
// The SDK's 32-byte pass descriptor. The SDK passes buffer addresses as
// 32-bit words (correct on the RP2350, truncated on a 64-bit PC), so the mock
// reads the descriptor array itself rather than the uploaded bytes.
extern uint gdPass[8];

int narm_gpu_submit(unsigned command, const unsigned *args, unsigned words) {
    ++commands;
    if (old_firmware && (command == NARM_GPU_PRESENT_BEGIN || command == NARM_GPU_PRESENT_END)) return -1;
    if (open_present >= 0 && command != NARM_GPU_WRITE_HEAP && command != NARM_GPU_SUBMIT_PASS)
        finish_present();
    switch (command) {
    case NARM_GPU_BACK_TARGET:
        ++back_queries;
        return (int)(front ^ 1u);
    case NARM_GPU_WRITE_HEAP:
        assert(words == 3);
        return 0;
    case NARM_GPU_SUBMIT_PASS: {
        int target = (int)gdPass[1];
        // During an open present the pass draws the buffer its swap frees.
        unsigned back = open_present >= 0 ? (unsigned)open_present ^ 1u : front ^ 1u;
        assert(target == (int)back && "pass renders into the displayed buffer");
        if (open_present >= 0) ++overlapped_passes;
        if (frame_target < 0) frame_target = target;
        assert(target == frame_target && "passes of one frame use different buffers");
        last_pass_target = target;
        ++passes;
        return 0;
    }
    case NARM_GPU_PRESENT:
        assert(words == 2);
        assert((int)args[0] == last_pass_target && "present names another buffer");
        assert(args[0] == (front ^ 1u) && "present of the displayed buffer");
        front = args[0];
        frame_target = -1;
        ++presents;
        return 0;
    case NARM_GPU_PRESENT_BEGIN:
        assert(words == 2);
        assert((int)args[0] == last_pass_target && "present names another buffer");
        assert(args[0] == (front ^ 1u) && "present of the displayed buffer");
        open_present = (int)args[0];
        frame_target = -1;
        ++presents;
        return 0;
    case NARM_GPU_PRESENT_END:
        return 0;
    case NARM_GPU_COPY_RECT:
        assert(args[2] == (front ^ 1u) && "copy into the displayed buffer");
        return 0;
    case NARM_GPU_FENCE:
        return 0;
    default:
        return 0;
    }
}
int narm_gpu_frame_ready(void) { return 1; }
int narm_gpu_try_present(unsigned t, unsigned k) { (void)t; (void)k; return 1; }

#include "narm_gpu_draw.tch"

static void draw_frame(unsigned rects) {
    gpu_draw_clear(0x203040u);
    for (unsigned i = 0; i < rects; ++i) {
        int x = (int)((i * 37u) % 600u), y = (int)((i * 53u) % 440u);
        gpu_draw_rect(x, y, x + 20, y + 20, 0xffffffu);
    }
}

int main(void) {
    // 1. Pipelined loop: each frame is presented one iteration later.
    for (unsigned frame = 0; frame < 10; ++frame) {
        draw_frame(10);
        unsigned before = presents;
        assert(gpu_draw_present_submitted());
        assert(presents == before + (frame ? 1u : 0u));
        assert(gpu_draw_submit_frame());
        assert(gdSubmitted >= 0);
    }
    assert(presents == 9 && passes == 10);

    // 2. A frame with more records than GD_MAX_RECORDS flushes mid-frame:
    //    the pending frame must be presented before that first pass.
    draw_frame(GD_MAX_RECORDS * 3u);
    assert(presents == 10 && "mid-frame flush did not present the pending frame");
    assert(gpu_draw_present_submitted()); // Already presented: no-op.
    assert(presents == 10);
    assert(gpu_draw_submit_frame());
    assert(passes > 11);

    // 3. The blocking gpu_draw_present() presents a pending frame first.
    draw_frame(5);
    assert(gpu_draw_present());
    assert(presents == 12 && gdSubmitted < 0);

    // 4. Invalidation (focus regained) drops a pending frame.
    draw_frame(5);
    assert(gpu_draw_present_submitted());
    assert(gpu_draw_submit_frame() && gdSubmitted >= 0);
    gpu_draw_invalidate_assets();
    assert(gdSubmitted < 0);
    frame_target = -1;
    last_pass_target = -1;
    draw_frame(5);
    assert(gpu_draw_present_submitted() && presents == 12);
    assert(gpu_draw_submit_frame());
    draw_frame(5);
    assert(gpu_draw_present_submitted() && presents == 13);

    // 5. Early preparation: gpu_draw_prepare_frame() sends nothing while a
    //    frame is pending, and the prepared pass targets the right buffer.
    for (unsigned frame = 0; frame < 6; ++frame) {
        draw_frame(12);
        unsigned before = commands;
        assert(gpu_draw_prepare_frame());
        if (gdSubmitted >= 0) assert(commands == before && "prepare sent GPU commands");
        assert(gpu_draw_present_submitted());
        assert(gpu_draw_submit_frame());
    }
    // 6. Drawing after preparing: the pass is prepared again when sent.
    draw_frame(4);
    assert(gpu_draw_prepare_frame());
    gpu_draw_rect(100, 100, 300, 300, 0xff0000u);
    assert(!gdPrepared);
    assert(gpu_draw_present_submitted() && gpu_draw_submit_frame());
    // 7. Incremental frames (no clear): copies into the back buffer must wait
    //    for the swap; preparing them early is skipped.
    for (unsigned frame = 0; frame < 3; ++frame) {
        gpu_draw_rect(10, 10, 40, 40, 0x00ff00u);
        assert(gpu_draw_prepare_frame());
        assert(gpu_draw_present_submitted());
        assert(gpu_draw_submit_frame());
    }
    assert(gpu_draw_present_submitted());

    // 8. The overlapped loop: gpu_draw_submit_frame() alone presents the
    //    previous frame, then sends this one before that PRESENT's reply.
    unsigned before_presents = presents, before_overlaps = overlapped_passes;
    for (unsigned frame = 0; frame < 8; ++frame) {
        draw_frame(12);
        assert(gpu_draw_prepare_frame());
        assert(gpu_draw_submit_frame());
        assert(presents == before_presents + frame);
    }
    assert(overlapped_passes == before_overlaps + 7 && gdPresentOpen && open_present >= 0);
    assert(gpu_draw_present_end() && !gdPresentOpen && open_present < 0);
    // A mid-frame flush and an incremental frame read the reply first.
    draw_frame(GD_MAX_RECORDS * 3u);
    assert(gpu_draw_submit_frame());
    gpu_draw_rect(10, 10, 40, 40, 0x00ff00u);
    assert(gpu_draw_prepare_frame() && gpu_draw_submit_frame());
    assert(gpu_draw_present_submitted() && open_present < 0);
    // 9. Firmware without PRESENT_BEGIN: the blocking PRESENT, no overlap.
    old_firmware = 1;
    before_presents = presents; before_overlaps = overlapped_passes;
    for (unsigned frame = 0; frame < 4; ++frame) {
        draw_frame(8);
        assert(gpu_draw_prepare_frame() && gpu_draw_submit_frame());
    }
    assert(presents == before_presents + 3 && overlapped_passes == before_overlaps && !gdPresentOpen);
    assert(gpu_draw_present_submitted());

    printf("PASS frame pipeline: %u passes, %u presents, %u back-buffer queries\n",
           passes, presents, back_queries);
    return 0;
}

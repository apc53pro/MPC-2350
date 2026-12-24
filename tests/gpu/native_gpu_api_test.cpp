#include "native_abi.h"
#include "native_live_diagnostics.h"
#include "native_gpu_records.h"
#include "nano_gpu.h"
#include <assert.h>

namespace {
NativeContextV1 owner{};
NanoGpu gpu;
bool focused = false;
bool fail_fence = false;
unsigned device_calls = 0;
uint32_t last_token = 0;
NanoGpu::FrameResult frame_result = NanoGpu::FrameBusy;
bool recovery_requested = false;
bool occupied = false, capturing = false, defer = false, stall = false;
bool gpu_display_busy() { return occupied; }
bool screenshot_busy() { return capturing; }
int32_t retry_service(NativeContextV1 *) { defer = true; return NARM_SERVICE_ERR_BUSY; }

bool valid_service_arguments(NativeContextV1 *context, const uint32_t *args,
                             uint32_t words)
{
  return context == &owner && words <= 14u && (words == 0u || args);
}

bool has_capability(NativeContextV1 *context, uint64_t capability)
{
  return (context->granted_capabilities_low & capability) != 0;
}
bool native_owns_gpu(NativeContextV1 *) { return focused; }
bool native_pointer_valid(NativeContextV1 *, const void *pointer,
                          uint32_t bytes, uint32_t alignment)
{
  const auto address = reinterpret_cast<uintptr_t>(pointer);
  return alignment == 1u && address >= 0x1000u && address < 0x1800u &&
         bytes <= 0x1800u - address;
}
bool native_readable_valid(NativeContextV1 *context, const void *p,
                           uint32_t bytes, uint32_t alignment)
{
  return native_pointer_valid(context, p, bytes, alignment);
}
NanoGpu &gpu_display_client() { return gpu; }
bool gpu_display_link_status(uint8_t *) { return true; }
bool gpu_display_abort() { recovery_requested = true; return true; }
bool gpu_display_begin() { return false; }
void native_fault_checkpoint(uint32_t) {}
constexpr uint32_t NARM_PHASE_VIDEO = 0x20000000u;

#include "native_gpu_api_impl.h"
}

bool NanoGpu::begin(NanoGpuTransport, const uint16_t (*)[16])
{
  online_ = true;
  return true;
}
bool NanoGpu::get_caps(uint8_t *) { ++device_calls; return true; }
bool NanoGpu::get_status(uint8_t *) { ++device_calls; return true; }
bool last_during_pass = false;
bool NanoGpu::write_heap(uint32_t, const uint8_t *, uint32_t, bool during_pass)
{
  ++device_calls;
  last_during_pass = during_pass;
  return true;
}
bool NanoGpu::submit_pass(uint32_t) { ++device_calls; return true; }
bool NanoGpu::copy_rect(const uint32_t *) { ++device_calls; return true; }
bool NanoGpu::fence(uint32_t token)
{
  ++device_calls;
  last_token = token;
  if (fail_fence) online_ = false;
  return online_;
}
bool NanoGpu::present(uint32_t target, uint32_t token)
{
  ++device_calls;
  last_token = token;
  front_ = target;
  return true;
}
bool NanoGpu::read_memory(uint32_t, uint32_t, uint8_t *) { ++device_calls; return true; }
unsigned present_finishes = 0;
bool NanoGpu::present_begin(uint32_t target, uint32_t token)
{
  ++device_calls;
  last_token = token;
  pending_present_ = {1, target, token, 0, true};
  return true;
}
bool NanoGpu::present_finish()
{
  if (stall) return false;
  if (present_overlapped()) {
    front_ = pending_present_.target;
    pending_present_ = {};
    ++present_finishes;
  }
  return online_;
}
NanoGpu::FrameResult NanoGpu::frame_ready() { return frame_result; }
NanoGpu::FrameResult NanoGpu::try_present(uint32_t, uint32_t token)
{
  last_token = token;
  return frame_result;
}

void verify_records()
{
  constexpr uint32_t heap = NanoGpu::kUserHeap;
  uint8_t out[32];
  auto word = [&out](unsigned i) {
    const auto *p = out + 4 * i;
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
  };
  assert(native_gpu_encode_pass(out, 1, 7, 0xabcd, 0xffffff, heap));
  assert(word(0) == 0x3153504e && word(1) == 1 && word(2) == 7 &&
         word(3) == 0xabcd && word(4) == 0xffffff && word(5) == heap &&
         word(6) == 300 && word(7) == 0);
  assert(!native_gpu_encode_pass(out, 1, 8, 0, 0, heap));
  assert(!native_gpu_encode_pass(out, 1, 0, 0, 0, 0x800000u - 2396));
  assert(native_gpu_encode_tile(out, heap + 2400, 4) && word(0) == heap + 2400 && word(1) == 4);
  assert(!native_gpu_encode_tile(out, heap, 0));
  assert(native_gpu_encode_tile(out, 0, 0) && word(0) == 0 && word(1) == 0);
}

int main()
{
  verify_records();
  assert(narm_serial_command("GPU_STATUS") == NARM_SERIAL_NONE);
  assert(narm_serial_command("TASKS") == NARM_SERIAL_NONE);
  assert(narm_serial_command("NARMISH") == NARM_SERIAL_NONE);
  assert(narm_serial_command("nArM dIaG") == NARM_SERIAL_DIAG);
  assert(narm_serial_command("NARM CAPTURE TEST") == NARM_SERIAL_CAPTURE_TEST);
  assert(narm_serial_command("NARM UNKNOWN") == NARM_SERIAL_INVALID);

  uint32_t args[14] = {0x1001u};
  assert(native_gpu_submit(nullptr, NARM_GPU_GET_CAPS, args, 1) == NARM_SERVICE_ERR_ARGUMENTS);
  assert(native_gpu_submit(&owner, NARM_GPU_GET_CAPS, args, 1) == NARM_SERVICE_ERR_CAPABILITY);
  owner.granted_capabilities_low = NARM_CAP_GPU;
  assert(native_gpu_submit(&owner, NARM_GPU_GET_CAPS, args, 1) == NARM_SERVICE_ERR_BUSY);
  focused = true;
  assert(native_gpu_submit(&owner, NARM_GPU_GET_CAPS, args, 1) == NARM_SERVICE_ERR_DEVICE);
  assert(native_gpu_submit(&owner, NARM_GPU_LINK_STATUS, args, 1) == NARM_SERVICE_OK);
  assert(native_gpu_submit(&owner, NARM_GPU_ABORT, nullptr, 0) == NARM_SERVICE_OK && recovery_requested);
  assert(native_gpu_submit(&owner, NARM_GPU_RESET, nullptr, 0) == NARM_SERVICE_ERR_DEVICE);
  assert(native_gpu_submit(&owner, NARM_GPU_ENCODE_PASS, args, 1) == NARM_SERVICE_ERR_ARGUMENTS);
  assert(device_calls == 0);
  gpu.begin({}, nullptr);

  assert(native_gpu_submit(&owner, NARM_GPU_GET_CAPS, args, 1) == NARM_SERVICE_OK);
  args[0] = 0x17c1u;
  assert(native_gpu_submit(&owner, NARM_GPU_GET_STATUS, args, 1) == NARM_SERVICE_ERR_ARGUMENTS);
  args[0] = 0x17c0u;
  assert(native_gpu_submit(&owner, NARM_GPU_GET_STATUS, args, 1) == NARM_SERVICE_OK);

  args[0] = NanoGpu::kUserHeap - 1u;
  args[1] = 0x1001u;
  args[2] = 956u;
  assert(native_gpu_submit(&owner, NARM_GPU_WRITE_HEAP, args, 3) == NARM_SERVICE_ERR_ARGUMENTS);
  args[0] = 0x800000u - args[2];
  assert(native_gpu_submit(&owner, NARM_GPU_WRITE_HEAP, args, 3) == NARM_SERVICE_OK);
  ++args[0];
  assert(native_gpu_submit(&owner, NARM_GPU_WRITE_HEAP, args, 3) == NARM_SERVICE_ERR_ARGUMENTS);
  args[0] = NanoGpu::kUserHeap;
  args[2] = 957u;
  assert(native_gpu_submit(&owner, NARM_GPU_WRITE_HEAP, args, 3) == NARM_SERVICE_ERR_ARGUMENTS);
  assert(native_gpu_submit(&owner, NARM_GPU_WRITE_HEAP_DURING_PASS, args, 3) == NARM_SERVICE_ERR_ARGUMENTS);
  args[0] += 1u;
  assert(native_gpu_submit(&owner, NARM_GPU_SUBMIT_PASS, args, 1) == NARM_SERVICE_ERR_ARGUMENTS);
  args[0] -= 1u;
  assert(native_gpu_submit(&owner, NARM_GPU_SUBMIT_PASS, args, 1) == NARM_SERVICE_OK);

  args[2] = 0;
  assert(native_gpu_submit(&owner, NARM_GPU_COPY_RECT, args, 14) == NARM_SERVICE_ERR_ARGUMENTS);
  args[2] = 1;
  assert(native_gpu_submit(&owner, NARM_GPU_COPY_RECT, args, 13) == NARM_SERVICE_ERR_ARGUMENTS);
  assert(native_gpu_submit(&owner, NARM_GPU_COPY_RECT, args, 14) == NARM_SERVICE_OK);
  assert(native_gpu_submit(&owner, NARM_GPU_BACK_TARGET, nullptr, 0) == 1);
  args[0] = 0;
  args[1] = 17;
  assert(native_gpu_submit(&owner, NARM_GPU_PRESENT, args, 2) == NARM_SERVICE_ERR_ARGUMENTS);
  args[0] = 1;
  assert(native_gpu_submit(&owner, NARM_GPU_PRESENT, args, 2) == NARM_SERVICE_OK);
  assert(last_token == 17 && native_gpu_submit(&owner, NARM_GPU_BACK_TARGET, nullptr, 0) == 0);

  args[0] = 0xfffffff0u;
  args[1] = 512u;
  args[2] = 0x1000u;
  assert(native_gpu_submit(&owner, NARM_GPU_READ_MEMORY, args, 3) == NARM_SERVICE_ERR_ARGUMENTS);
  args[0] = 0;
  assert(native_gpu_submit(&owner, NARM_GPU_READ_MEMORY, args, 3) == NARM_SERVICE_OK);
  assert(native_gpu_submit(&owner, 0xffffu, nullptr, 0) == NARM_SERVICE_ERR_UNKNOWN);

  args[0] = 0x12345678u;
  assert(native_gpu_submit(&owner, NARM_GPU_FENCE, args, 1) == NARM_SERVICE_OK);
  assert(last_token == args[0]);
  fail_fence = true;
  assert(native_gpu_submit(&owner, NARM_GPU_FENCE, args, 1) == NARM_SERVICE_ERR_DEVICE);
  assert(device_calls == 9);
  assert(native_gpu_submit(&owner, NARM_GPU_FRAME_READY, nullptr, 0) == 0);
  frame_result = NanoGpu::FrameReady;
  occupied = true;
  assert(native_gpu_submit(&owner, NARM_GPU_FRAME_READY, nullptr, 0) == 0 && !defer);
  assert(native_gpu_submit(&owner, NARM_GPU_TRY_PRESENT, args, 1) == NARM_SERVICE_ERR_ARGUMENTS);
  assert(native_gpu_submit(&owner, NARM_GPU_FENCE, args, 1) == NARM_SERVICE_ERR_BUSY && defer);
  occupied = defer = false;
  capturing = true;
  assert(native_gpu_submit(&owner, NARM_GPU_RESET, nullptr, 0) == NARM_SERVICE_ERR_BUSY && defer);
  capturing = defer = false;
  assert(native_gpu_submit(&owner, NARM_GPU_FRAME_READY, nullptr, 0) == 1);
  args[0] = 1; args[1] = 42;
  assert(native_gpu_submit(&owner, NARM_GPU_TRY_PRESENT, args, 2) == 1 && last_token == 42);
  frame_result = NanoGpu::FrameDeviceError;
  assert(native_gpu_submit(&owner, NARM_GPU_TRY_PRESENT, args, 2) == NARM_SERVICE_ERR_DEVICE);

  // Overlapped present: uploads and pass submits go out before its reply is
  // read; any other command, or PRESENT_END, reads it first.
  gpu.begin({}, nullptr);
  fail_fence = false;
  const uint32_t back = gpu.back_target();
  args[0] = back ^ 1u; args[1] = 77;
  assert(native_gpu_submit(&owner, NARM_GPU_PRESENT_BEGIN, args, 2) == NARM_SERVICE_ERR_ARGUMENTS);
  args[0] = back;
  assert(native_gpu_submit(&owner, NARM_GPU_PRESENT_BEGIN, args, 1) == NARM_SERVICE_ERR_ARGUMENTS);
  assert(native_gpu_submit(&owner, NARM_GPU_PRESENT_BEGIN, args, 2) == NARM_SERVICE_OK);
  assert(gpu.present_overlapped() && last_token == 77);
  args[0] = NanoGpu::kUserHeap; args[1] = 0x1001u; args[2] = 16u;
  assert(native_gpu_submit(&owner, NARM_GPU_WRITE_HEAP, args, 3) == NARM_SERVICE_OK);
  assert(!last_during_pass);
  assert(native_gpu_submit(&owner, NARM_GPU_WRITE_HEAP_DURING_PASS, args, 3) == NARM_SERVICE_OK);
  assert(last_during_pass);
  assert(native_gpu_submit(&owner, NARM_GPU_SUBMIT_PASS, args, 1) == NARM_SERVICE_OK);
  assert(gpu.present_overlapped() && present_finishes == 0);
  assert(native_gpu_submit(&owner, NARM_GPU_PRESENT_END, args, 1) == NARM_SERVICE_ERR_ARGUMENTS);
  stall = true;
  assert(native_gpu_submit(&owner, NARM_GPU_PRESENT_END, nullptr, 0) == NARM_SERVICE_ERR_BUSY && defer);
  assert(gpu.present_overlapped() && present_finishes == 0);
  stall = defer = false;
  assert(native_gpu_submit(&owner, NARM_GPU_PRESENT_END, nullptr, 0) == NARM_SERVICE_OK);
  assert(!gpu.present_pending() && present_finishes == 1 && gpu.back_target() == (back ^ 1u));
  // Ending with none open does nothing.
  assert(native_gpu_submit(&owner, NARM_GPU_PRESENT_END, nullptr, 0) == NARM_SERVICE_OK && present_finishes == 1);
  args[0] = gpu.back_target(); args[1] = 78;
  assert(native_gpu_submit(&owner, NARM_GPU_PRESENT_BEGIN, args, 2) == NARM_SERVICE_OK);
  args[0] = 0x55u;
  assert(native_gpu_submit(&owner, NARM_GPU_FENCE, args, 1) == NARM_SERVICE_OK);
  assert(!gpu.present_pending() && present_finishes == 2 && last_token == 0x55u);
  assert(native_gpu_submit(&owner, NARM_GPU_BACK_TARGET, nullptr, 0) == (int32_t)back);
}

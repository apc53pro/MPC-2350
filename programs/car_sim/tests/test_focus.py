"""Exercise Drive Lab's real frame functions with a focus-aware GPU mock."""

import argparse
from pathlib import Path
import subprocess
import tempfile


SOURCE = Path(__file__).resolve().parents[1] / "car_sim.tc"


def function(source: str, signature: str) -> str:
    start = source.index(signature + " {")
    depth = 1
    end = source.index("{", start) + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


FIXTURE = r'''
#include <cassert>
#include <deque>
using uint = unsigned;

enum Event { NARM_EVENT_NONE, NARM_EVENT_FOCUS_GAINED, NARM_EVENT_FOCUS_LOST,
             NARM_EVENT_CLOSE_REQUESTED };
enum Command { NARM_GPU_BACK_TARGET, NARM_GPU_SUBMIT_PASS, NARM_GPU_COPY_RECT,
               NARM_GPU_PRESENT, NARM_GPU_PRESENT_BEGIN, NARM_GPU_PRESENT_END };
enum Stage { NoInterruption, DuringPacing, BeforePass, DuringClose, DeviceFailure };
enum Metric { CS_PROF_LOGIC, CS_PROF_BUILD, CS_PROF_BIN, CS_PROF_BUS, CS_PROF_VSYNC,
              CS_PROF_GPU, CS_PROF_POLYS, CS_PROF_RECORDS, CS_PROF_REFS };
constexpr uint CS_LOCK_GAP_US = 18000;
Stage stage;
std::deque<Event> events;
int csFocusChanged, csCloseRequested, driverCalls, gdFault, csStatTris, csProfFrames;
int csLock30 = 1;
int csProfile = 1, fences, waits;
uint csWorldBinUs;
uint clockUs, csLastSwap, gdStatRecords, gdStatRefs;

int narm_poll_system_event() {
    if (events.empty()) return NARM_EVENT_NONE;
    auto event = events.front();
    events.pop_front();
    return event;
}
int narm_has_focus() { return 1; }
uint narm_micros() { return clockUs; }
void switchAwayAndBack() {
    events.push_back(NARM_EVENT_FOCUS_LOST);
    events.push_back(NARM_EVENT_FOCUS_GAINED);
}
void narm_sleep_ms(uint ms) {
    clockUs += ms * 1000u;
    if (stage == DuringPacing) switchAwayAndBack();
    if (stage == DuringClose) events.push_back(NARM_EVENT_CLOSE_REQUESTED);
}
void narm_yield() { clockUs += 1000u; }
void cs_step_physics(float) {}
void cs_update_camera(float) {}
void cs_audio_frame(float) {}
void cs_render() {}
void cs_prof_add(Metric, uint) {}
void gd_fence() { ++fences; }
int gpu_draw_prepare_frame() { return 1; }
int gpu_draw_present_end() { ++waits; return 1; }

int narm_gpu_submit(uint command, const uint *, uint) {
    assert(command == NARM_GPU_SUBMIT_PASS);
    ++driverCalls;
    return stage == DeviceFailure ? -5 : 0;
}
int cs_gpu_submit(uint command, const uint *args, uint words);
int gpu_draw_submit_frame() {
    if (stage == BeforePass) switchAwayAndBack();
    return cs_gpu_submit(NARM_GPU_SUBMIT_PASS, nullptr, 0) >= 0;
}
'''

CHECKS = r'''
void reset(Stage next) {
    stage = next;
    events.clear();
    csFocusChanged = csCloseRequested = driverCalls = csProfFrames = 0;
    waits = fences = 0;
    csLastSwap = clockUs = 100000;
}

int main() {
    for (auto frame : {cs_frame, cs_frame_profiled}) {
        reset(NoInterruption);
        assert(frame(1.0f / 30.0f) && driverCalls == 1);

        reset(DuringPacing);
        assert(!frame(1.0f / 30.0f) && driverCalls == 0);
        assert(csFocusChanged && cs_frame_interrupted());

        reset(BeforePass);
        assert(!frame(1.0f / 30.0f) && driverCalls == 0);
        assert(csFocusChanged && cs_frame_interrupted());

        reset(DuringClose);
        assert(!frame(1.0f / 30.0f) && driverCalls == 0);
        assert(csCloseRequested && cs_frame_interrupted());

        reset(DeviceFailure);
        assert(!frame(1.0f / 30.0f) && driverCalls == 1);
        assert(!cs_frame_interrupted());
    }
    csProfile = 2;
    reset(NoInterruption);
    assert(cs_frame_profiled(1.0f / 30.0f) && driverCalls == 1 && fences == 0 && waits == 1);
    csLock30 = 0;
    reset(NoInterruption);
    assert(cs_frame_profiled(1.0f / 30.0f) && driverCalls == 1 && fences == 0 && waits == 0);
    csProfile = 1;
    reset(NoInterruption);
    assert(cs_frame_profiled(1.0f / 30.0f) && driverCalls == 1 && fences == 1 && waits == 1);
}
'''


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compiler", default="g++")
    args = parser.parse_args()
    source = SOURCE.read_text(encoding="utf-8")
    functions = "\n".join(function(source, signature) for signature in (
        "void cs_poll_events()", "int cs_frame_interrupted()",
        "int cs_gpu_submit(uint command, const uint *args, uint words)",
        "void cs_lock_wait()", "int cs_frame_profiled(float dt)", "int cs_frame(float dt)",
    ))
    with tempfile.TemporaryDirectory(prefix="drive-lab-focus-") as directory:
        fixture = Path(directory) / "drive_lab_focus.cpp"
        executable = Path(directory) / "drive_lab_focus.exe"
        fixture.write_text(FIXTURE + functions + CHECKS, encoding="utf-8")
        subprocess.run([args.compiler, "-std=c++17", str(fixture), "-o", str(executable)], check=True)
        subprocess.run([str(executable)], check=True)
    print("Drive Lab paced and profiled frame focus checks passed")


if __name__ == "__main__":
    main()

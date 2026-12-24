"""Host regression tests for the NARMCC compiler and NARM format 2 image output."""

from __future__ import annotations

import argparse
import struct
import subprocess
import tempfile
import sys
from pathlib import Path


ROOT = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT / "tools"))
import narm_image  # noqa: E402
EXAMPLES = ROOT / "examples" if (ROOT / "examples" / "narmcc_video_test.tc").exists() else ROOT


def run(command: list[str], *, expect_ok: bool = True) -> subprocess.CompletedProcess[str]:
    result = subprocess.run(command, cwd=ROOT, text=True, capture_output=True)
    if expect_ok and result.returncode:
        raise AssertionError(
            f"command failed ({result.returncode}): {' '.join(command)}\n"
            f"stdout:\n{result.stdout}\nstderr:\n{result.stderr}"
        )
    return result


def u16(image: bytes, offset: int) -> int:
    return struct.unpack_from("<H", image, offset)[0]


def u32(image: bytes, offset: int) -> int:
    return struct.unpack_from("<I", image, offset)[0]


def inspect(path: Path) -> dict[str, object]:
    raw = path.read_bytes()
    image = narm_image.NarmImage(raw)          # checks magic, format, size and CRC
    assert image.machine == 0x00080001
    assert image.flags & 0x1D == 0x1D
    assert image.flags & ~0x3F == 0
    data = image.section(narm_image.DATA)
    return {
        "bytes": raw,
        "image": image,
        "text_bytes": image.size(narm_image.CODE_FLASH),
        "flags": image.flags,
        "text": image.section(narm_image.CODE_FLASH).contents,
        "rodata": image.section(narm_image.RODATA).contents,
        "data_bytes": data.file_bytes,
        "data": data.contents,
        "bss_bytes": data.memory_bytes - data.file_bytes,
        "api_minor": image.api_minor,
        "capabilities_low": image.capabilities_low,
        "relocations": [(r.patch_offset, r.target_addend, r.patch_section, r.target_section, r.kind)
                        for r in image.relocations],
        "imports": [(service, version, 0) for service, version in image.imports],
    }


def build_compiler(path: Path) -> None:
    run(["g++", "-std=c++17", "-O2", str(ROOT / "narmcc.cpp"), "-o", str(path)])


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compiler", type=Path, help="test an existing NARMCC executable")
    parser.add_argument("--arm-execution", action="store_true",
                        help="also execute call-argument regression probes (requires unicorn)")
    parser.add_argument(
        "--firmware-validator",
        type=Path,
        help="optional native_image_tests executable used to validate generated files",
    )
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix="narmcc-tests-") as temp_text:
        temp = Path(temp_text)
        compiler = args.compiler.resolve() if args.compiler else temp / "narmcc.exe"
        if not args.compiler:
            build_compiler(compiler)

        control_a = temp / "control-a.narm"
        control_b = temp / "control-b.narm"
        video = temp / "video.narm"
        keyboard = temp / "keyboard.narm"
        language = temp / "language.narm"
        graphics = temp / "graphics.narm"
        audio = temp / "audio.narm"
        file_io = temp / "file-io.narm"
        runtime_v9 = temp / "runtime-v9.narm"
        multitask = temp / "multitask.narm"
        filemgr_api = temp / "filemgr-api.narm"
        usb_storage = temp / "usb-storage.narm"
        opt0 = temp / "optimization-o0.narm"
        opt1 = temp / "optimization-o1.narm"
        opt2 = temp / "optimization-o2.narm"
        opt3 = temp / "optimization-o3.narm"
        common = ["-I", str(ROOT)]
        run([str(compiler), str(EXAMPLES / "narmcc_filemgr_api_test.tc"), *common, "-o", str(filemgr_api)])
        filemgr_image = inspect(filemgr_api)
        assert filemgr_image["api_minor"] == 20
        assert filemgr_image["capabilities_low"] == 12
        assert [entry[0] for entry in filemgr_image["imports"]] == [0, 13, 0x0700]
        run([str(compiler), str(EXAMPLES / "narmcc_usb_storage_test.tc"), *common,
             "-o", str(usb_storage)])
        spawn_bg_probe = temp / "spawn-background.tc"
        spawn_bg = temp / "spawn-background.narm"
        spawn_bg_probe.write_text('#include "narm.tch"\n'
            'int main(void){return narm_spawn_background("/a.narm", 0);}\n', encoding="utf-8")
        run([str(compiler), str(spawn_bg_probe), *common, "-o", str(spawn_bg)])
        spawn_bg_image = inspect(spawn_bg)
        assert spawn_bg_image["api_minor"] == 21
        assert spawn_bg_image["capabilities_low"] == 8
        assert [entry[0] for entry in spawn_bg_image["imports"]] == [0, 0x13]
        spawn_bg_probe.write_text('#include "narm.tch"\n'
            'int main(void){return narm_spawn_background("/a.narm");}\n', encoding="utf-8")
        assert run([str(compiler), str(spawn_bg_probe), *common, "-o", str(spawn_bg)],
                   expect_ok=False).returncode != 0
        mouse = temp / "mouse.narm"
        for level in range(4):
            run([str(compiler), str(EXAMPLES / "narmcc_mouse_test.tc"), *common,
                 f"-O{level}", "-o", str(mouse)])
            mouse_image = inspect(mouse)
            assert mouse_image["api_minor"] == 13
            assert mouse_image["capabilities_low"] == 35
            assert [entry[0] for entry in mouse_image["imports"]] == [0, 4, 0x0100, 0x0101, 0x0400]
        mouse_probe = temp / "mouse-probe.tc"
        mouse_probe.write_text('#include "narm.tch"\n'
            'int main(void){struct NarmMouseState s;struct NarmMouseEvent e;'
            'struct NarmMouseMotion m;'
            'return sizeof(s)+sizeof(e)+sizeof(m)+'
            'narm_mouse_get_state(&s)+narm_mouse_poll_event(&e)+'
            'narm_mouse_read_motion(&m)+narm_mouse_set_cursor_visible(1)+'
            'narm_mouse_set_relative_mode(0)+narm_mouse_dropped_events();}\n', encoding="utf-8")
        run([str(compiler), str(mouse_probe), *common, "-o", str(mouse)])
        assert inspect(mouse)["capabilities_low"] == 32
        assert [entry[0] for entry in inspect(mouse)["imports"]] == [0, 0x0101]
        for call in ("narm_mouse_get_state(1)", "narm_mouse_poll_event(1)",
                     "narm_mouse_read_motion(1)", "narm_mouse_set_relative_mode()",
                     "narm_mouse_set_cursor_visible()", "narm_mouse_dropped_events(1)"):
            mouse_probe.write_text('#include "narm.tch"\nint main(void){return '+call+';}\n', encoding="utf-8")
            assert run([str(compiler), str(mouse_probe), *common, "-o", str(mouse)], expect_ok=False).returncode != 0
        run([str(compiler), str(EXAMPLES / "narmcc_control_flow_test.tc"), *common, "-o", str(control_a)])
        run([str(compiler), str(EXAMPLES / "narmcc_control_flow_test.tc"), *common, "-o", str(control_b)])
        run([str(compiler), str(EXAMPLES / "narmcc_video_test.tc"), *common, "-o", str(video)])
        run([str(compiler), str(EXAMPLES / "narmcc_keyboard_test.tc"), *common, "-o", str(keyboard)])
        run([str(compiler), str(EXAMPLES / "narmcc_language_test.tc"), *common, "-o", str(language)])
        run([str(compiler), str(EXAMPLES / "narmcc_graphics_api_test.tc"), *common, "-o", str(graphics)])
        run([str(compiler), str(EXAMPLES / "narmcc_audio_test.tc"), *common, "-o", str(audio)])
        run([str(compiler), str(EXAMPLES / "narmcc_file_io_test.tc"), *common, "-o", str(file_io)])
        run([str(compiler), str(EXAMPLES / "narmcc_runtime_v9_test.tc"), *common, "-o", str(runtime_v9)])
        run([str(compiler), str(EXAMPLES / "narmcc_multitask_test.tc"), *common,
             "--default-mode", "background", "-o", str(multitask)])
        for level, output in enumerate((opt0, opt1, opt2, opt3)):
            run([str(compiler), str(EXAMPLES / "narmcc_optimization_test.tc"),
                 *common, f"-O{level}", "-o", str(output)])

        control = inspect(control_a)
        assert control_a.read_bytes() == control_b.read_bytes(), "output is not deterministic"
        assert control["text_bytes"] > 0
        assert control["data_bytes"] == 8
        assert control["bss_bytes"] == 4
        assert control["relocations"] == [(4, 0, narm_image.DATA, narm_image.DATA, narm_image.RELOC_ADDRESS)]
        assert control["imports"] == [(0, 1, 0)]

        visual = inspect(video)
        assert visual["text_bytes"] > control["text_bytes"]
        assert visual["capabilities_low"] == 1
        assert visual["api_minor"] >= 5
        assert [entry[0] for entry in visual["imports"]] == [0, 4, 0x0400]

        keyboard_image = inspect(keyboard)
        assert keyboard_image["capabilities_low"] == 3
        assert keyboard_image["api_minor"] >= 5
        assert [entry[0] for entry in keyboard_image["imports"]] == [0, 4, 0x0100, 0x0400]

        native_language = inspect(language)
        assert native_language["data_bytes"] == 32
        assert native_language["flags"] == 0x1F
        assert native_language["bss_bytes"] == 4
        assert native_language["data"][0:4] == bytes([0xFF, 2, 0xFD, 4])
        assert native_language["data"][8:14] == bytes([0x34, 0x12, 0xCD, 0xAB, 7, 0])
        assert native_language["data"][24:28] == struct.pack("<f", -2.0)
        assert any(entry[4] == narm_image.RELOC_THUMB_FUNC for entry in native_language["relocations"]), "function GOT relocation missing"
        assert b"\xa0\x47" in native_language["text"], "indirect BLX call was not emitted"
        assert b"\x0f\xb4" in native_language["text"], "AAPCS register-argument save was not emitted"
        assert b"\x30\xee\x20\x0a" in native_language["text"], "VADD.F32 was not emitted"
        assert b"\x20\xee\x20\x0a" in native_language["text"], "VMUL.F32 was not emitted"

        graphics_image = inspect(graphics)
        assert graphics_image["capabilities_low"] == 1
        assert graphics_image["api_minor"] >= 5
        assert graphics_image["flags"] & 0x02, "3D float arguments did not request FPU access"
        assert [entry[0] for entry in graphics_image["imports"]] == [0, 0x0400]

        audio_image = inspect(audio)
        assert audio_image["capabilities_low"] == 4
        assert audio_image["api_minor"] == 20
        assert [entry[0] for entry in audio_image["imports"]] == [0, 4, 0x0700]
        # Audio interface 2.0: the import names major version 2.
        assert [entry for entry in audio_image["imports"] if entry[0] == 0x0700][0][1] == 2

        audio_probe = temp / "audio-probe.tc"
        # The voice-table call takes the table and its count.
        audio_probe.write_text(
            '#include "narm.tch"\nstruct NarmAudioVoice v[2];\n'
            'int main(void) { return narm_audio_voices(&v[0]); }\n', encoding="utf-8")
        failure = run([str(compiler), str(audio_probe), *common, "-o", str(audio)], expect_ok=False)
        assert failure.returncode != 0
        assert "narm_audio_voices expects 2 argument(s)" in failure.stderr
        # Interface 1.x built-ins were removed.
        for name in ("narm_audio_play_wav", "narm_audio_play_pcm", "narm_audio_allocate_voice",
                     "narm_audio_position", "narm_audio_pause", "narm_audio_stop"):
            audio_probe.write_text('#include "narm.tch"\n'
                                   f'int main(void) {{ return {name}(0); }}\n', encoding="utf-8")
            failure = run([str(compiler), str(audio_probe), *common, "-o", str(audio)],
                          expect_ok=False)
            assert failure.returncode != 0, name

        file_image = inspect(file_io)
        assert file_image["capabilities_low"] == 8
        assert file_image["api_minor"] >= 7
        assert [entry[0] for entry in file_image["imports"]] == [0, 0x0300]

        usb_storage_image = inspect(usb_storage)
        assert usb_storage_image["capabilities_low"] == 16
        assert usb_storage_image["api_minor"] == 12
        assert [entry[0] for entry in usb_storage_image["imports"]] == [0, 14, 15, 16]

        runtime_v9_image = inspect(runtime_v9)
        assert runtime_v9_image["capabilities_low"] == 10
        assert runtime_v9_image["api_minor"] >= 9
        assert [entry[0] for entry in runtime_v9_image["imports"]] == [0, 5, 6, 7, 0x0100]

        multitask_image = inspect(multitask)
        assert multitask_image["flags"] == 0x3D
        assert multitask_image["api_minor"] >= 10
        assert [entry[0] for entry in multitask_image["imports"]] == [0, 8, 9, 10, 11, 12]

        optimized = [inspect(path) for path in (opt0, opt1, opt2, opt3)]
        assert optimized[1]["text_bytes"] < optimized[0]["text_bytes"], \
            "-O1 did not reduce the optimization probe"
        assert optimized[2]["text_bytes"] <= optimized[1]["text_bytes"]
        assert optimized[3]["text_bytes"] < optimized[2]["text_bytes"], \
            "-O3 did not eliminate an unreachable function"
        assert b"\xb0\xfb" in optimized[0]["text"], \
            "-O0 probe no longer exercises unsigned division"
        assert optimized[1]["text"].count(b"\xb0\xfb") < \
               optimized[0]["text"].count(b"\xb0\xfb"), \
            "-O1 failed to strength-reduce constant unsigned remainder"

        bad_source = temp / "unsupported.tc"
        bad_source.write_text("long double value; int main(void){return 0;}\n", encoding="utf-8")
        rejected = run([str(compiler), str(bad_source), "-o", str(temp / "bad.narm")], expect_ok=False)
        assert rejected.returncode != 0
        assert "narmcc error:" in rejected.stderr

        large_source = temp / "large_data.tc"
        large_source.write_text("unsigned large[1310721]; int main(void){large[1310720]=42;return large[1310720]-42;}\n", encoding="utf-8")
        large_image = temp / "large_data.narm"
        run([str(compiler), str(large_source), "-O3", "-o", str(large_image)])
        assert inspect(large_image)["bss_bytes"] > 4 * 1024 * 1024
        if args.firmware_validator:
            run([str(args.firmware_validator.resolve()), str(large_image)])

        if args.arm_execution:
            from narmcc_argument_execution_tests import run_regressions
            run_regressions(compiler, temp)

        if args.firmware_validator:
            run([str(args.firmware_validator.resolve()), str(control_a)])
            run([str(args.firmware_validator.resolve()), str(video)])
            run([str(args.firmware_validator.resolve()), str(keyboard)])
            run([str(args.firmware_validator.resolve()), str(language)])
            run([str(args.firmware_validator.resolve()), str(graphics)])
            run([str(args.firmware_validator.resolve()), str(audio)])
            run([str(args.firmware_validator.resolve()), str(file_io)])
            run([str(args.firmware_validator.resolve()), str(usb_storage)])
            run([str(args.firmware_validator.resolve()), str(multitask)])

    print("narmcc_tests: all tests passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

# PS/2 keyboard and mouse input

## Wiring (RP2350B GPIO numbers)

| Signal | GPIO | PS/2 mini-DIN contact |
| --- | ---: | ---: |
| Mouse clock | 46 | 5 |
| Mouse data | 45 | 1 |
| Mouse ground | GND | 3 |
| Mouse supply | board 5 V | 4 |
| Existing keyboard clock | 28 | 5 on keyboard connector |
| Existing keyboard data | 27 | 1 on keyboard connector |

GPIO45 and GPIO46 are dedicated to the mouse. GPU control and handshakes use
GPIO35–40. The mouse pins are `PS2_MOUSE_CLOCK` and `PS2_MOUSE_DATA` near the
top of `MPC-2350_Firmware.ino`; if clock and data are wired the other way
round, swap the two values and rebuild. Compile-time checks reject GPIO47
(PSRAM chip select), pins above 47 and pins already in use. Keyboard and
mouse share PIO1, which sees one 32-GPIO window, so all four PS/2 pins must
lie in GPIO0–31 or all in GPIO16–47; the transport selects the window.
The previous mouse pins, GPIO1 and GPIO26, are free again.

### Mouse power: use a strong 5 V source

The mouse needs a solid 5 V supply. A weak supply makes it report motion
that never happened, and no firmware change can remove that.

Observed on the board (2026-11-08 to 2026-11-10), with an A4 TECH SWW-35
PS/2 mouse and the board powered from a PC USB port:

- The mouse supply measured **4.6 V** at connector contact 4.
- With nobody touching it, the mouse sent about 120 reports per second
  without stopping. Every report had dx = 0 and dy between about −14 and
  +14, more of it upward. The cursor stayed pinned to the top of the screen
  and barely followed the hand.
- The PS/2 link itself was clean: 9.18 million bytes, 0 bad frames. The
  decoded packets matched the raw bytes. Basic 3-byte mode
  (`MOUSE_RECONNECT BASIC`) showed the same motion, so the packet format was
  not the cause.
- The same mouse worked normally on a Windows PC.

Powering the board from a power bank instead of the PC USB port fixed it:
the mouse then tracked smoothly every time. The PC port could not hold the
rail up under the board's load, and the mouse supply comes from that rail.

If the cursor drifts or ignores movement:

1. Send `PS2_STATUS` twice a few seconds apart, without touching the mouse.
   If `reports` keeps rising and the motion line shows counts, the mouse is
   reporting false motion. A still mouse sends no reports.
2. Measure the voltage between contacts 4 and 3 at the mouse connector. It
   should be 4.75–5.25 V.
3. Power the board from a stronger source, such as a power bank or a
   dedicated 5 V supply, rather than a PC USB port.
Use the connector's numbered contacts; front/rear views are mirrored. Clock
and data are open-collector lines: use suitable pull-ups and the board's
bidirectional voltage interface. Connect a PS/2-compatible mouse with power off.

### When the mouse never connects

Send `PS2_STATUS`, then `MOUSE_RECONNECT BASIC` over USB serial. Allow eight
seconds for the result. BASIC sends reset (`FF`) and enable reporting (`F4`).
The [EM84510EP specification, sections 6.1 and 8](https://dtsheet.com/doc/1305981/data-sheet)
lists `FA AA 00` after reset and `FA` after enable. A failure at `F4` means the
firmware has already accepted the self-test and mouse ID. The controller can
answer `FE` for invalid input and `FC` after two consecutive invalid inputs.
Once BASIC works, use `MOUSE_RECONNECT` to negotiate wheel support.

The mouse supplies pull-ups on CLK and DATA. With 5.12 V at VDD, the specified
rising threshold can be as high as 4.10 V on the **mouse side**. Check both
sides of the bidirectional level shifter. The RP2350B end should idle near
3.3 V. GPIO45 and GPIO46 are ADC-capable pins without 5 V tolerance. See the
[RP2350 datasheet, section 14 and erratum RP2350-E9](https://datasheets.raspberrypi.com/rp2350/rp2350-datasheet.pdf).
On A2, investigate E9 if a weak low drive leaves the RP input near 2.2 V.
The bus needs pull-ups and an active low drive in each direction.

On a logic analyzer, the host holds DATA low as it releases CLK. CLK must
rise and then fall under mouse control before the host sets bit 0. Counting
the host's lingering low level as that first falling edge can lose the
request or shift the command one bit early. Reconnect diagnostics distinguish
failure to rise, no first mouse clock, an interrupted transfer and wire ACK
failures. All waits for one transmission share a 20 ms limit.

In `PS2_STATUS`, `streaming=1` confirms physical mouse setup. The keyboard
pointer can independently set `connected=1`. The wire counters exclude keyboard
motion. The `invalid` counter and `BAD` trace markers also include forced
receiver recovery after a command timeout or flash pause.

## Reception and coordinates

PIO1 uses two claimed state machines and one shared 32-instruction program.
Each state machine samples a complete 11-bit PS/2 frame independently. A
RX-FIFO-not-empty interrupt enabled only on Core 1 drains both FIFOs, validates
start/stop/odd parity and delivers bytes. Core 1 no longer services individual
PS/2 clock edges. Keyboard Set-2 decoding, normalized events and the existing
application keyboard API are retained.

The keyboard IRQ publishes bytes to a single-producer/single-consumer ring
with acquire/release ordering. Foreground parsing does not use Arduino's
noInterrupts()/interrupts() nesting stack. Each poll processes at most 31 bytes,
including when new input arrives during decoding. Overflow/error recovery
flushes uncertain queued input and releases latched keys on the next poll.

The mouse initializes with reset, then tries the IntelliMouse
200/100/80 sample-rate sequence and reads the device ID. The ID can arrive
with or without a separate command acknowledgment. ID 0 uses standard
three-byte reports. IDs 3 and 4 use four-byte wheel reports, with extra
buttons on ID 4. The firmware enables reporting at the negotiated 80 Hz
after reading the ID. Each new command waits at least 200 µs after the last
byte so the device can finish the stop-bit clock.
Its screen hotspot starts at
(320, 240); each completed report immediately updates coordinates, clamped to
x=0..639 and y=0..479. Mouse-up motion reduces screen y. Movement uses the
header's ninth sign bit, so a valid positive delta of 200 stays positive.
Zero axis bytes remain zero even with a retained sign bit; they must not
produce spurious -256 movements. PIO marks frames that start after about
3 ms of idle clock. This lets the decoder
abandon a partial report at the next report boundary, even if the FIFO is
drained in a batch. After a framing error it skips the remaining bytes
until the next marked frame.

Motion uses the signed values carried in the packet. An overflow flag does
not replace either reported delta with a full-scale step.
Button state and report count are available through mouse_runtime_get_state().
The retained NARM API 1.13 input infrastructure defines interface 0x0101
(mouse v1.0, capability bit 5) without
changing the existing context layout. Its state, event queue, raw motion,
cursor visibility and relative mode calls are declared in Compiler_For_NARM/narm.tch.
Input goes only to the focused process. Focus loss/exit restores cursor policy
and clears old input; buttons held during a focus change are suppressed until
released. Raw motion is captured before screen clipping, independently of the
event queue. Relative mode freezes desktop coordinates and hides the requested
cursor. NARM launching uses the GPU firmware and input services remain
available to the focused process.

Command transmission uses bounded host-to-device transactions with interrupts
enabled. An absent mouse gets three reset attempts, then becomes quiet until
a new power-on BAT/ID sequence or a reconnect request. A successful power-on
self-test and device ID start configuration directly, including when the pair
arrives during the initial reset wait. If wheel setup fails,
the firmware resets the mouse and retries wheel setup once. After a second
failure it resets again and enables reporting in the reset-time packet format.

Send `PS2_STATUS` over USB serial to check the connection, report count,
coordinates and current buttons. Its motion line sums the input counts in
each direction before screen clipping, since the previous successful status
request (or startup). It counts invalid frames, standard packets with an
overflow flag, and reports with a delta of at least 128 counts on either
axis. When there was a jump, it prints the last such packet and its device ID.
Send `MOUSE_RECONNECT` to restart
initialization, or `MOUSE_RECONNECT BASIC` to skip wheel negotiation. Both
queue the request for Core 1 and then wait up to 8 s, printing each failed
attempt (the byte being sent and why: the mouse never clocked it in, no
answer, refused with FE/FC/FD, a garbled reply, or an unexpected reply),
whether the mouse connected, and the bytes the mouse sent meanwhile.

Bad/partial frames and FIFO stalls request recovery and a brief clock inhibit.
Before a flash erase/program parks Core 1, both PS/2 clocks are inhibited.
They are released only after external memory is usable again. Device-side
buffering is finite, so this does not promise to preserve unlimited input
generated during an arbitrarily long flash operation.

## Keyboard virtual mouse

While either Windows key is held, the keyboard works as a mouse, for when
the PS/2 mouse is missing or not responding:

| Keys (with Windows held) | Mouse action |
| --- | --- |
| Arrows | Move the pointer: 1 pixel at once, then after 250 ms 100 steps a second, from 2 pixels a step up to 12 (1200 pixels a second); two arrows move diagonally |
| Delete | Left button, held while the key is held (drag works) |
| Page Down | Right button, held while the key is held |
| Home / End | Scroll up / down one wheel step per press and per key repeat |

The mouse runtime publishes these exactly as mouse reports, so every
program sees normal position, button, wheel and relative-motion input, and
the terminal shows its cursor. Once used, the pointer counts as connected
even without a PS/2 mouse. Keys from a real mouse and from the keyboard
combine. A key pressed while Windows is held belongs to the virtual mouse
until it is released, so programs see neither its press, repeats nor
release. A key already held for a program stays the program's. The Windows
keys themselves still reach programs. Releasing Windows stops the motion and
lets go of the buttons. Code: `ps2_keyboard_pointer()` in
`ps2_keyboard_driver.cpp`, `mouse_runtime_set_key_*` in `mouse_runtime.cpp`.

## Display and resources

The terminal draws a GPU cursor once the PS/2 mouse is connected. Its arrow
is a resident RGB565 texture and moves using GPU copies. NARM apps draw
their own cursor from the mouse state. The terminal underscore cursor is
an ordinary glyph copy.

| Block | State machines used | Instruction slots used |
| --- | ---: | ---: |
| PIO1 PS/2 | 2 | 32/32 |
| PIO2 Nano GPU transport | 1 | 31/32 |

There is no video DMA or cursor hardware alarm. The GPU owns its scanout.

## Verification

Run `python tests/ps2/run_tests.py` for the nine retained host checks: PIO RX,
transport mock, flash handshakes, mouse decode/runtime, input policy, native
mouse boundary metadata, keyboard queue/parser, and concurrent mouse trace.
Physical PS/2 electrical timing still needs board verification. Applications
that used the earlier framebuffer API need to migrate to [NARM GPU services](NARM_GPU.md).
See README.md for the GPU terminal build settings and hardware test procedure.

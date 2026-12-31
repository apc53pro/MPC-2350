#include "gpu_display.h"
#include "screenshot.h"
#include "globals.h"
#include "terminal.h"
#include "terminal_funcs.h"
#include "program_runtime.h"
#include "SDmgr.h"
#if defined(ARDUINO_ARCH_RP2040) && !MPC_SD_USE_SPI1
#include <hardware/clocks.h>
#endif
#include <FatFS.h>
#include <memory>
#include <new>
#include <stdio.h>
#include <string.h>
#include "audio_runtime.h"
#include "native_runtime.h"
#include "native_fault_capture.h"
#include "usb_storage_mode.h"
#include "ps2_keyboard_driver.h"
#include "ps2_pio_transport.h"
#include "mouse_runtime.h"
#include "keyboard_runtime.h"

// Core 1 performs the reconnect. Core 0 only observes it, including while
// an application has focus. Keep the large trace snapshot off the hot path.
static struct {
  bool active, traced;
  uint32_t start, last_poll, failures, received_before, reconnect_count;
} reconnect;

static void mouse_reconnect_and_report(bool basic)
{
  if (reconnect.active) { Serial.println("PS2 MOUSE: reconnect in progress"); return; }
  MouseSetupStatus status;
  MouseTraceSnapshot trace = {};
  mouse_runtime_get_setup_status(status);
  reconnect.traced = mouse_runtime_get_trace(trace);
  reconnect.received_before = trace.received;
  reconnect.failures = status.failures;
  reconnect.reconnect_count = status.reconnect_count;
  reconnect.start = reconnect.last_poll = millis();
  reconnect.active = true;
  mouse_runtime_reconnect(basic);
  Serial.println(basic ? "PS2 MOUSE: reconnecting without wheel..." : "PS2 MOUSE: reconnecting...");
}

static bool report_gpu_operation;

static const char *mouse_failure_reason(const MouseSetupStatus &status)
{
  switch (status.reason) {
    case MOUSE_FAIL_TX:
      switch ((Ps2TxResult)status.reply) {
        case Ps2TxResult::Unavailable: return "PS/2 receiver unavailable or busy";
        case Ps2TxResult::ClockHeldLow: return "CLK stayed low after host release";
        case Ps2TxResult::NoDeviceClock: return "CLK rose but mouse never started clocking";
        case Ps2TxResult::ClockStopped: return "clock stopped during command";
        case Ps2TxResult::NoAck: return "missing wire ACK on DATA";
        case Ps2TxResult::AckClockHeldLow: return "CLK stayed low during wire ACK";
        case Ps2TxResult::AckDataHeldLow: return "DATA stayed low after wire ACK";
        default: return "command transfer failed";
      }
    case MOUSE_FAIL_NO_REPLY: return "no answer";
    case MOUSE_FAIL_REFUSED: return "mouse refused it";
    case MOUSE_FAIL_BAD_FRAME: return "garbled reply (framing/parity)";
    case MOUSE_FAIL_UNEXPECTED: return "unexpected reply";
    default: return "unknown failure";
  }
}

void terminal_diagnostics_poll()
{
  if (report_gpu_operation && !gpu_display_busy())
  {
    report_gpu_operation = false;
    echo_message(gpu_display_succeeded() ? "=>GPU READY" : "=>GPU COMMAND FAILED. CHECK USB SERIAL");
  }
  if (!reconnect.active) return;
  const uint32_t now = millis();
  if (now - reconnect.last_poll < 5u) return;
  reconnect.last_poll = now;
  MouseSetupStatus status;
  mouse_runtime_get_setup_status(status);
  const bool acknowledged = status.reconnect_count != reconnect.reconnect_count;
  if (acknowledged && reconnect.failures != status.failures)
  {
    if(status.failures - reconnect.failures > 1u)
      Serial.printf("  %lu attempts failed\n", (unsigned long)(status.failures - reconnect.failures - 1u));
    reconnect.failures = status.failures;
    Serial.printf("  attempt failed sending %02X: %s", status.command, mouse_failure_reason(status));
    if(status.reason == MOUSE_FAIL_REFUSED || status.reason == MOUSE_FAIL_UNEXPECTED)
      Serial.printf(" (%02X)", status.reply);
    Serial.println();
  }
  const bool connected = acknowledged && status.streaming;
  if (!connected && now - reconnect.start < 8000u) return;
  reconnect.active = false;
  if(connected)
    Serial.printf("PS2 MOUSE: connected, %s\n", status.device_id ? "wheel mouse" : "no wheel");
  else
    Serial.println("PS2 MOUSE: not connected after 8 s (Win+arrows still move the pointer)");
  MouseTraceSnapshot trace = {};
  if(reconnect.traced && mouse_runtime_get_trace(trace))
  {
    const uint32_t total = trace.received - reconnect.received_before;
    const uint32_t shown = total < trace.byte_count ? total : trace.byte_count;
    Serial.printf("  bytes from mouse (%lu, last %lu shown):", (unsigned long)total,
                  (unsigned long)shown);
    for(uint32_t i = trace.byte_count - shown; i < trace.byte_count; ++i)
    {
      const MouseByteTrace &b = trace.bytes[i];
      if(b.value & 256u) Serial.printf(" %02X", (unsigned)(b.value & 255u));
      else Serial.print(" BAD");
    }
    Serial.println();
  }
}

// Read-only PS/2 input snapshot over USB Serial: Core 1 decode progress,
// received/invalid frames, queue overflows and the keyboard PIO port state.
static void print_ps2_status()
{
  Ps2KeyboardDiagnostics k;
  ps2_keyboard_get_diagnostics(k);
  Ps2PioDiagnostics p;
  ps2_pio_get_diagnostics(p);
  Serial.print("PS2 KBD: polls="); Serial.print(k.polls);
  Serial.print(" stage="); Serial.print(k.poll_stage);
  Serial.print(" received="); Serial.print(k.received_bytes);
  Serial.print(" parsed="); Serial.print(k.parsed_bytes);
  Serial.print(" invalid="); Serial.print(k.invalid_frames);
  Serial.print(" overflows="); Serial.print(k.queue_overflows);
  Serial.print(" pending="); Serial.print(k.queue_pending);
  Serial.print(" recoveries="); Serial.print(k.recoveries);
  Serial.print(" last_edge_us="); Serial.print(k.last_edge_us);
  Serial.print(" now_us="); Serial.print(micros());
  Serial.print(" dropped_events="); Serial.println(keyboard_dropped_events());
  Serial.print("PS2 PIO: ready="); Serial.print(p.ready);
  Serial.print(" flash_paused="); Serial.print(p.flash_paused);
  Serial.print(" ctrl=0x"); Serial.print(p.ctrl, HEX);
  Serial.print(" fdebug=0x"); Serial.print(p.fdebug, HEX);
  Serial.print(" irq_enable=0x"); Serial.print(p.irq_enable, HEX);
  Serial.print(" irq_pending=0x"); Serial.println(p.irq_pending, HEX);
  for (unsigned i = 0; i < 2; ++i) {
    const Ps2PioPortDiagnostics &d = p.port[i];
    Serial.print(i == 0 ? "PS2 PORT KBD:" : "PS2 PORT MOUSE:");
    Serial.print(" sm="); Serial.print(d.sm);
    Serial.print(" pc="); Serial.print(d.pc);
    Serial.print(" rx_level="); Serial.print(d.rx_level);
    Serial.print(" clk_pin="); Serial.print(d.clock_pin);
    Serial.print(" data_pin="); Serial.print(d.data_pin);
    Serial.print(" clk_high="); Serial.print(d.clock_high);
    Serial.print(" data_high="); Serial.print(d.data_high);
    Serial.print(" clk_out="); Serial.print(d.clock_output);
    Serial.print(" data_out="); Serial.print(d.data_output);
    Serial.print(" clk_fn="); Serial.print(d.clock_function);
    Serial.print(" data_fn="); Serial.print(d.data_function);
    Serial.print(" tx="); Serial.print(d.transmitting);
    Serial.print(" recovering="); Serial.println(d.recovering);
  }
  MouseState mouse;
  mouse_runtime_get_state(mouse);
  MouseSetupStatus setup;
  mouse_runtime_get_setup_status(setup);
  Serial.print("PS2 MOUSE: connected="); Serial.print(mouse.connected);
  Serial.print(" streaming="); Serial.print(setup.streaming);
  Serial.print(" reports="); Serial.print(mouse.reports);
  Serial.print(" x="); Serial.print(mouse.x);
  Serial.print(" y="); Serial.print(mouse.y);
  Serial.print(" buttons=0x"); Serial.println(mouse.buttons, HEX);
  MouseTraceSnapshot trace;
  if(!mouse_runtime_get_trace(trace))
  {
    Serial.println("PS2 MOUSE MOTION: busy");
    return;
  }
  static MouseMotionTrace previous = {};
  static uint32_t previous_invalid = 0;
  const MouseMotionTrace &motion = trace.motion;
  Serial.print("PS2 MOUSE WIRE: valid_bytes="); Serial.print(trace.received - trace.invalid);
  Serial.print(" reports="); Serial.print(trace.reports);
  Serial.print(" setup_failures="); Serial.println(setup.failures);
  const uint32_t jumps = motion.jumps - previous.jumps;
  Serial.print("PS2 MOUSE MOTION: right="); Serial.print(motion.right - previous.right);
  Serial.print(" left="); Serial.print(motion.left - previous.left);
  Serial.print(" down="); Serial.print(motion.down - previous.down);
  Serial.print(" up="); Serial.print(motion.up - previous.up);
  Serial.print(" invalid="); Serial.print(trace.invalid - previous_invalid);
  Serial.print(" overflow="); Serial.print(motion.overflows - previous.overflows);
  Serial.print(" jumps="); Serial.print(jumps);
  if(jumps)
  {
    Serial.print(" last_jump=0x"); Serial.print(motion.last_jump_raw, HEX);
    Serial.print(" id="); Serial.print(motion.last_jump_id);
  }
  Serial.println();
  previous = motion;
  previous_invalid = trace.invalid;
}

String line;

// The longest command (SELECT_PROG_* "name") uses four tokens; the limit only
// bounds the array against long input lines.
static constexpr uint8_t kMaxTokens = 8;
static String tokens[kMaxTokens];
static uint8_t tokenTreeSize = 0;

static bool isValidSymbol(char ch)
{
  static const char symbols[] = "[]();-=_+{}\\/!@#$%^&*:,><'\"|?`~.";

  for(unsigned i = 0; i + 1 < sizeof(symbols); i++)
  {
    if(ch == symbols[i])
    {
      return true;
    }
  }
  return false;
}

static bool isWordChar(char ch)
{
  return isAlpha(ch) || isDigit(ch) || ch == '.' || ch == '_';
}

// Splits a command line into tokens[]. Returns false, with the tokens found so
// far, when the line holds more than kMaxTokens tokens.
static bool codeTokenizer(String code)
{
  for(uint8_t i = 0; i < tokenTreeSize; i++)
  {
    tokens[i] = "";
  }

  code.trim();
  tokenTreeSize = 0;

  unsigned codePtr = 0;
  bool openQuotation = false;

  while(codePtr < code.length())
  {
    const char c = code.charAt(codePtr);

    if(!openQuotation && (c == ' ' || c == '\n' || c == '\t'))
    {
      codePtr++;
      continue;
    }

    if(tokenTreeSize == kMaxTokens)
    {
      return false;
    }

    if(c == '\"')
    {
      openQuotation = !openQuotation;
      tokens[tokenTreeSize++] = String(c);
      codePtr++;
    }else if(openQuotation)
    {
      while(codePtr < code.length() && code.charAt(codePtr) != '\"')
      {
        tokens[tokenTreeSize] += code.charAt(codePtr);
        codePtr++;
      }
      tokenTreeSize++;
    }else if(isValidSymbol(c))
    {
      tokens[tokenTreeSize++] = String(c);
      codePtr++;
    }else if(isWordChar(c))
    {
      while(codePtr < code.length() && isWordChar(code.charAt(codePtr)))
      {
        tokens[tokenTreeSize] += code.charAt(codePtr);
        codePtr++;
      }
      tokenTreeSize++;
    }else
    {
      // An unsupported character ends the command at the tokens before it.
      break;
    }
  }

  if(openQuotation)
  {
    Serial.print("\nCode is fucked because of missing double quotes.");
  }

  return true;
}

char gridBuffer_char[40][60];

int char_grid_buffer_V_draw_offset = 0;

static String selected_program;
static bool program_selected = false;
static bool sdprog = false;

#if defined(ARDUINO_ARCH_RP2040) && !MPC_SD_USE_SPI1
static void print_sd_clocks()
{
  const unsigned ticks = SD.card()->highSpeedTicks();
  const uint32_t sysHz = clock_get_hz(clk_sys);
  const unsigned baseDiv = sdCommandDivisor();
  const SdSpeed speed = sdCurrentSpeed();
  const char *mode = speed == SdSpeed::High ? "HIGH (SD_HS)" :
                     speed == SdSpeed::Medium ? "MEDIUM (SD_MS)" :
                     speed == SdSpeed::Low ? "LOW (SD_LS)" : "DEFAULT (FALLBACK)";
  echo_message(String("    MODE:        ") + mode);
  echo_message(ticks ? "    CMD6:        HIGH SPEED" : "    CMD6:        OFF");
  const uint8_t lastError = sdSpeedError();
  if (lastError) echo_message("    LAST SD ERR: " + String(lastError));
  echo_message("    PIO DIV:     " + (ticks ? String(ticks * 0.25f, 2) : String(baseDiv)));
  if (ticks) echo_message("    CMD CLOCK:   " + String(sysHz / (4u * baseDiv)) + " HZ");
  echo_message("    READ CLOCK:  " + String(sysHz / (ticks ? ticks : 5u * baseDiv)) + " HZ");
  echo_message("    WRITE CLOCK: " + String(sysHz / (ticks ? ticks : 4u * baseDiv)) + " HZ");
}
#endif

// Use a temporary, sequential file. Time the file I/O and final flush,
// excluding pattern generation, verification and directory setup/cleanup.
static constexpr uint32_t kSdTestBytes = 1024u * 1024u;

static const char *measure_sd_file(FirmwareFile &file, uint32_t &writeUs, uint32_t &readUs)
{
  constexpr uint32_t words = 1024;
  constexpr uint32_t bytes = words * sizeof(uint32_t);
  std::unique_ptr<uint32_t[]> buffer(new (std::nothrow) uint32_t[words]);
  if (!buffer) return "NO RAM FOR SD TEST";
  if (!file.preAllocate(kSdTestBytes)) return "CANNOT RESERVE 1 MIB FOR SD TEST";

  // Distinct data at each offset catches out-of-order and repeated blocks.
  const uint32_t seed = micros();
  const auto pattern = [seed](uint32_t i) { return seed ^ (i * 2654435761u); };
  for (uint32_t offset = 0; offset < kSdTestBytes; offset += bytes)
  {
    for (uint32_t i = 0; i < words; ++i) buffer[i] = pattern(offset / 4u + i);
    const uint32_t start = micros();
    if (file.write(buffer.get(), bytes) != bytes) return "SD WRITE FAILED";
    writeUs += micros() - start;
  }
  const uint32_t flushStart = micros();
  if (!file.sync() || !SD.card()->syncDevice()) return "SD WRITE SYNC FAILED";
  writeUs += micros() - flushStart;
  if (!file.seekSet(0)) return "SD SEEK FAILED";

  for (uint32_t offset = 0; offset < kSdTestBytes; offset += bytes)
  {
    memset(buffer.get(), 0, bytes);
    const uint32_t start = micros();
    if (file.read(buffer.get(), bytes) != (int)bytes) return "SD READ FAILED";
    readUs += micros() - start;
    for (uint32_t i = 0; i < words; ++i)
      if (buffer[i] != pattern(offset / 4u + i)) return "SD DATA MISMATCH";
  }
  const uint32_t stopStart = micros();
  if (!SD.card()->syncDevice()) return "SD READ STOP FAILED";
  readUs += micros() - stopStart;
  return writeUs && readUs ? nullptr : "SD TIMER FAILED";
}

static void test_sd_speed()
{
  SdBusGuard guard;
  if (sdEnsureReady() != 1)
  {
    echo_message("=>SD CARD NOT READY.");
    return;
  }
  echo_message("=>SD TEST: 1 MIB WRITE AND READ");
#if defined(ARDUINO_ARCH_RP2040) && !MPC_SD_USE_SPI1
  print_sd_clocks();
#else
  echo_message("    BUS:         SPI1");
#endif
  char path[14];
  snprintf(path, sizeof(path), "/SDT%05lu.TMP", (unsigned long)(micros() % 100000u));
  FirmwareFile file = SD.open(path, O_RDWR | O_CREAT | O_EXCL);
  if (!file)
  {
    echo_message("=>CANNOT CREATE SD TEST FILE.");
    return;
  }

  uint32_t writeUs = 0, readUs = 0;
  const char *failure = measure_sd_file(file, writeUs, readUs);
  // Remove only the file we exclusively created, using its open handle.
  // Never remount and delete by name after a card error.
  const bool removed = !SD.cardErrorCode() && file.remove();
  if (!removed) file.close();
  if (failure)
    echo_message(String("=>") + failure);
  else
  {
    echo_message("    WRITE:       " + String((float)kSdTestBytes / writeUs, 2) + " MB/S");
    echo_message("    READ:        " + String((float)kSdTestBytes / readUs, 2) + " MB/S");
    echo_message("    DATA:        VERIFIED");
  }
  if (!removed) echo_message(String("=>CHECK FOR TEMP FILE ") + path);
  if (SD.cardErrorCode()) echo_message("    SDFAT ERROR: " + String(SD.cardErrorCode()));
}

int8_t terminal_funcs(String code)
{
  code.trim();
  if(!codeTokenizer(code))
  {
    echo_message("=>COMMAND TOO LONG (MAX " + String(kMaxTokens) + " PARTS)");
    return 1;
  }

  // GPU commands drive the bus that a focused program is using. USB serial
  // commands arrive whatever has focus, so accept them only at the terminal.
  // GPU_STATUS reads pins and client state only and stays available.
  if(tokens[0].startsWith("GPU_") && tokens[0] != "GPU_STATUS" &&
     !native_terminal_has_focus())
  {
    Serial.println("GPU: return to the terminal before using GPU commands.");
    return 1;
  }

  if(tokens[0].startsWith("GPU_") && tokens[0] != "GPU_STATUS" &&
     (gpu_display_busy() || screenshot_busy()))
  {
    echo_message("=>GPU BUSY. TRY AGAIN.");
    return 1;
  }
  if(tokens[0] == "GPU_RESET" && tokenTreeSize == 1)
  {
    report_gpu_operation = gpu_display_begin();
  }else if(tokens[0] == "GPU_STATUS" && tokenTreeSize == 1)
  {
    gpu_display_diagnostics();
  }else if(tokens[0] == "GPU_CLOCK")
  {
    const char *text = tokenTreeSize == 2 ? tokens[1].c_str() : "";
    uint32_t requested_hz = 0;
    bool valid = *text != '\0';
    for (; valid && *text; ++text) {
      if (*text < '0' || *text > '9' || requested_hz > 2500000u) valid = false;
      else requested_hz = requested_hz * 10u + (uint32_t)(*text - '0');
    }
    if (!valid || requested_hz < 250000u || requested_hz > 25000000u)
      echo_message("=>USAGE: GPU_CLOCK <250000..25000000 HZ>");
    else if (!(report_gpu_operation = gpu_display_trial_clock(requested_hz)))
      echo_message("=>GPU CLOCK TRIAL FAILED. CHECK USB SERIAL");
  }else if(tokens[0] == "GPU_PROBE" && tokenTreeSize == 1)
  {
    gpu_display_probe();
  }else if(tokens[0] == "GPU_SWAPTEST" && tokenTreeSize == 1)
  {
    gpu_display_swaptest();
  }else if(tokens[0] == "GPU_LATCHTEST" && tokenTreeSize == 1)
  {
    gpu_display_latchtest();
  }else if(tokens[0] == "PS2_STATUS" && tokenTreeSize == 1)
  {
    print_ps2_status();
  }else if(tokens[0] == "MOUSE_RECONNECT" &&
           (tokenTreeSize == 1 || (tokenTreeSize == 2 && tokens[1] == "BASIC")))
  {
    mouse_reconnect_and_report(tokenTreeSize == 2);
  }else if(tokens[0] == "GPU_REGS" && tokenTreeSize == 1)
  {
    gpu_display_regs();
  }else if(tokens[0] == "GPU_DRIVE" && tokenTreeSize == 2)
  {
    // One or two hexadecimal digits, without a 0x prefix.
    char *end = nullptr;
    const unsigned long value = strtoul(tokens[1].c_str(), &end, 16);
    const bool digits = tokens[1].length() >= 1 && tokens[1].length() <= 2 &&
        isxdigit((unsigned char)tokens[1][0]);
    if(!digits || end == nullptr || *end != '\0' || value > 0xFF)
      echo_message("=>USAGE: GPU_DRIVE <HEX BYTE 00..FF>");
    else
      gpu_display_drive((uint8_t)value);
  }else if(tokens[0] == "GPU_HOLD" && tokenTreeSize == 1)
  {
    gpu_display_hold();
  }else if(tokens[0] == "GPU_RELEASE" && tokenTreeSize == 1)
  {
    gpu_display_release();
  }else if(tokens[0] == "SD_HS" || tokens[0] == "SD_MS" ||
           tokens[0] == "SD_LS" || tokens[0] == "SD_TEST")
  {
    if (tokenTreeSize != 1)
      echo_message("=>USAGE: " + tokens[0]);
    else if (native_running_processes() || native_launch_pending() || screenshot_busy())
      echo_message("=>CLOSE PROGRAMS AND FINISH SCREENSHOTS FIRST.");
    else if (tokens[0] == "SD_TEST")
      test_sd_speed();
    else
    {
#if defined(ARDUINO_ARCH_RP2040) && !MPC_SD_USE_SPI1
      SdBusGuard guard;
      const SdSpeed mode = tokens[0] == "SD_HS" ? SdSpeed::High :
                           tokens[0] == "SD_MS" ? SdSpeed::Medium : SdSpeed::Low;
      if (!sdSetSpeed(mode))
        echo_message(sdInitialized ? "=>SD MODE UNAVAILABLE. USING FALLBACK." : "=>SD CARD NOT READY.");
      if (sdInitialized) print_sd_clocks();
#else
      echo_message("=>SD SPEED MODES REQUIRE SDIO.");
#endif
    }
  }else if(tokens[0] == "SD_INFO" && tokenTreeSize == 1) // show SD card info
  {
    SdBusGuard sdBusGuard;
    int8_t sdReady = sdEnsureReady();

    echo_message("=>SD CARD INFO:");
    echo_message(MPC_SD_USE_SPI1 ? "    BUS:         SPI1" : "    BUS:         SDIO 4-BIT");
    echo_message("    MOUNTED:     " + String(sdReady == 1));

    if(sdReady == 1)
    {
#if defined(ARDUINO_ARCH_RP2040) && !MPC_SD_USE_SPI1
      print_sd_clocks();
#endif
      echo_message("    CARD SIZE:   " + String((float)firmwareSdCardSizeBytes() / 1000));
      echo_message("    TOTAL KBYTES: " + String((float)firmwareSdVolumeTotalBytes() / 1000));
      echo_message("    USED KBYTES:  " + String((float)firmwareSdVolumeUsedBytes() / 1000));
    }
    else
    {
      if(!screenshot_busy() && SD.cardErrorCode())
        echo_message("    SDFAT ERROR: " + String(SD.cardErrorCode()));
      echo_message("    CARD SIZE:   0");
      echo_message("    TOTAL KBYTES: 0");
      echo_message("    USED KBYTES:  0");
    }

  }else if(tokens[0] == "SD_FILES" && tokenTreeSize == 1) // show SD card files
  {
    SdBusGuard sdBusGuard;
    if(sdEnsureReady() != 1)
    {
      echo_message("=>SD CARD NOT READY.");
      echo_message("");
      return 1;
    }
    
    FirmwareFile dir = SD.open("/", FIRMWARE_FILE_READ);

    echo_message("=>SD CARD FILES:");

    if(dir == false || dir.isDir() == false)
    {
      echo_message("=>FAILED TO OPEN SD ROOT DIR.");
      echo_message("");
      sdInitialized = false;

      if(dir)
      {
        dir.close();
      }

      return 1;
    }

    int fileCounter = 0;

    while(true)
    {
      FirmwareFile entry;
      entry.openNext(&dir, FIRMWARE_FILE_READ);

      if(entry == false)
      {
        break;
      }

      if(entry.isDir() == false)
      {
        echo_message("    " + String(fileCounter+1) + ". \"" + firmwareFileName(entry) + "\"");
        fileCounter++;
      }

      entry.close();
    }

    dir.close();

  }else if(tokens[0] == "FS_FILES" && tokenTreeSize == 1)
  {
    echo_message("=>FS FILES:");
    if (!flash_storage_begin())
    {
      echo_message(usb_storage_active()
                     ? "=>FLASH FILESYSTEM IS UNAVAILABLE WHILE USB STORAGE MODE IS ON."
                     : "=>FLASH IS NOT FAT-FORMATTED; USE USB_STORAGE ON.");
      echo_message("");
      return 1;
    }

    int fileCounter = 0;
    Dir dir = FatFS.openDir("/");
    while (dir.next())
    {
      if (dir.isFile())
      {
        echo_message("    " + String(fileCounter + 1) + ". \"" + dir.fileName() + "\"");
        fileCounter++;
      }
    }

  }else if(tokens[0] == "SELECT_PROG_SD" && tokens[1] == "\"" && tokens[3] == "\"" && tokenTreeSize == 4)
  {
    // A failed selection keeps the previous one, including its storage.
    if(tokens[2].endsWith(".narm"))
    {
      SdBusGuard sdBusGuard;
      if(sdEnsureReady() != 1)
      {
        echo_message("=>SD CARD NOT READY.");
        echo_message("");
        return 1;
      }

      FirmwareFile sdFile = SD.open(tokens[2].c_str(), FIRMWARE_FILE_READ);

      if(sdFile == true)
      {
        selected_program = tokens[2];
        sdprog = true;
        program_selected = true;

        echo_message("=>SELECTED PROGRAM \"" + selected_program + "\"");
        echo_message("");
      }else
      {
        echo_message("=>NO FILE NAMED \"" + tokens[2] + "\" FOUND IN SD.");
        echo_message("");
      }

      sdFile.close();
    }else
    {
      echo_message("=>TARGET FILE MUST BE .narm");
      echo_message("");
    }

  }else if(tokens[0] == "SELECT_PROG_FS" && tokens[1] == "\"" && tokens[3] == "\"" && tokenTreeSize == 4)
  {
    // A failed selection keeps the previous one, including its storage.
    if (tokens[2].endsWith(".narm"))
    {
      String filePath = tokens[2];

      if (!flash_storage_begin())
      {
        echo_message(usb_storage_active()
                       ? "=>FLASH FILESYSTEM IS UNAVAILABLE WHILE USB STORAGE MODE IS ON."
                       : "=>FLASH IS NOT FAT-FORMATTED; USE USB_STORAGE ON.");
        echo_message("");
        return 1;
      }

      if (!filePath.startsWith("/"))
      {
        filePath = "/" + filePath;
      }

      File fsFile = FatFS.open(filePath, "r");

      if (fsFile)
      {
        selected_program = tokens[2];
        sdprog = false;
        program_selected = true;

        echo_message("=>SELECTED PROGRAM \"" + selected_program + "\"");
        echo_message("");
      }else
      {
        echo_message("=>NO FILE NAMED \"" + tokens[2] + "\" FOUND IN FS.");
        echo_message("");
      }

      fsFile.close();
    }else
    {
      echo_message("=>TARGET FILE MUST BE .narm");
      echo_message("");
    }

  }else if(tokens[0] == "RUN" && tokenTreeSize == 1)
  {
    if (screenshot_busy() || native_launch_pending())
    {
      echo_message("=>WAIT FOR THE SCREENSHOT OR LAUNCH TO FINISH");
      return 1;
    }
    if(usb_storage_active())
    {
      echo_message("=>TURN USB STORAGE OFF BEFORE RUN");
      return 1;
    }
    if(program_selected == true)
    {
      if(sdprog == true)
      {
        if(sdEnsureReady() != 1)
        {
          echo_message("=>SD CARD NOT READY.");
          echo_message("");
          return 1;
        }

        launch_program_sd(selected_program);
      }else
      {
        launch_program_fs(selected_program);
      }
      
    }else
    {
      echo_message("=>NO PROGRAM SELECTED TO BE RUN");
      echo_message("");
    }

  }else if(tokens[0] == "MMBASIC" && tokenTreeSize == 1)
  {
    launch_program_fs("mmbasic.narm");

  }else if(tokens[0] == "FILEMGR" && tokenTreeSize == 1)
  {
    launch_program_fs("filemgr.narm");

  }else if(tokens[0] == "CALC" && tokenTreeSize == 1)
  {
    launch_program_fs("calc640.narm");

  }else if(tokens[0] == "USB_STORAGE" && tokenTreeSize == 2 &&
           (tokens[1] == "ON" || tokens[1] == "ENABLE"))
  {
    echo_message("=>PREPARING USB STORAGE...");
    const int32_t result = usb_storage_enable(0u);
    if (result == USB_STORAGE_RESULT_OK)
    {
      echo_message("=>USB STORAGE R6 ENABLED (FOREGROUND).");
      echo_message("=>FLASH STORAGE IS AVAILABLE TO THE PC.");
      echo_message("=>IF PROMPTED, USE WINDOWS FAT QUICK FORMAT.");
      echo_message("=>EJECT THE DRIVE BEFORE USB_STORAGE OFF.");
    }
    else if (result == USB_STORAGE_RESULT_UNCHANGED)
      echo_message("=>USB STORAGE MODE IS ALREADY ON.");
    else if (result == USB_STORAGE_RESULT_BUSY)
      echo_message(screenshot_busy() ? "=>WAIT FOR THE SCREENSHOT TO FINISH" :
                   native_launch_pending() ? "=>WAIT FOR THE LAUNCH TO FINISH" :
                                             "=>RETURN TO TERMINAL BEFORE USB ON");
    else echo_message("=>FAILED TO ENABLE USB STORAGE MODE.");

  }else if(tokens[0] == "USB_STORAGE" && tokenTreeSize == 2 &&
           (tokens[1] == "OFF" || tokens[1] == "DISABLE"))
  {
    const int32_t result = usb_storage_disable(0u);
    if (result == USB_STORAGE_RESULT_OK)
      echo_message("=>USB STORAGE MODE DISABLED; FLASH FILESYSTEM REMOUNTED.");
    else if (result == USB_STORAGE_RESULT_UNCHANGED)
      echo_message("=>USB STORAGE MODE IS ALREADY OFF.");
    else if (result == USB_STORAGE_RESULT_BUSY)
      echo_message("=>EJECT RP2350FS FROM THE PC BEFORE TURNING STORAGE MODE OFF.");
    else if (result == USB_STORAGE_RESULT_USB)
      echo_message("=>USB FLUSH FAILED. RETRY OFF.");
    else echo_message("=>FAILED TO DISABLE USB STORAGE MODE.");

  }else if(tokens[0] == "USB_STORAGE" && tokenTreeSize == 2 && tokens[1] == "STATUS")
  {
    usb_storage_print_diagnostics();

  }else if(tokens[0] == "WATCHDOG" && tokenTreeSize == 2 &&
           (tokens[1] == "ON" || tokens[1] == "OFF"))
  {
    const bool enabled = tokens[1] == "ON";
    native_stall_watchdog_enable(enabled);
    echo_message(enabled ? "=>STALL WATCHDOG ON (6000 MS)" : "=>STALL WATCHDOG OFF");
  }else if(tokens[0] == "TASKMEM" && tokenTreeSize == 2 &&
           (tokens[1] == "ON" || tokens[1] == "OFF"))
  {
    const bool enabled = tokens[1] == "ON";
    native_memory_trace_enable(enabled);
    echo_message(enabled ? "=>NARM memory trace ON (serial, every 2s)" :
                           "=>NARM memory trace OFF");

  }else if(tokens[0] == "TASKDIAG" && tokenTreeSize == 1)
  {
    native_scheduler_print_diagnostics();

  }else if(tokens[0] == "TASKS" && tokenTreeSize == 1)
  {
    echo_message("=>NARM TASKS:");
    const uint32_t count = native_task_count();
    if (count == 0u) echo_message("   NONE");
    for (uint32_t i = 0; i < count; ++i)
    {
      NativeTaskInfo info = {};
      if (!native_task_info(i, info)) continue;
      const char *mode = info.selected_mode == NARM_RUN_MODE_AUTO ? "AUTO" :
                         info.selected_mode == NARM_RUN_MODE_BACKGROUND ? "BACKGROUND" :
                         "FOREGROUND";
      const char *state = info.state == NATIVE_PROCESS_READY ? "READY" :
                          info.state == NATIVE_PROCESS_RUNNING ? "RUNNING" :
                          info.state == NATIVE_PROCESS_WAITING ? "WAITING" :
                          info.state == NATIVE_PROCESS_SUSPENDED ? "SUSPENDED" :
                          info.state == NATIVE_PROCESS_LOADING ? "LOADING" :
                          info.state == NATIVE_PROCESS_FAULTED ? "FAULTED" : "EXITED";
      echo_message("   PID " + String(info.pid) + " " + String(info.name) +
                   " STATE=" + String(state) +
                   " MODE=" + String(mode) +
                   (info.focused ? " FOCUSED" : ""));
    }

  }else if(tokens[0] == "MEM" && tokenTreeSize == 1)
  {
    // Every running program's memory in each space, then the totals (KB).
    auto row = [](const char *label, uint32_t flash, uint32_t psram, uint32_t sram) {
      char line[64];
      snprintf(line, sizeof(line), "   %-20.20s%7lu%7lu%7lu", label,
               (unsigned long)((flash + 1023u) / 1024u), (unsigned long)((psram + 1023u) / 1024u),
               (unsigned long)((sram + 1023u) / 1024u));
      echo_message(String(line));
    };
    echo_message("=>NARM MEMORY (KB)       FLASH  PSRAM   SRAM");
    const uint32_t count = native_task_count();
    if (count == 0u) echo_message("   NO PROGRAMS RUNNING");
    for (uint32_t i = 0; i < count; ++i)
    {
      NativeTaskInfo info = {};
      if (!native_task_info(i, info)) continue;
      char label[24];
      snprintf(label, sizeof(label), "%lu %s", (unsigned long)info.pid, info.name);
      row(label, info.flash_bytes, info.psram_bytes, info.sram_bytes);
    }
    NativeMemoryTotals totals = {};
    native_memory_totals(totals);
    row("IN USE", totals.flash_used, totals.psram_used, totals.sram_used);
    row("FREE", totals.flash_unused + totals.flash_idle, totals.psram_free, totals.sram_free);
    row("TOTAL", totals.flash_bytes, totals.psram_bytes, totals.sram_bytes);
    if (!totals.store_ready) echo_message("   FLASH STORE UNAVAILABLE (SEE NARM DIAG)");
    else if (totals.flash_idle)
      echo_message("   FLASH FREE INCLUDES " + String((totals.flash_idle + 1023u) / 1024u) +
                   " KB OF INSTALLED PROGRAMS NOT RUNNING");

  }else if(tokenTreeSize == 3 && tokens[0] == "TASK" && tokens[1] == "FOCUS")
  {
    echo_message(native_task_focus((uint32_t)tokens[2].toInt())
                   ? "=>TASK FOCUSED." : "=>TASK PID NOT FOUND.");

  }else if(tokenTreeSize == 3 && tokens[0] == "TASK" && tokens[1] == "CLOSE")
  {
    echo_message(native_task_close((uint32_t)tokens[2].toInt())
                   ? "=>TASK CLOSE REQUESTED." : "=>TASK PID NOT FOUND.");

  }else if(tokenTreeSize == 4 && tokens[0] == "TASK" && tokens[1] == "MODE")
  {
    NativeRunMode mode = NARM_RUN_MODE_AUTO;
    bool validMode = true;
    if(tokens[3] == "FOREGROUND") mode = NARM_RUN_MODE_FOREGROUND;
    else if(tokens[3] == "BACKGROUND") mode = NARM_RUN_MODE_BACKGROUND;
    else if(tokens[3] != "AUTO") validMode = false;
    echo_message(validMode && native_task_set_mode((uint32_t)tokens[2].toInt(), mode)
                   ? "=>TASK MODE CHANGED." : "=>INVALID TASK OR MODE.");

  }else if(tokens[0] == "CLR" && tokenTreeSize == 1)
  {
    memset(gridBuffer_char, ' ', sizeof(gridBuffer_char));
    terminal_aspects.cur.locationX = leftBorder;
    terminal_aspects.cur.locationY = 0;
    char_grid_buffer_V_draw_offset = 0;
    echo_message("====== UNNAMED RP2350 COMPUTER");
    echo_message("====== PRIMARY RUNTIME: NARM");
    echo_message("");

  }else if(tokens[0] == "AUDIO_VOICES" && tokenTreeSize == 1)
  {
    // Programs with a registered voice table (audio interface 2.0).
    uint32_t programs = 0, pid = 0, voices = 0, playing = 0, volume = 0;
    const char *name = nullptr;
    for(uint32_t slot = 0; slot < NARM_MAX_PROCESSES; ++slot)
    {
      if(!native_audio_program(slot, pid, name, voices, playing, volume)) continue;
      ++programs;
      echo_message("   PID " + String(pid) + " " + String(name) + ": " + String(voices) +
                   " VOICES, " + String(playing) + " PLAYING, VOLUME " + String(volume) + "%");
    }
    echo_message("=>" + String(programs) + " PROGRAMS WITH AUDIO; " +
                 String(audio_output_underflow_count()) + " UNDERRUNS, " +
                 String(audio_dropped_voice_count()) + " DROPPED VOICE BLOCKS");
  }else if(tokens[0] == "AUDIO_VOLUME" && (tokenTreeSize == 2 || tokenTreeSize == 3))
  {
    // AUDIO_VOLUME <pid> shows a program's volume; adding a percent sets it
    // (0..100, the same knob as Alt+F5/F6).
    const auto parse_unsigned = [](const String &text, uint32_t limit, uint32_t &value)
    {
      value = 0u;
      if(text.length() == 0u) return false;
      for(uint32_t i = 0; i < text.length(); ++i)
      {
        const char digit = text.charAt(i);
        if(digit < '0' || digit > '9') return false;
        value = value * 10u + (uint32_t)(digit - '0');
        if(value > limit) return false;
      }
      return true;
    };
    uint32_t pid = 0u, percent = 0u;
    if(!parse_unsigned(tokens[1], 0xffffffu, pid) ||
       (tokenTreeSize == 3 && !parse_unsigned(tokens[2], 100u, percent)))
    {
      echo_message("=>USAGE: AUDIO_VOLUME <PID> [0..100 PERCENT]");
    }
    else
    {
      if(tokenTreeSize == 3 && !native_audio_set_program_volume(pid, percent))
        echo_message("=>NO PROGRAM WITH PID " + String(pid));
      bool found = false;
      uint32_t slotPid = 0, voices = 0, playing = 0, volume = 0;
      const char *name = nullptr;
      for(uint32_t slot = 0; slot < NARM_MAX_PROCESSES; ++slot)
      {
        if(!native_audio_program(slot, slotPid, name, voices, playing, volume) || slotPid != pid) continue;
        echo_message("=>PID " + String(pid) + " PROGRAM VOLUME " + String(volume) + "%");
        found = true;
      }
      if(!found && tokenTreeSize == 2) echo_message("=>NO AUDIO PROGRAM WITH PID " + String(pid));
    }
  }  

  return 1;
}

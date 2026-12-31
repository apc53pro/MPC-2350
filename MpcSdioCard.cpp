/**
 * Copyright (c) 2011-2025 Bill Greiman
 * This file is part of the SdFat library for SD memory cards.
 *
 * MIT License
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included
 * in all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
 * OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 */
// Adapted from SdFat 2.3.1 SdCard/PioSdio/PioSdioCard.cpp. Use the
// installed command definitions, PIO instruction arrays and SM configs.
#include "SDmgr.h"
#if !MPC_SD_USE_SPI1
#include "MpcSdioCard.h"
#include <hardware/clocks.h>
#include <hardware/gpio.h>
#include <hardware/timer.h>
#include <pico/platform.h>
#include <pico/time.h>
#include <string.h>
#include <SdCard/PioSdio/PioSdioCard.pio.h>

namespace {
PIO const kPio = pio0;
constexpr uint DAT_FIFO_DEPTH = 8;
static_assert(sizeof(cmd_rsp_program_instructions) / sizeof(uint16_t) == 10 &&
              sizeof(rd_clk_program_instructions) / sizeof(uint16_t) == 5 &&
              sizeof(wr_data_program_instructions) / sizeof(uint16_t) == 4 &&
              sizeof(rd_data_program_instructions) / sizeof(uint16_t) == 4 &&
              sizeof(wr_resp_program_instructions) / sizeof(uint16_t) == 4,
              "Check the SdFat PIO programs before changing the 23-word layout");
static_assert(rd_data_wrap_target == 1 && wr_resp_wrap_target == 2 &&
              rd_data_wrap == 3 && wr_resp_wrap == 3 && SDIO_IRQ == 7,
              "Check the shared SDIO slot and interrupt flag");
static_assert(rd_clk_wrap_target == 3 && rd_clk_wrap == 4,
              "Check the two-instruction High Speed read clock loop");

// Command definitions.
enum { RSP_R0 = 0, RSP_R1 = 1, RSP_R2 = 2, RSP_R3 = 3, RSP_R6 = 6, RSP_R7 = 7 };
static const CmdRsp_t CMD0_R0(CMD0, RSP_R0);
static const CmdRsp_t CMD2_R2(CMD2, RSP_R2);
static const CmdRsp_t CMD3_R6(CMD3, RSP_R6);
static const CmdRsp_t CMD6_R1(CMD6, RSP_R1);
static const CmdRsp_t CMD7_R1(CMD7, RSP_R1);
static const CmdRsp_t CMD8_R7(CMD8, RSP_R7);
static const CmdRsp_t CMD9_R2(CMD9, RSP_R2);
static const CmdRsp_t CMD10_R2(CMD10, RSP_R2);
static const CmdRsp_t CMD12_R1(CMD12, RSP_R1);
static const CmdRsp_t CMD13_R1(CMD13, RSP_R1);
static const CmdRsp_t CMD18_R1(CMD18, RSP_R1);
static const CmdRsp_t CMD25_R1(CMD25, RSP_R1);
static const CmdRsp_t CMD32_R1(CMD32, RSP_R1);
static const CmdRsp_t CMD33_R1(CMD33, RSP_R1);
static const CmdRsp_t CMD38_R1(CMD38, RSP_R1);
static const CmdRsp_t CMD55_R1(CMD55, RSP_R1);
static const CmdRsp_t ACMD6_R1(ACMD6, RSP_R1);
static const CmdRsp_t ACMD13_R1(ACMD13, RSP_R1);
static const CmdRsp_t ACMD41_R3(ACMD41, RSP_R3);
static const CmdRsp_t ACMD51_R1(ACMD51, RSP_R1);

class IoTimeout {
 public:
  explicit IoTimeout(uint ms) : start_(time_us_32()), limit_(ms * 1000u) {}
  bool timedOut() const { return time_us_32() - start_ >= limit_; }
 private:
  uint32_t start_, limit_;
};

// CRC functions.
//------------------------------------------------------------------------------
// See this library's extras folder.
static const uint8_t crc7_table[256] = {
    0x00, 0x12, 0x24, 0x36, 0x48, 0x5a, 0x6c, 0x7e,  // 00 - 07
    0x90, 0x82, 0xb4, 0xa6, 0xd8, 0xca, 0xfc, 0xee,  // 08 - 0f
    0x32, 0x20, 0x16, 0x04, 0x7a, 0x68, 0x5e, 0x4c,  // 10 - 17
    0xa2, 0xb0, 0x86, 0x94, 0xea, 0xf8, 0xce, 0xdc,  // 18 - 1f
    0x64, 0x76, 0x40, 0x52, 0x2c, 0x3e, 0x08, 0x1a,  // 20 - 27
    0xf4, 0xe6, 0xd0, 0xc2, 0xbc, 0xae, 0x98, 0x8a,  // 28 - 2f
    0x56, 0x44, 0x72, 0x60, 0x1e, 0x0c, 0x3a, 0x28,  // 30 - 37
    0xc6, 0xd4, 0xe2, 0xf0, 0x8e, 0x9c, 0xaa, 0xb8,  // 38 - 3f
    0xc8, 0xda, 0xec, 0xfe, 0x80, 0x92, 0xa4, 0xb6,  // 40 - 47
    0x58, 0x4a, 0x7c, 0x6e, 0x10, 0x02, 0x34, 0x26,  // 48 - 4f
    0xfa, 0xe8, 0xde, 0xcc, 0xb2, 0xa0, 0x96, 0x84,  // 50 - 57
    0x6a, 0x78, 0x4e, 0x5c, 0x22, 0x30, 0x06, 0x14,  // 58 - 5f
    0xac, 0xbe, 0x88, 0x9a, 0xe4, 0xf6, 0xc0, 0xd2,  // 60 - 67
    0x3c, 0x2e, 0x18, 0x0a, 0x74, 0x66, 0x50, 0x42,  // 68 - 6f
    0x9e, 0x8c, 0xba, 0xa8, 0xd6, 0xc4, 0xf2, 0xe0,  // 70 - 77
    0x0e, 0x1c, 0x2a, 0x38, 0x46, 0x54, 0x62, 0x70,  // 78 - 7f
    0x82, 0x90, 0xa6, 0xb4, 0xca, 0xd8, 0xee, 0xfc,  // 80 - 87
    0x12, 0x00, 0x36, 0x24, 0x5a, 0x48, 0x7e, 0x6c,  // 88 - 8f
    0xb0, 0xa2, 0x94, 0x86, 0xf8, 0xea, 0xdc, 0xce,  // 90 - 97
    0x20, 0x32, 0x04, 0x16, 0x68, 0x7a, 0x4c, 0x5e,  // 98 - 9f
    0xe6, 0xf4, 0xc2, 0xd0, 0xae, 0xbc, 0x8a, 0x98,  // a0 - a7
    0x76, 0x64, 0x52, 0x40, 0x3e, 0x2c, 0x1a, 0x08,  // a8 - af
    0xd4, 0xc6, 0xf0, 0xe2, 0x9c, 0x8e, 0xb8, 0xaa,  // b0 - b7
    0x44, 0x56, 0x60, 0x72, 0x0c, 0x1e, 0x28, 0x3a,  // b8 - bf
    0x4a, 0x58, 0x6e, 0x7c, 0x02, 0x10, 0x26, 0x34,  // c0 - c7
    0xda, 0xc8, 0xfe, 0xec, 0x92, 0x80, 0xb6, 0xa4,  // c8 - cf
    0x78, 0x6a, 0x5c, 0x4e, 0x30, 0x22, 0x14, 0x06,  // d0 - d7
    0xe8, 0xfa, 0xcc, 0xde, 0xa0, 0xb2, 0x84, 0x96,  // d8 - df
    0x2e, 0x3c, 0x0a, 0x18, 0x66, 0x74, 0x42, 0x50,  // e0 - e7
    0xbe, 0xac, 0x9a, 0x88, 0xf6, 0xe4, 0xd2, 0xc0,  // e8 - ef
    0x1c, 0x0e, 0x38, 0x2a, 0x54, 0x46, 0x70, 0x62,  // f0 - f7
    0x8c, 0x9e, 0xa8, 0xba, 0xc4, 0xd6, 0xe0, 0xf2   // f8 - ff
};
//------------------------------------------------------------------------------
inline static uint8_t CRC7(const uint8_t* data, uint8_t n) {
  uint8_t crc = 0;
  for (uint8_t i = 0; i < n; i++) {
    crc = crc7_table[crc ^ data[i]];
  }
  return crc | 1;
}
//------------------------------------------------------------------------------
// Modified from sdio_crc16_4bit_checksum() in
// https://github.com/ZuluSCSI/ZuluSCSI-firmware
//
static inline __attribute__((always_inline)) uint64_t crc16(uint64_t crc,
                                                            uint32_t data_in) {
  // Shift out 8 bits for each line
  uint32_t data_out = crc >> 32;
  crc <<= 32;

  // XOR outgoing data to itself with 4 bit delay
  data_out ^= (data_out >> 16);

  // XOR incoming data to outgoing data with 4 bit delay
  data_out ^= (data_in >> 16);

  // XOR outgoing and incoming data to accumulator at each tap
  uint64_t xorred = data_out ^ data_in;
  crc ^= xorred;
  crc ^= xorred << (5 * 4);
  crc ^= xorred << (12 * 4);
  return crc;
}
}  // namespace

// PIO0 also runs the I2S output on GPIO6..8. Use SDK reservations for
// everything, including the four words shared between rd_data and wr_resp.
// No block reset, GPIO window change, or hard-coded state machine numbers.
bool MpcSdioCard::pioInit() {
  if (pio_get_gpio_base(kPio) != 0) return false;

  pio_program_t readProgram;
  rd_data_patch_program(&readProgram, m_readCode, m_clkPin);
  // A direction change rewrites words 1..3 directly, without relocation.
  // Both entry points must wait on the same IRQ and neither may have JMPs.
  if (m_readCode[0] != pio_encode_wait_irq(true, false, SDIO_IRQ) ||
      m_readCode[0] != wr_resp_program_instructions[0]) return false;
  for (uint i = 1; i < 4; ++i) {
    if ((m_readCode[i] >> 13) == 0 || (wr_resp_program_instructions[i] >> 13) == 0)
      return false;
  }

  m_sm0 = pio_claim_unused_sm(kPio, false);
  if (m_sm0 < 0) return false;
  m_sm1 = pio_claim_unused_sm(kPio, false);
  if (m_sm1 < 0) return false;
  // The caller unwinds partial claims through pioEnd() on every failure.
  m_cmdRspOffset = pio_add_program(kPio, &cmd_rsp_program);
  if (m_cmdRspOffset < 0) return false;
  m_rdClkOffset = pio_add_program(kPio, &rd_clk_program);
  if (m_rdClkOffset < 0) return false;
  m_wrDataOffset = pio_add_program(kPio, &wr_data_program);
  if (m_wrDataOffset < 0) return false;
  m_sharedOffset = pio_add_program(kPio, &readProgram);
  if (m_sharedOffset < 0) return false;

  m_writing = false;
  m_smMask = (1u << m_sm0) | (1u << m_sm1);
  stopMachines();
  powerUpClockCycles();
  const uint32_t outputs = (1u << m_clkPin) | (1u << m_cmdPin);
  const uint32_t pins = outputs | (0xFu << m_dat0Pin);
  // Preload CLK low, CMD high and DAT0..3 as inputs before handing off SIO.
  pio_sm_set_pins_with_mask(kPio, m_sm0, 1u << m_cmdPin, outputs);
  pio_sm_set_pindirs_with_mask(kPio, m_sm0, outputs, pins);
  m_bypassAdded = pins & ~kPio->input_sync_bypass;
  hw_set_bits(&kPio->input_sync_bypass, m_bypassAdded);
  pio_gpio_init(kPio, m_clkPin);
  pio_gpio_init(kPio, m_cmdPin);
  for (uint i = 0; i < 4; ++i) pio_gpio_init(kPio, m_dat0Pin + i);
  return true;
}

void MpcSdioCard::stopMachines() {
  pio_set_sm_mask_enabled(kPio, m_smMask, false);
  pio_interrupt_clear(kPio, SDIO_IRQ);
}

void MpcSdioCard::pioEnd() {
  if (m_smMask) {
    stopMachines();
    pio_sm_clear_fifos(kPio, m_sm0);
    pio_sm_clear_fifos(kPio, m_sm1);
    gpio_init(m_clkPin);
    gpio_init(m_cmdPin);
    for (uint i = 0; i < 4; ++i) gpio_init(m_dat0Pin + i);
    hw_clear_bits(&kPio->input_sync_bypass, m_bypassAdded);
    m_smMask = 0;
  }
  // The SDK tracks instruction ranges by offset and length. Remove the
  // shared reservation once, even if it currently contains wr_resp.
  if (m_sharedOffset >= 0) pio_remove_program(kPio, &rd_data_program, m_sharedOffset);
  if (m_wrDataOffset >= 0) pio_remove_program(kPio, &wr_data_program, m_wrDataOffset);
  if (m_rdClkOffset >= 0) pio_remove_program(kPio, &rd_clk_program, m_rdClkOffset);
  if (m_cmdRspOffset >= 0) pio_remove_program(kPio, &cmd_rsp_program, m_cmdRspOffset);
  m_sharedOffset = m_wrDataOffset = m_rdClkOffset = m_cmdRspOffset = -1;
  if (m_sm1 >= 0) pio_sm_unclaim(kPio, m_sm1);
  if (m_sm0 >= 0) pio_sm_unclaim(kPio, m_sm0);
  m_sm0 = m_sm1 = -1;
}

void MpcSdioCard::pioConfig(float clkDiv) {
  m_cmdConfig =
      pio_cmd_rsp_program_config(m_cmdRspOffset, m_cmdPin, m_clkPin, clkDiv);
  m_rdClkConfig =
      pio_rd_clk_program_config(m_rdClkOffset, m_dat0Pin, m_clkPin, clkDiv);
  m_rdDataConfig =
      pio_rd_data_program_config(m_sharedOffset, m_dat0Pin, clkDiv);
  m_wrDataConfig =
      pio_wr_data_program_config(m_wrDataOffset, m_dat0Pin, m_clkPin, clkDiv);
  m_wrRespConfig =
      pio_wr_resp_program_config(m_sharedOffset, m_dat0Pin, m_clkPin, clkDiv);
}

// The SD mutex covers this entire operation. Never patch code under a
// running SM. The read and write programs have different wraps and FIFO
// directions, so both machines are reinitialized even for another block.
bool MpcSdioCard::prepareData(bool writing) {
  stopMachines();
  if (writing != m_writing) {
    const uint16_t* code = writing ? wr_resp_program_instructions : m_readCode;
    for (uint i = 1; i < 4; ++i) kPio->instr_mem[m_sharedOffset + i] = code[i];
    m_writing = writing;
  }
  if (pio_sm_init(kPio, m_sm0, writing ? m_wrDataOffset : m_sharedOffset,
                  writing ? &m_wrDataConfig : &m_rdDataConfig) != PICO_OK ||
      pio_sm_init(kPio, m_sm1, writing ? m_sharedOffset : m_rdClkOffset,
                  writing ? &m_wrRespConfig : &m_rdClkConfig) != PICO_OK)
    return fail(SD_CARD_ERROR_ADD_PIO_PROGRAM);
  return true;
}

void MpcSdioCard::powerUpClockCycles() {
  // DAT3 must be high at CMD0 for native SD mode. Release all data lines
  // before clocking a newly inserted card or retrying a failed transfer.
  for (uint i = 0; i < 4; ++i) {
    gpio_init(m_dat0Pin + i);
    gpio_pull_up(m_dat0Pin + i);
  }
  gpio_init(m_cmdPin);
  gpio_pull_up(m_cmdPin);
  gpio_set_drive_strength(m_cmdPin, GPIO_DRIVE_STRENGTH_8MA);
  gpio_put(m_cmdPin, true);
  gpio_set_dir(m_cmdPin, GPIO_OUT);
  gpio_init(m_clkPin);
  gpio_set_drive_strength(m_clkPin, GPIO_DRIVE_STRENGTH_8MA);
  gpio_set_slew_rate(m_clkPin, GPIO_SLEW_RATE_FAST);
  gpio_put(m_clkPin, false);
  gpio_set_dir(m_clkPin, GPIO_OUT);
  constexpr uint rate = 2000u * SD_MAX_INIT_RATE_KHZ;
  const uint halfPeriod = (clock_get_hz(clk_sys) + rate - 1u) / rate;
  busy_wait_us_32(1000);
  for (uint i = 0; i < 80; ++i) {
    busy_wait_at_least_cycles(halfPeriod);
    gpio_put(m_clkPin, true);
    busy_wait_at_least_cycles(halfPeriod);
    gpio_put(m_clkPin, false);
  }
}

// Latch the first error before releasing the bus. No subsequent file
// operation can continue a partially transferred sector. sdEnsureReady()
// will probe, discard this mount and retry normally.
bool MpcSdioCard::fail(uint8_t code) {
  if (!m_errorCode) m_errorCode = code;
  m_initDone = false;
  if (m_smMask) {
    stopMachines();
    pio_sm_set_pindirs_with_mask(kPio, m_sm0, 0, 0xFu << m_dat0Pin);
  }
  return false;
}

void MpcSdioCard::end() {
  if (m_initDone) syncDevice();
  pioEnd();
  if (m_highSpeedTicks) {
    for (uint i = 0; i < 4; ++i) {
      gpio_set_drive_strength(m_dat0Pin + i, GPIO_DRIVE_STRENGTH_4MA);
      gpio_set_slew_rate(m_dat0Pin + i, GPIO_SLEW_RATE_SLOW);
    }
    m_highSpeedTicks = 0;
  }
  m_initDone = false;
  m_curState = IDLE_STATE;
}

bool MpcSdioCard::begin(SdioConfig config) {
  end();
  m_errorCode = SD_CARD_ERROR_NONE;
  m_cardRsp = 0;
  m_clkPin = config.clkPin();
  m_cmdPin = config.cmdPin();
  m_dat0Pin = config.dat0Pin();
  const float div = config.clkDiv();
  // Always mount in Default Speed mode. Only setHighSpeed() can
  // accelerate the payload clocks after a successful CMD6 exchange.
  if (m_clkPin != SdPins::clock || m_cmdPin != SdPins::command ||
      m_dat0Pin != SdPins::data0 || !(div >= 1 && div <= 65535) ||
      clock_get_hz(clk_sys) > 100000000.0f * div)
    return fail(SD_CARD_ERROR_INVALID_CARD_CONFIG);
  if (!pioInit()) {
    pioEnd();
    return fail(SD_CARD_ERROR_ADD_PIO_PROGRAM);
  }
  if (!initializeCard(div)) {
    pioEnd();
    return false;
  }
  m_initDone = true;
  return true;
}

bool MpcSdioCard::initializeCard(float divider) {
  constexpr uint rate = 4000u * SD_MAX_INIT_RATE_KHZ;
  pioConfig((clock_get_hz(clk_sys) + rate - 1u) / rate);
  if (!cardCommand(CMD0_R0, 0)) return fail(SD_CARD_ERROR_CMD0);
  m_version2 = cardCommand(CMD8_R7, 0x1AA);
  if (m_errorCode || (m_version2 && m_cardRsp != 0x1AA))
    return fail(SD_CARD_ERROR_CMD8);

  IoTimeout timeout(SD_INIT_TIMEOUT);
  const uint32_t arg = m_version2 ? 0x40300000u : 0x00300000u;
  for (;;) {
    if (!cardAcmd(0, ACMD41_R3, arg)) return fail(SD_CARD_ERROR_ACMD41);
    if (m_cardRsp & 0x80000000u) break;
    if (timeout.timedOut()) return fail(SD_CARD_ERROR_ACMD41);
    busy_wait_us_32(1000);
  }
  m_ocr = m_cardRsp;
  m_highCapacity = (m_ocr & 0x40000000u) != 0;
  if (!cardCommand(CMD2_R2, 0)) return fail(SD_CARD_ERROR_CMD2);
  if (!cardCommand(CMD3_R6, 0)) return fail(SD_CARD_ERROR_CMD3);
  m_rca = m_cardRsp & 0xFFFF0000u;
  if (!cardCommand(CMD9_R2, m_rca, &m_csd)) return fail(SD_CARD_ERROR_CMD9);
  if (!cardCommand(CMD10_R2, m_rca, &m_cid)) return fail(SD_CARD_ERROR_CMD10);
  if (!cardCommand(CMD7_R1, m_rca)) return fail(SD_CARD_ERROR_CMD7);
  if (!cardAcmd(m_rca, ACMD6_R1, 2)) return fail(SD_CARD_ERROR_ACMD6);

  // Read both registers over the new four-bit bus and check their CRCs
  // before exposing any sectors to the volume code.
  pioConfig(divider);
  if (!cardAcmd(m_rca, ACMD51_R1, 0)) return fail(SD_CARD_ERROR_ACMD51);
  if (!readData(&m_scr, sizeof(m_scr))) return false;
  if (!cardAcmd(m_rca, ACMD13_R1, 0)) return fail(SD_CARD_ERROR_ACMD13);
  if (!readData(&m_sds, sizeof(m_sds))) return false;
  if (m_sds.busWidth() != 4) return fail(SD_CARD_ERROR_ACMD6);
  return true;
}

bool MpcSdioCard::cardAcmd(uint32_t rca, CmdRsp_t cmd, uint32_t arg) {
  return cardCommand(CMD55_R1, rca) && cardCommand(cmd, arg);
}

bool MpcSdioCard::cardCommand(CmdRsp_t cmd, uint32_t arg, void* rsp) {
  const uint nRsp = cmd.rsp == RSP_R0 ? 0 : cmd.rsp == RSP_R2 ? 17 : 6;
  const io_ro_8* rxFifo = reinterpret_cast<io_ro_8*>(&kPio->rxf[m_sm0]);
  io_wo_8* txFifo = reinterpret_cast<io_wo_8*>(&kPio->txf[m_sm0]);
  stopMachines();
  if (pio_sm_init(kPio, m_sm0, m_cmdRspOffset, &m_cmdConfig) != PICO_OK)
    return fail(SD_CARD_ERROR_ADD_PIO_PROGRAM);

  // Seven bytes including leading idle clocks. The PIO counters take
  // bit counts minus one, with Y=0 for commands without a response.
  pio_sm_exec(kPio, m_sm0, pio_encode_set(pio_pindirs, 1));
  *txFifo = 55;
  pio_sm_exec(kPio, m_sm0, pio_encode_out(pio_x, 8));
  *txFifo = nRsp ? 8 * nRsp - 1 : 0;
  pio_sm_exec(kPio, m_sm0, pio_encode_out(pio_y, 8));
  uint8_t buf[7] = {0xFF, uint8_t(cmd.idx | 0x40), uint8_t(arg >> 24),
                    uint8_t(arg >> 16), uint8_t(arg >> 8), uint8_t(arg), 0};
  buf[6] = CRC7(buf + 1, 5);
  IoTimeout timeout(SD_CMD_TIMEOUT);
  pio_sm_set_enabled(kPio, m_sm0, true);
  for (uint8_t b : buf) {
    while (pio_sm_is_tx_fifo_full(kPio, m_sm0)) {
      if (timeout.timedOut()) {
        stopMachines();
        return false;
      }
    }
    *txFifo = b;
  }

  uint8_t rtn[17];
  if (!nRsp) {
    const uint32_t stalled = 1u << (PIO_FDEBUG_TXSTALL_LSB + m_sm0);
    kPio->fdebug = stalled;
    while (!(kPio->fdebug & stalled)) {
      if (timeout.timedOut()) {
        stopMachines();
        return false;
      }
    }
  }
  for (uint i = 0; i < nRsp; ++i) {
    while (pio_sm_is_rx_fifo_empty(kPio, m_sm0)) {
      if (timeout.timedOut()) {
        stopMachines();
        return false;
      }
    }
    rtn[i] = *rxFifo;
  }
  stopMachines();
  if (!nRsp) return true;
  if (cmd.rsp == RSP_R3) {
    if (rtn[0] != 0x3F || rtn[5] != 0xFF) return false;
  } else {
    const uint skip = cmd.rsp == RSP_R2 ? 1 : 0;
    if (CRC7(rtn + skip, nRsp - 1 - skip) != rtn[nRsp - 1])
      return fail(SD_CARD_ERROR_READ_CRC);
  }
  if (nRsp == 17) {
    if (rsp) memcpy(rsp, rtn + 1, 16);
  } else {
    m_cardRsp = (uint32_t(rtn[1]) << 24) | (uint32_t(rtn[2]) << 16) |
                (uint32_t(rtn[3]) << 8) | rtn[4];
    if (cmd.rsp == RSP_R1) {
      constexpr uint32_t errors =
          CARD_STATUS_OUT_OF_RANGE | CARD_STATUS_ADDRESS_ERROR | CARD_STATUS_SECTOR_LEN_ERROR |
          CARD_STATUS_ERASE_SEQ_ERROR | CARD_STATUS_ERASE_PARAM | CARD_STATUS_WP_VIOLATION |
          CARD_STATUS_COM_CRC_ERROR | CARD_STATUS_ILLEGAL_COMMAND | CARD_STATUS_CARD_ECC_FAILED |
          CARD_STATUS_CC_ERROR | CARD_STATUS_ERROR | CARD_STATUS_AKE_SEQ_ERROR;
      if (m_cardRsp & errors) return false;
    }
  }
  return true;
}

// One TX byte in the clock SM grants eight SD clocks, exactly one RX word
// at four bits per clock. Keep at most one RX FIFO worth of credits in
// flight, so even a preempted caller cannot overrun the receiving SM.
bool __time_critical_func(MpcSdioCard::readData)(void* dst, size_t count,
                                                bool switchStatus) {
  if (!count || count > sizeof(m_bounce) || (count & 3u))
    return fail(SD_CARD_ERROR_READ_REG);
  if (!prepareData(false)) return false;
  io_wo_8* txFifo = reinterpret_cast<io_wo_8*>(&kPio->txf[m_sm1]);
  io_ro_32* rxFifo = &kPio->rxf[m_sm0];
  const uint words = count / 4;
  const uint total = words + 2;  // two words of interleaved CRC16
  uint issued = 0;
  while (issued < total && issued < DAT_FIFO_DEPTH) {
    *txFifo = 0xFF;
    ++issued;
  }
  IoTimeout timeout(SD_READ_TIMEOUT);
  uint64_t crc = 0, received = 0;
  pio_enable_sm_mask_in_sync(kPio, m_smMask);
  for (uint i = 0; i < total; ++i) {
    while (pio_sm_is_rx_fifo_empty(kPio, m_sm0)) {
      if (timeout.timedOut()) return fail(SD_CARD_ERROR_READ_TIMEOUT);
    }
    const uint32_t word = *rxFifo;
    if (issued < total) {
      *txFifo = 0xFF;
      ++issued;
    }
    if (i < words) {
      m_bounce[i] = __builtin_bswap32(word);
      crc = crc16(crc, word);
    } else {
      received = (received << 32) | word;
    }
  }
  if (switchStatus) {
    // The last word above ended on the last CRC nibble. Two more credits
    // clock the end bit and 15 idle clocks at the OLD rate. CMD6 requires
    // at least eight after the end bit before using the new bus timing.
    *txFifo = 0xFF;
    *txFifo = 0xFF;
    for (uint i = 0; i < 2; ++i) {
      while (pio_sm_is_rx_fifo_empty(kPio, m_sm0)) {
        if (timeout.timedOut()) return fail(SD_CARD_ERROR_READ_TIMEOUT);
      }
      const uint32_t tail = *rxFifo;
      if (i == 0 && (tail >> 28) != 0xF) return fail(SD_CARD_ERROR_CMD6);
    }
  }
  stopMachines();
  if (crc != received) return fail(SD_CARD_ERROR_READ_CRC);
  memcpy(dst, m_bounce, count);
  return true;
}

bool __time_critical_func(MpcSdioCard::writeData)(const uint8_t* src) {
  // The preceding write's response SM supplies clocks while DAT0 is busy.
  // Leave it running until the card is ready to accept another block.
  memcpy(m_bounce, src, sizeof(m_bounce));
  IoTimeout timeout(SD_WRITE_TIMEOUT);
  while (!gpio_get(m_dat0Pin)) {
    if (timeout.timedOut()) return fail(SD_CARD_ERROR_WRITE_TIMEOUT);
  }
  if (!prepareData(true)) return false;
  io_wo_32* txFifo = &kPio->txf[m_sm0];
  *txFifo = 1048;  // X = 8 start + 1024 payload + 16 CRC + 1 end - 1
  pio_sm_exec(kPio, m_sm0, pio_encode_out(pio_x, 32));
  pio_sm_exec(kPio, m_sm0, pio_encode_set(pio_pindirs, 0xF));
  *txFifo = 0xFFFFFFF0;
  pio_enable_sm_mask_in_sync(kPio, m_smMask);
  uint64_t crc = 0;
  for (uint32_t data : m_bounce) {
    while (pio_sm_is_tx_fifo_full(kPio, m_sm0)) {
      if (timeout.timedOut()) return fail(SD_CARD_ERROR_WRITE_FIFO);
    }
    const uint32_t word = __builtin_bswap32(data);
    *txFifo = word;
    crc = crc16(crc, word);
  }
  while (pio_sm_get_tx_fifo_level(kPio, m_sm0) > DAT_FIFO_DEPTH - 3) {
    if (timeout.timedOut()) return fail(SD_CARD_ERROR_WRITE_FIFO);
  }
  *txFifo = uint32_t(crc >> 32);
  *txFifo = uint32_t(crc);
  *txFifo = 0xFFFFFFFF;
  while (pio_sm_is_rx_fifo_empty(kPio, m_sm1)) {
    if (timeout.timedOut()) return fail(SD_CARD_ERROR_READ_FIFO);
  }
  if ((kPio->rxf[m_sm1] & 0x1F) != 0x05) return fail(SD_CARD_ERROR_WRITE_DATA);
  return true;
}

bool MpcSdioCard::readSector(Sector_t sector, uint8_t* dst) {
  return readSectors(sector, dst, 1);
}

bool MpcSdioCard::readSectors(Sector_t sector, uint8_t* dst, size_t count) {
  if (!m_initDone) return false;
  if (!count) return true;
  if (m_curState != READ_STATE || sector != m_curSector) {
    if (!syncDevice()) return false;
    if (!cardCommand(CMD18_R1, m_highCapacity ? sector : sector * 512u))
      return fail(SD_CARD_ERROR_CMD18);
    m_curState = READ_STATE;
    m_curSector = sector;
  }
  for (size_t i = 0; i < count; ++i) {
    if (!readData(dst + i * 512u, 512)) return false;
    ++m_curSector;
  }
  return true;
}

bool MpcSdioCard::writeSector(Sector_t sector, const uint8_t* src) {
  return writeSectors(sector, src, 1);
}

bool MpcSdioCard::writeSectors(Sector_t sector, const uint8_t* src, size_t count) {
  if (!m_initDone) return false;
  if (!count) return true;
  if (m_curState != WRITE_STATE || sector != m_curSector) {
    if (!syncDevice()) return false;
    if (!cardCommand(CMD25_R1, m_highCapacity ? sector : sector * 512u))
      return fail(SD_CARD_ERROR_CMD25);
    m_curState = WRITE_STATE;
    m_curSector = sector;
  }
  for (size_t i = 0; i < count; ++i) {
    if (!writeData(src + i * 512u)) return false;
    ++m_curSector;
  }
  return true;
}

bool MpcSdioCard::syncDevice() {
  if (!m_initDone) return false;
  if (m_curState == IDLE_STATE) return true;
  // Finish programming before stopping wr_resp or changing its code.
  IoTimeout timeout(SD_INIT_TIMEOUT);
  while (!gpio_get(m_dat0Pin)) {
    if (timeout.timedOut()) return fail(SD_CARD_ERROR_CMD12);
  }
  if (!cardCommand(CMD12_R1, 0)) return fail(SD_CARD_ERROR_CMD12);
  m_curState = IDLE_STATE;
  return waitReady(SD_INIT_TIMEOUT, SD_CARD_ERROR_STOP_TRAN);
}

bool MpcSdioCard::isBusy() {
  return m_initDone && !gpio_get(m_dat0Pin);
}

// A stop or erase may need additional clock cycles before DAT0 is released.
// Use CMD13 only after the transfer has ended, never over a write response.
bool MpcSdioCard::waitReady(uint32_t timeoutMs, uint8_t timeoutError) {
  IoTimeout timeout(timeoutMs);
  while (isBusy()) {
    if (timeout.timedOut()) return fail(timeoutError);
    if (!cardCommand(CMD13_R1, m_rca)) return fail(SD_CARD_ERROR_CMD13);
    if (m_cardRsp & CARD_STATUS_READY_FOR_DATA) break;
  }
  return true;
}

uint32_t MpcSdioCard::status() {
  if (!syncDevice()) return CARD_STATUS_ERROR;
  if (!cardCommand(CMD13_R1, m_rca)) {
    fail(SD_CARD_ERROR_CMD13);
    return CARD_STATUS_ERROR;
  }
  return m_cardRsp;
}

bool MpcSdioCard::erase(Sector_t first, Sector_t last) {
  if (!syncDevice()) return false;
  if (!m_csd.eraseSingleBlock()) {
    const uint32_t mask = m_csd.eraseSize() - 1;
    if ((first & mask) || ((last + 1) & mask))
      return fail(SD_CARD_ERROR_ERASE_SINGLE_SECTOR);
  }
  if (!m_highCapacity) {
    first <<= 9;
    last <<= 9;
  }
  if (!cardCommand(CMD32_R1, first)) return fail(SD_CARD_ERROR_CMD32);
  if (!cardCommand(CMD33_R1, last)) return fail(SD_CARD_ERROR_CMD33);
  if (!cardCommand(CMD38_R1, 0)) return fail(SD_CARD_ERROR_CMD38);
  return waitReady(SD_ERASE_TIMEOUT, SD_CARD_ERROR_ERASE_TIMEOUT);
}

bool MpcSdioCard::cardCMD6(uint32_t arg, uint8_t* statusData) {
  // Returning to Default Speed is done by remounting (CMD0). Do not
  // permit a raw mode change while the high-speed clocks are installed.
  if (!statusData || (m_highSpeedTicks && (arg & 0x80000000u))) return false;
  if (!syncDevice()) return false;
  if (!cardCommand(CMD6_R1, arg)) return fail(SD_CARD_ERROR_CMD6);
  return readData(statusData, 64, true);
}

bool MpcSdioCard::enterHighSpeed() {
  // SCR version >= 1.10 and CSD command class 10 (CCC bit 10, CSD bit 94).
  if (m_scr.sdSpecVer() < 110 || !(m_csd.csd[4] & 0x40u))
    return fail(SD_CARD_ERROR_CMD6);

  const uint low = pio_encode_out(pio_null, 1) | pio_encode_sideset_opt(1, 0);
  const uint high = pio_encode_nop() | pio_encode_sideset_opt(1, 1);
  if (rd_clk_program_instructions[rd_clk_wrap_target] != (low | pio_encode_delay(2)) ||
      rd_clk_program_instructions[rd_clk_wrap] != (high | pio_encode_delay(1)) ||
      wr_data_program_instructions[0] != (pio_encode_out(pio_pins, 4) |
          pio_encode_sideset_opt(1, 0) | pio_encode_delay(1)) ||
      wr_data_program_instructions[1] != (pio_encode_jmp_x_dec(0) |
          pio_encode_sideset_opt(1, 1) | pio_encode_delay(1)))
    return fail(SD_CARD_ERROR_INVALID_CARD_CONFIG);

  // SD Physical Layer, Switch Function status (MSB first). Select only
  // access mode group 1, function 1. The five other groups stay at 0xF.
  constexpr uint32_t checkSpeed = 0x00FFFFF1u, selectSpeed = 0x80FFFFF1u;
  uint8_t st[64];
  IoTimeout timeout(100);
  for (;;) {
    if (!cardCMD6(checkSpeed, st)) return false;
    if (!(st[13] & 2u) || st[17] > 1) return fail(SD_CARD_ERROR_CMD6);
    if (st[17] == 0 || !(st[29] & 2u)) break;  // v1 adds busy bits
    if (timeout.timedOut()) return fail(SD_CARD_ERROR_CMD6);
    busy_wait_us_32(1000);
  }
  if ((st[16] & 0xFu) != 1) return fail(SD_CARD_ERROR_CMD6);
  if (!cardCMD6(selectSpeed, st)) return false;
  if ((st[16] & 0xFu) != 1 || !(st[13] & 2u) || st[17] > 1 ||
      (st[17] == 1 && (st[29] & 2u)))
    return fail(SD_CARD_ERROR_CMD6);

  // Only shorten the low half of rd_clk from three cycles to two.
  // The instruction has no jump target. A remount reloads the original
  // program. Sample both CLK edges at full system speed in all presets.
  stopMachines();
  kPio->instr_mem[m_rdClkOffset + rd_clk_wrap_target] = low | pio_encode_delay(1);
  sm_config_set_clkdiv(&m_rdDataConfig, 1.0f);
  for (uint i = 0; i < 4; ++i) {
    gpio_set_drive_strength(m_dat0Pin + i, GPIO_DRIVE_STRENGTH_8MA);
    gpio_set_slew_rate(m_dat0Pin + i, GPIO_SLEW_RATE_FAST);
  }
  return true;
}

bool MpcSdioCard::setHighSpeed(unsigned minDivider, unsigned commandDivider) {
  if (!syncDevice()) return false;
  const uint32_t sysHz = clock_get_hz(clk_sys);
  if (!minDivider || minDivider > 65535u || commandDivider > 65535u ||
      commandDivider < (sysHz + 99999999u) / 100000000u)
    return fail(SD_CARD_ERROR_INVALID_CARD_CONFIG);
  if (!m_highSpeedTicks && !enterHighSpeed()) return false;

  // Round a complete period to whole system ticks. The quarter-step
  // PIO divider is exact, including on the 300 and 350 MHz profiles.
  constexpr uint32_t limitHz = 50000000u;
  const unsigned fastest = (sysHz + limitHz - 1u) / limitHz;
  const unsigned ticks = 4u * minDivider < fastest ? fastest : 4u * minDivider;
  stopMachines();
  const float divider = ticks * 0.25f;
  sm_config_set_clkdiv(&m_cmdConfig, commandDivider);
  sm_config_set_clkdiv(&m_rdClkConfig, divider);
  sm_config_set_clkdiv(&m_wrDataConfig, divider);
  sm_config_set_clkdiv(&m_wrRespConfig, divider);
  m_highSpeedTicks = ticks;
  return true;
}

uint8_t MpcSdioCard::type() const {
  if (!m_initDone) return 0;
  if (m_highCapacity) return SD_CARD_TYPE_SDHC;
  return m_version2 ? SD_CARD_TYPE_SD2 : SD_CARD_TYPE_SD1;
}

bool MpcSdioCard::readCID(cid_t* cid) {
  if (!m_initDone) return false;
  *cid = m_cid;
  return true;
}
bool MpcSdioCard::readCSD(csd_t* csd) {
  if (!m_initDone) return false;
  *csd = m_csd;
  return true;
}
bool MpcSdioCard::readOCR(uint32_t* ocr) {
  if (!m_initDone) return false;
  *ocr = m_ocr;
  return true;
}
bool MpcSdioCard::readSCR(scr_t* scr) {
  if (!m_initDone) return false;
  *scr = m_scr;
  return true;
}
bool MpcSdioCard::readSDS(sds_t* sds) {
  if (!m_initDone) return false;
  *sds = m_sds;
  return true;
}

#endif  // !MPC_SD_USE_SPI1

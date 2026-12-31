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
// Sketch-local adaptation of SdFat 2.3.1 PioSdioCard for the MPC-2350.
#pragma once

#include <hardware/pio.h>
#include <SdFat.h>

// One mounted card, serialized by SdBusGuard. The ordinary SdFat volumes
// can use this device directly without changing the installed card factory.
class MpcSdioCard final : public SdCardInterface {
 public:
  bool begin(SdioConfig config);
  void end() override;
  // Negotiate CMD6 once per mount, then change clocks with the bus idle.
  bool setHighSpeed(unsigned minDivider, unsigned commandDivider);
  // System clock ticks per payload clock, or zero in Default Speed mode.
  unsigned highSpeedTicks() const { return m_highSpeedTicks; }

  bool readSector(Sector_t sector, uint8_t* dst) override;
  bool readSectors(Sector_t sector, uint8_t* dst, size_t count) override;
  bool writeSector(Sector_t sector, const uint8_t* src) override;
  bool writeSectors(Sector_t sector, const uint8_t* src, size_t count) override;
  bool syncDevice() override;
  bool isBusy() override;
  bool erase(Sector_t first, Sector_t last) override;

  uint8_t errorCode() const override { return m_errorCode; }
  uint32_t errorData() const override { return m_cardRsp; }
  Sector_t sectorCount() override { return m_initDone ? m_csd.capacity() : 0; }
  uint8_t type() const override;
  uint32_t status() override;
  bool cardCMD6(uint32_t arg, uint8_t* status) override;
  bool readCID(cid_t* cid) override;
  bool readCSD(csd_t* csd) override;
  bool readOCR(uint32_t* ocr) override;
  bool readSCR(scr_t* scr) override;
  bool readSDS(sds_t* sds) override;

 private:
  bool pioInit();
  void pioEnd();
  void pioConfig(float divider);
  void stopMachines();
  bool prepareData(bool writing);
  void powerUpClockCycles();
  bool initializeCard(float divider);
  bool enterHighSpeed();
  bool waitReady(uint32_t timeoutMs, uint8_t timeoutError);
  bool cardCommand(CmdRsp_t cmd, uint32_t arg, void* rsp = nullptr);
  bool cardAcmd(uint32_t rca, CmdRsp_t cmd, uint32_t arg);
  bool readData(void* dst, size_t count, bool switchStatus = false);
  bool writeData(const uint8_t* src);
  bool fail(uint8_t code);

  enum State : uint8_t { IDLE_STATE, READ_STATE, WRITE_STATE };
  State m_curState = IDLE_STATE;
  Sector_t m_curSector = 0;
  uint8_t m_errorCode = SD_CARD_ERROR_NONE;
  uint32_t m_cardRsp = 0;
  bool m_highCapacity = false;
  bool m_initDone = false;
  bool m_version2 = false;
  unsigned m_highSpeedTicks = 0;
  uint32_t m_ocr = 0, m_rca = 0;
  cid_t m_cid{};
  csd_t m_csd{};
  scr_t m_scr{};
  sds_t m_sds{};

  uint m_clkPin = 0, m_cmdPin = 0, m_dat0Pin = 0;
  uint32_t m_smMask = 0, m_bypassAdded = 0;
  int m_sm0 = -1, m_sm1 = -1;
  int m_cmdRspOffset = -1, m_rdClkOffset = -1, m_wrDataOffset = -1;
  int m_sharedOffset = -1;
  bool m_writing = false;
  uint16_t m_readCode[4];
  pio_sm_config m_cmdConfig, m_rdClkConfig, m_rdDataConfig;
  pio_sm_config m_wrDataConfig, m_wrRespConfig;
  // The two directions never overlap. Keep unaligned I/O off the core stack.
  uint32_t m_bounce[128];
};

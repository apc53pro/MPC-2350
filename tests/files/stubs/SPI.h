// What SdFat's headers and SDmgr.cpp name of Arduino's SPI; the SPI card
// itself is not compiled.
#pragma once
#include <stddef.h>
#include <stdint.h>
class __FlashStringHelper;
#define MSBFIRST 1
#define SPI_MODE0 0
struct SPISettings { SPISettings(uint32_t = 0, int = 0, int = 0) {} };
struct SPIClass
{
  void setRX(int) {} void setTX(int) {} void setSCK(int) {} void begin() {} void end() {}
  void beginTransaction(SPISettings) {} void endTransaction() {}
  uint8_t transfer(uint8_t) { return 0; }
};
inline SPIClass SPI;

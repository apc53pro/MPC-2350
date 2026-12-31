#ifndef SDMGR_H
#define SDMGR_H

#include <stdint.h>

// Select the card transport here. 0 = four-bit SD on PIO0, 1 = SPI1 on
// the same connector. Power-cycle the card when returning from SPI to SD.
#ifndef MPC_SD_USE_SPI1
#define MPC_SD_USE_SPI1 0
#endif
#if MPC_SD_USE_SPI1 != 0 && MPC_SD_USE_SPI1 != 1
#error MPC_SD_USE_SPI1 must be 0 or 1
#endif

namespace SdPins {
constexpr uint8_t clock = 10;
constexpr uint8_t command = 11;  // SPI1 TX
constexpr uint8_t data0 = 12;    // SPI1 RX, DAT1..3 follow in order
constexpr uint8_t data3 = data0 + 3;  // software CS in SPI mode
static_assert(data3 < 32 && clock < 32 && command < 32 && clock != command &&
              (clock < data0 || clock > data3) && (command < data0 || command > data3),
              "SD pins must be distinct and in the PIO0 GPIO window");
constexpr bool reserved(uint8_t pin) {
  return pin == clock || pin == command || (pin >= data0 && pin <= data3);
}
}

// All three presets use CMD6 High Speed and four PIO cycles per data
// clock. At 375 MHz these give 46.875, 23.4375 and 11.71875 MHz.
// Default is reserved for recovery when CMD6 cannot be used.
enum class SdSpeed : uint8_t { High, Medium, Low, Default };
constexpr SdSpeed SD_START_SPEED = SdSpeed::High;
constexpr unsigned SD_MEDIUM_DIVISOR = 4;
constexpr unsigned SD_LOW_DIVISOR = 8;

// Keep the lock across the entire operation, including SDIO direction
// changes and any filesystem access from the other core.
void sdBusAcquire();
void sdBusRelease();

class SdBusGuard
{
public:
  SdBusGuard() { sdBusAcquire(); }
  ~SdBusGuard() { sdBusRelease(); }

  SdBusGuard(const SdBusGuard&) = delete;
  SdBusGuard& operator=(const SdBusGuard&) = delete;
};

int8_t sdEnsureReady();

#if defined(ARDUINO_ARCH_RP2040) && !MPC_SD_USE_SPI1
// A failed change can require a remount. Use from the idle terminal.
bool sdSetSpeed(SdSpeed speed);
SdSpeed sdCurrentSpeed();
unsigned sdCommandDivisor();
uint8_t sdSpeedError();
#endif

// Raised by every mount attempt. A file opened under an older number must not
// be used: the card may be another one.
uint32_t sd_mount_generation();

#endif 

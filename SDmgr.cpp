#include <SdFat.h>
#include <SPI.h>
#include <pico/mutex.h>
#include "SDmgr.h"
#include "screenshot.h"
#include "globals.h"
#if defined(ARDUINO_ARCH_RP2040) && !MPC_SD_USE_SPI1
#include <hardware/clocks.h>
#endif

bool sdInitialized = false;

alignas(4) static uint8_t sdProbeBuffer[512];
static uint32_t sdMountGeneration = 0;
#if defined(ARDUINO_ARCH_RP2040) && !MPC_SD_USE_SPI1
static unsigned sdDivisor = SD_MEDIUM_DIVISOR;
static SdSpeed sdMode = SD_START_SPEED;
static uint8_t sdLastSpeedError = SD_CARD_ERROR_NONE;

static unsigned sdSafeCommandDivisor(unsigned requested)
{
  // Keep command clocks at or below 25 MHz, including the 408 MHz profile.
  const unsigned minimum = (clock_get_hz(clk_sys) + 99999999u) / 100000000u;
  return requested < minimum ? minimum : requested;
}
#endif
auto_init_recursive_mutex(g_sdBusMutex);

void sdBusAcquire()
{
  recursive_mutex_enter_blocking(&g_sdBusMutex);
}

void sdBusRelease()
{
  recursive_mutex_exit(&g_sdBusMutex);
}

static bool sdProbeMounted()
{
  if(sdInitialized == false || SD.card() == nullptr)
  {
    return false;
  }

  if(SD.card()->readSector(0, sdProbeBuffer) == false)
  {
    return false;
  }

  FirmwareFile root = SD.open("/", FIRMWARE_FILE_READ);

  if(root == false)
  {
    return false;
  }

  root.close();
  return true;
}

uint32_t sd_mount_generation()
{
  return sdMountGeneration;
}

static int8_t sdBeginFresh(unsigned divisor)
{
  ++sdMountGeneration;
  SD.end();
  sdInitialized = false;

#if !defined(ARDUINO_ARCH_RP2040)
  // The host filesystem tests supply an in-memory card with an SPI config.
  sdInitialized = SD.begin(SdSpiConfig(SdPins::data3, DEDICATED_SPI, SD_SPI_TARGET_HZ));
#elif MPC_SD_USE_SPI1
  // SdFat starts the selected port and drives DAT3 as a regular GPIO.
  // GPIO15 is not a hardware CS pin. Keep the two unused data lines high.
  pinMode(SdPins::data0 + 1, INPUT_PULLUP);
  pinMode(SdPins::data0 + 2, INPUT_PULLUP);
  sdInitialized = SPI1.setRX(SdPins::data0) && SPI1.setTX(SdPins::command) &&
                  SPI1.setSCK(SdPins::clock) &&
                  SD.begin(SdSpiConfig(SdPins::data3, DEDICATED_SPI, SD_SPI_TARGET_HZ, &SPI1));
#else
  divisor = sdSafeCommandDivisor(divisor);
  sdInitialized = SD.begin(SdioConfig(SdPins::clock, SdPins::command,
                                      SdPins::data0, divisor));
  sdDivisor = divisor;
#endif

  if(sdInitialized == false || sdProbeMounted() == false)
  {
    SD.end();
    sdInitialized = false;
    return -1;
  }

  return 1;
}

static int8_t sdMountDefault(unsigned divisor)
{
  SD.end();
  sdInitialized = false;
  delay(50);

  for(uint8_t attempt = 0; attempt < 2; attempt++)
  {
    // A failed first mount gets one retry at the original SDIO rate.
    // The SPI transport ignores the PIO divisor on both attempts.
    if(sdBeginFresh(attempt == 0 ? divisor : SD_LOW_DIVISOR) == 1)
    {
      return 1;
    }

    delay(100);
  }

  return -1;
}

#if defined(ARDUINO_ARCH_RP2040) && !MPC_SD_USE_SPI1
SdSpeed sdCurrentSpeed()
{
  SdBusGuard guard;
  return sdMode;
}

unsigned sdCommandDivisor()
{
  SdBusGuard guard;
  return sdDivisor;
}

uint8_t sdSpeedError()
{
  SdBusGuard guard;
  return sdLastSpeedError;
}

// The caller holds the bus lock. Keep a healthy card in CMD6 High Speed
// across preset changes. A cold mount must start with Default Speed timings.
static bool sdConfigure(SdSpeed speed, bool remount)
{
  const bool slow = speed == SdSpeed::Low || speed == SdSpeed::Default;
  if (remount)
  {
    if (sdMountDefault(slow ? SD_LOW_DIVISOR : SD_MEDIUM_DIVISOR) != 1) return false;
    if (speed == SdSpeed::Default)
    {
      sdMode = speed;
      return true;
    }
    // If /4 failed during initialization, use the low preset for data too.
    if (sdDivisor == SD_LOW_DIVISOR) speed = SdSpeed::Low;
  }

  const unsigned minDivider = speed == SdSpeed::High ? 1u :
                              speed == SdSpeed::Medium ? SD_MEDIUM_DIVISOR : SD_LOW_DIVISOR;
  const unsigned cmdDivider = sdSafeCommandDivisor(speed == SdSpeed::Low
                                                  ? SD_LOW_DIVISOR : SD_MEDIUM_DIVISOR);
  if (SD.card()->setHighSpeed(minDivider, cmdDivider))
  {
    sdMode = speed;
    sdDivisor = cmdDivider;
    return true;
  }

  // CMD6 may have taken effect even if its reply failed CRC. Reset with
  // CMD0, and label this recovery mount separately from all three presets.
  sdLastSpeedError = SD.cardErrorCode();
  sdMode = SdSpeed::Default;
  return sdMountDefault(cmdDivider) == 1;
}

bool sdSetSpeed(SdSpeed speed)
{
  SdBusGuard guard;
  if (screenshot_busy() || speed == SdSpeed::Default) return false;
  sdLastSpeedError = SD_CARD_ERROR_NONE;
  const bool remount = !sdInitialized || !SD.card() || SD.cardErrorCode();
  return sdConfigure(speed, remount) && sdMode == speed;
}

static SdSpeed sdSlowerSpeed(SdSpeed speed)
{
  if (speed == SdSpeed::High) return SdSpeed::Medium;
  if (speed == SdSpeed::Medium) return SdSpeed::Low;
  return SdSpeed::Default;
}
#endif

int8_t sdEnsureReady()
{
  SdBusGuard busGuard;
  // Never invalidate the screenshot's open writer by probing/remounting.
  if (screenshot_busy()) return -1;
  if (sdProbeMounted()) return 1;

#if defined(ARDUINO_ARCH_RP2040) && !MPC_SD_USE_SPI1
  // Step down on the next mount after an I/O failure. Never replay writes.
  SdSpeed speed = sdMode;
  if (sdInitialized && SD.cardErrorCode())
  {
    sdLastSpeedError = SD.cardErrorCode();
    speed = sdSlowerSpeed(speed);
  }
  for (;;)
  {
    if (!sdConfigure(speed, true)) return -1;
    // The volume probe ran before CMD6. Check one sector at the new clock
    // before allowing the first file write. Default was already probed.
    if (sdMode == SdSpeed::Default ||
        (SD.card()->readSector(0, sdProbeBuffer) && SD.card()->syncDevice())) return 1;
    sdLastSpeedError = SD.cardErrorCode();
    speed = sdSlowerSpeed(sdMode);
  }
#else
  return sdMountDefault(SD_LOW_DIVISOR);
#endif
}

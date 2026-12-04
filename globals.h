#ifndef GLOBALS_H
#define GLOBALS_H

#include <SdFat.h>
#include "pico/platform.h"
#include "Arduino.h"
#include "SDmgr.h"

#if SDFAT_FILE_TYPE == 1
using FirmwareVolume = FatVolume;
#elif SDFAT_FILE_TYPE == 2
using FirmwareVolume = ExFatVolume;
#else
using FirmwareVolume = FsVolume;
#endif

// SdFat's own SdFat class with only the SPI card. The stock class also holds an
// RP2040 PIO SDIO card, whose driver costs about 2.3 KB of internal SRAM here
// even though the SD card is wired for SPI.
class FirmwareSd : public FirmwareVolume
{
public:
  bool begin(SdSpiConfig config)
  {
    card_.begin(config);
    started_ = true;
    return !card_.errorCode() &&
           (FirmwareVolume::begin(&card_) || FirmwareVolume::begin(&card_, true, 0));
  }

  // Null until the first begin(), as in SdFat.
  SdSpiCard *card() { return started_ ? &card_ : nullptr; }

  void end()
  {
    FirmwareVolume::end();
    if(started_) card_.end();
  }

  uint32_t freeClusterCount()
  {
    const bool switch_spi = started_ && card_.hasDedicatedSpi() && !card_.isDedicatedSpi();
    if(switch_spi && !card_.setDedicatedSpi(true)) return 0;
    const uint32_t count = FirmwareVolume::freeClusterCount();
    if(switch_spi && !card_.setDedicatedSpi(false)) return 0;
    return count;
  }

private:
  SdSpiCard card_;
  bool started_ = false;
};

extern FirmwareSd SD;

#if SDFAT_FILE_TYPE == 1
using FirmwareFile = File32;
#elif SDFAT_FILE_TYPE == 2
using FirmwareFile = ExFile;
#else
using FirmwareFile = FsFile;
#endif

static constexpr oflag_t FIRMWARE_FILE_READ = O_RDONLY;

static inline String firmwareFileName(FirmwareFile& file)
{
  SdBusGuard sdBusGuard;
  char name[256] = {0};
  file.getName(name, sizeof(name));
  return String(name);
}

static inline uint64_t firmwareSdCardSizeBytes()
{
  SdBusGuard sdBusGuard;
  return SD.card() ? ((uint64_t)SD.card()->sectorCount() * 512ULL) : 0ULL;
}

static inline uint64_t firmwareSdVolumeTotalBytes()
{
  SdBusGuard sdBusGuard;
  return (uint64_t)SD.clusterCount() * (uint64_t)SD.bytesPerCluster();
}

static inline uint64_t firmwareSdVolumeUsedBytes()
{
  SdBusGuard sdBusGuard;
  uint32_t cluster_count = SD.clusterCount();
  uint32_t free_cluster_count = SD.freeClusterCount();

  if(free_cluster_count > cluster_count)
  {
    return 0;
  }

  return (uint64_t)(cluster_count - free_cluster_count) * (uint64_t)SD.bytesPerCluster();
}

extern int leftBorder; //terminal left border
extern int rightBorder; //terminal right border

// This board/card path becomes unreliable above 15 MHz: 18.5 MHz can mount
// but later produces read failures, and higher clocks may not initialize.
#define SD_SPI_TARGET_HZ 15000000UL
extern bool sdInitialized;

PSRAM extern char gridBuffer_char[40][60];

extern int char_grid_buffer_V_draw_offset;

struct line_pointer
{
  bool drawn = false;
  String line_pointer_str = ">:";
};

struct cursor
{
  int locationX = 2;
  int locationY = 0;

  bool showing = true;
  int blink_time_ms = 500;
  uint32_t ms = 0;
  char symbol = '_';
};

struct terminal_aspects
{
  struct cursor cur;
  struct line_pointer LP;

};

extern struct terminal_aspects terminal_aspects;

extern String line;

#endif

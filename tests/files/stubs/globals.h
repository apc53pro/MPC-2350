// Host stand-in for the firmware's globals.h: the real SdFat file system code
// on a card kept in memory.
#pragma once
#include <SdFat.h>
#include "SDmgr.h"

#define PSRAM
#define SD_SPI_TARGET_HZ 15000000UL
using FirmwareFile = FsFile;
static constexpr oflag_t FIRMWARE_FILE_READ = O_RDONLY;

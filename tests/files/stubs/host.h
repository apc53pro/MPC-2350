// Included before every source.
#pragma once
#include <array>
#include <limits.h>
#include <new>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <string.h>
#include <strings.h>
#include <unordered_map>
#include <vector>
#include <fcntl.h>
#include <SPI.h>
#define O_NONBLOCK 0x100000 // missing in mingw
inline uint32_t millis() { static uint32_t now; return ++now; }
// Gives SdFat the separate table and bitmap caches it has on the board.
#define __arm__ 1

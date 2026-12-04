#ifndef SDMGR_H
#define SDMGR_H

#include <stdint.h>

// SdFat and Arduino SPI are not safe to enter concurrently from both RP2350
// cores.  Filesystem users take this recursive lock for the complete lifetime
// of each operation.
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

#endif 

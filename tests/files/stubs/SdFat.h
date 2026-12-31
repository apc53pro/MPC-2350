#pragma once
#include <SPI.h>
#include <FsLib/FsLib.h>
#include <array>
#include <string.h>
#include <unordered_map>

// A sparse memory card. Like a real one, it answers only after begin(), and
// forgets that when it is pulled out.
struct MemoryCard : FsBlockDeviceInterface
{
  explicit MemoryCard(uint32_t sectors) : sectors_(sectors) {}
  std::unordered_map<uint32_t, std::array<uint8_t, 512>> data;
  bool awake = false;
  uint32_t reads = 0, writes = 0;

  bool isBusy() override { return false; }
  bool readSector(Sector_t s, uint8_t *to) override { return readSectors(s, to, 1); }
  bool readSectors(Sector_t s, uint8_t *to, size_t n) override
  {
    if (!awake || s + n > sectors_) return false;
    for (size_t i = 0; i < n; ++i, ++reads)
    {
      auto it = data.find(s + i);
      if (it == data.end()) memset(to + i * 512, 0, 512);
      else memcpy(to + i * 512, it->second.data(), 512);
    }
    return true;
  }
  Sector_t sectorCount() override { return sectors_; }
  bool syncDevice() override { return awake; }
  bool writeSector(Sector_t s, const uint8_t *from) override { return writeSectors(s, from, 1); }
  bool writeSectors(Sector_t s, const uint8_t *from, size_t n) override
  {
    if (!awake || s + n > sectors_) return false;
    for (size_t i = 0; i < n; ++i, ++writes) memcpy(data[s + i].data(), from + i * 512, 512);
    return true;
  }
private:
  uint32_t sectors_;
};

extern MemoryCard *inserted; // null: no card in the slot


class FirmwareSd : public FsVolume
{
public:
  bool begin(SdSpiConfig)
  {
    if (!inserted) return false;
    inserted->awake = true;
    card_ = inserted;
    return FsVolume::begin(card_) || FsVolume::begin(card_, true, 0);
  }
  MemoryCard *card() { return card_; }
  void end() { FsVolume::end(); }
private:
  MemoryCard *card_ = nullptr;
};
extern FirmwareSd SD;
inline void delay(int) {}

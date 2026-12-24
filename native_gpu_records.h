#ifndef NATIVE_GPU_RECORDS_H
#define NATIVE_GPU_RECORDS_H

#include <stdint.h>
#include <string.h>

inline void native_gpu_put_word(uint8_t *out, unsigned index, uint32_t value)
{
  for (unsigned i = 0; i < 4; ++i) out[index * 4 + i] = (uint8_t)(value >> (8 * i));
}

inline bool native_gpu_heap_range(uint32_t address, uint64_t bytes)
{
  return (address & 3u) == 0 && address >= 0x280000u && address < 0x800000u &&
         bytes != 0 && bytes <= 0x800000u - address;
}

inline bool native_gpu_encode_tile(uint8_t *out, uint32_t list, uint32_t count)
{
  if (count > 1048576u || (!count ? list != 0 : !native_gpu_heap_range(list, count * 4u)))
    return false;
  native_gpu_put_word(out, 0, list);
  native_gpu_put_word(out, 1, count);
  return true;
}

inline bool native_gpu_encode_pass(uint8_t *out, uint32_t target, uint32_t flags,
                                  uint32_t color, uint32_t depth, uint32_t table)
{
  if (target > 1 || flags > 7 || color > 0xffffu || depth > 0xffffffu ||
      !native_gpu_heap_range(table, 2400)) return false;
  const uint32_t words[] = {0x3153504eu, target, flags, color, depth, table, 300, 0};
  for (unsigned i = 0; i < 8; ++i) native_gpu_put_word(out, i, words[i]);
  return true;
}

#endif

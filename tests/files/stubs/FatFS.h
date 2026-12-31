// The flash drive is not under test: it is never ready, so this only compiles.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string>
struct String { const char *c_str() const { return ""; } };
struct File
{
  explicit operator bool() const { return false; }
  void close() {}
  size_t size() { return 0; }
  bool seek(uint32_t) { return false; }
  int read(uint8_t *, size_t) { return -1; }
  size_t write(const uint8_t *, size_t) { return 0; }
};
struct FSStat { bool isDir; };
struct Dir { bool next() { return false; } String fileName() { return {}; } bool isDirectory() { return false; } };
struct
{
  bool exists(const char *) { return false; }
  File open(const char *, const char *) { return {}; }
  bool remove(const char *) { return false; }
  bool rename(const char *, const char *) { return false; }
  bool mkdir(const char *) { return false; }
  bool rmdir(const char *) { return false; }
  bool stat(const char *, FSStat *) { return false; }
  Dir openDir(const char *) { return {}; }
} inline FatFS;

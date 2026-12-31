// Open SD files (OPEN_FILE_DESIGN.md): the firmware's file_io_handles.cpp,
// file_io_runtime.cpp and SDmgr.cpp with the real SdFat, on memory cards.
#include "file_io_handles.h"
#include "file_io_runtime.h"
#include "globals.h"
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <vector>

MemoryCard *inserted = nullptr;
FirmwareSd SD;

static int checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
#define EQ(a, b) do { ++checks; const long long va = (a), vb = (b); if (va != vb) { \
  printf("FAIL line %d: %s is %lld, not %lld\n", __LINE__, #a, va, vb); exit(1); } } while (0)

enum { R = FILE_IO_OPEN_READ, W = FILE_IO_OPEN_WRITE, C = FILE_IO_OPEN_CREATE, E = FILE_IO_OPEN_EMPTY,
       NEW = R | W | C | E };
constexpr uint32_t A = 10, B = 11;
constexpr uint32_t MB = 1024u * 1024u;

static void format(MemoryCard &card, bool exfat)
{
  uint8_t sector[512];
  card.awake = true;
  if (exfat) { ExFatFormatter f; CHECK(f.format(&card, sector)); }
  else { FatFormatter f; CHECK(f.format(&card, sector)); }
  card.awake = false;
}

static void insert(MemoryCard *card)
{
  if (inserted) inserted->awake = false;
  inserted = card;
}

static std::vector<uint8_t> pattern(uint32_t bytes, uint32_t seed)
{
  std::vector<uint8_t> v(bytes);
  for (uint32_t i = 0; i < bytes; ++i) { seed = seed * 1664525u + 1013904223u; v[i] = seed >> 24; }
  return v;
}

static uint32_t path_size(const char *path)
{
  uint32_t size = 0;
  EQ(file_io_size(FILE_IO_SD, path, size), 0);
  return size;
}

static void check_contents(const char *path, const std::vector<uint8_t> &want)
{
  EQ(path_size(path), want.size());
  std::vector<uint8_t> got(want.size());
  EQ(file_io_read_at(FILE_IO_SD, path, 0, got.data(), got.size()), got.size());
  CHECK(got == want);
}

static void read_write()
{
  // Random writes and reads through a handle, against a copy in memory.
  std::vector<uint8_t> want;
  const int32_t h = file_io_open(A, "/random.bin", NEW, 0);
  CHECK(h > 0);
  srand(1);
  for (int i = 0; i < 3000; ++i)
  {
    const uint32_t at = want.empty() ? 0 : (i % 4 ? rand() * 32768u + rand() : 0u) % (want.size() + 1);
    const uint32_t bytes = 1 + rand() % (i % 7 ? 700 : 40000);
    if (i % 2 == 0)
    {
      const auto data = pattern(bytes, i);
      EQ(file_io_write(A, h, data.data(), at, bytes), bytes);
      if (want.size() < at + bytes) want.resize(at + bytes);
      memcpy(want.data() + at, data.data(), bytes);
    }
    else
    {
      std::vector<uint8_t> got(bytes);
      const uint32_t left = want.size() - at, n = bytes < left ? bytes : left;
      EQ(file_io_read(A, h, got.data(), at, bytes), n);
      CHECK(memcmp(got.data(), want.data() + at, n) == 0);
    }
  }
  uint8_t byte = 0;
  EQ(file_io_read(A, h, &byte, want.size(), 1), 0);
  EQ(file_io_read(A, h, &byte, want.size() + 1, 1), FILE_IO_ERR_SEEK);
  EQ(file_io_write(A, h, &byte, want.size() + 1, 1), FILE_IO_ERR_SEEK);
  EQ(file_io_sync(A, h), 0);
  check_contents("/random.bin", want);
  EQ(file_io_close(A, h), 0);
  check_contents("/random.bin", want);

  // Read-only, and opening again for writing keeps the contents.
  int32_t r = file_io_open(A, "random.bin", R, 0);
  CHECK(r > 0);
  EQ(file_io_write(A, r, &byte, 0, 1), FILE_IO_ERR_ARGUMENTS);
  EQ(file_io_close(A, r), 0);
  r = file_io_open(A, "/random.bin", R | W, 0);
  want[5] ^= 0xff;
  EQ(file_io_write(A, r, &want[5], 5, 1), 1);
  EQ(file_io_close(A, r), 0);
  check_contents("/random.bin", want);
  r = file_io_open(A, "/random.bin", NEW, 0);
  EQ(file_io_close(A, r), 0);
  EQ(path_size("/random.bin"), 0);

  EQ(file_io_open(A, "/missing", R, 0), FILE_IO_ERR_NOT_FOUND);
  EQ(file_io_open(A, "/missing", R | W, 0), FILE_IO_ERR_NOT_FOUND);
  EQ(file_io_open(A, "/missing", 0, 0), FILE_IO_ERR_ARGUMENTS);
  EQ(file_io_open(A, "/missing", R | C, 0), FILE_IO_ERR_ARGUMENTS);
  EQ(file_io_open(A, "/missing", R | W | C, 4096), FILE_IO_ERR_ARGUMENTS);
  EQ(file_io_open(A, "/missing", R | 16, 0), FILE_IO_ERR_ARGUMENTS);
  CHECK(!file_io_exists(FILE_IO_SD, "/missing"));
  CHECK(file_io_mkdir(FILE_IO_SD, "/folder"));
  EQ(file_io_open(A, "/folder", R, 0), FILE_IO_ERR_OPEN);
  CHECK(file_io_rmdir(FILE_IO_SD, "/folder"));
}

static void owners()
{
  int32_t h[8];
  uint8_t byte = 1;
  char path[32];
  for (int i = 0; i < 8; ++i)
  {
    snprintf(path, sizeof(path), "/own%d", i);
    h[i] = file_io_open(i < 4 ? A : B, path, NEW, 0);
    CHECK(h[i] > 0);
    EQ(file_io_write(i < 4 ? A : B, h[i], &byte, 0, 1), 1);
    if (i == 3) EQ(file_io_open(A, "/fifth", NEW, 0), FILE_IO_ERR_OPEN);
  }
  EQ(file_io_open(12, "/ninth", NEW, 0), FILE_IO_ERR_OPEN);
  CHECK(!file_io_exists(FILE_IO_SD, "/fifth") && !file_io_exists(FILE_IO_SD, "/ninth"));
  EQ(file_io_read(B, h[0], &byte, 0, 1), FILE_IO_ERR_ARGUMENTS);
  EQ(file_io_write(B, h[0], &byte, 0, 1), FILE_IO_ERR_ARGUMENTS);
  EQ(file_io_sync(B, h[0]), FILE_IO_ERR_ARGUMENTS);
  EQ(file_io_close(B, h[0]), FILE_IO_ERR_ARGUMENTS);
  EQ(file_io_close(A, h[0]), 0);
  EQ(file_io_close(A, h[0]), FILE_IO_ERR_ARGUMENTS);
  const int32_t again = file_io_open(A, "/own0", R, 0);
  CHECK(again > 0 && again != h[0] && (again & 7) == (h[0] & 7));
  EQ(file_io_read(A, h[0], &byte, 0, 1), FILE_IO_ERR_ARGUMENTS);
  EQ(file_io_read(A, 0, &byte, 0, 1), FILE_IO_ERR_ARGUMENTS);
  EQ(file_io_read(A, -4, &byte, 0, 1), FILE_IO_ERR_ARGUMENTS);

  file_io_close_all(A);
  EQ(file_io_read(A, again, &byte, 0, 1), FILE_IO_ERR_ARGUMENTS);
  EQ(file_io_read(B, h[5], &byte, 0, 1), 1);
  EQ(path_size("/own3"), 1); // closed, not dropped
  file_io_close_all(B);
  for (int i = 0; i < 8; ++i)
  {
    snprintf(path, sizeof(path), "/own%d", i);
    CHECK(file_io_remove(FILE_IO_SD, path));
  }
}

static void sharing()
{
  uint8_t byte = 7;
  CHECK(file_io_mkdir(FILE_IO_SD, "/Some Folder"));
  // `data` 0: the file is empty while it is open. 1: it got its data through the handle.
  for (int data = 0; data < 2; ++data)
  {
    const int32_t w = file_io_open(A, "/Some Folder/A long file name.txt", NEW, 0);
    CHECK(w > 0);
    if (data) EQ(file_io_write(A, w, &byte, 0, 1), 1);
    for (const char *name : {"/Some Folder/A long file name.txt", "/SOME folder//a LONG file NAME.TXT",
                             "/Some Folder/A long file name.txt.", "./Some Folder/A long file name.txt"})
    {
      EQ(file_io_open(B, name, R, 0), FILE_IO_ERR_OPEN);
      EQ(file_io_open(A, name, NEW, 0), FILE_IO_ERR_OPEN);
      CHECK(!file_io_remove(FILE_IO_SD, name));
      CHECK(!file_io_create(FILE_IO_SD, name));
      CHECK(!file_io_rename(FILE_IO_SD, name, "/other"));
      EQ(file_io_write_at(FILE_IO_SD, name, 0, &byte, 1), FILE_IO_ERR_OPEN);
    }
    CHECK(!file_io_rmdir(FILE_IO_SD, "/Some Folder"));
    // Other files are not affected, also empty ones.
    CHECK(file_io_create(FILE_IO_SD, "/free"));
    CHECK(file_io_remove(FILE_IO_SD, "/free"));
    // Renaming the folder above moves nothing the open file uses.
    CHECK(file_io_rename(FILE_IO_SD, "/Some Folder", "/Moved"));
    EQ(file_io_write(A, w, &byte, 0, 1), 1);
    EQ(file_io_close(A, w), 0);
    EQ(path_size("/Moved/A long file name.txt"), 1);
    CHECK(file_io_rename(FILE_IO_SD, "/Moved", "/Some Folder"));
  }
  const char *file = "/Some Folder/A long file name.txt";
  const int32_t r1 = file_io_open(A, file, R, 0), r2 = file_io_open(B, file, R, 0);
  CHECK(r1 > 0 && r2 > 0);
  EQ(file_io_open(B, file, R | W, 0), FILE_IO_ERR_OPEN);
  CHECK(!file_io_remove(FILE_IO_SD, file));
  EQ(file_io_read_at(FILE_IO_SD, file, 0, &byte, 1), 1);
  EQ(file_io_close(A, r1), 0);
  CHECK(!file_io_remove(FILE_IO_SD, file));
  EQ(file_io_close(B, r2), 0);
  CHECK(file_io_remove(FILE_IO_SD, file));
  CHECK(file_io_rmdir(FILE_IO_SD, "/Some Folder"));
}

static void big(MemoryCard &card, bool exfat)
{
  // 128 MB in one piece.
  std::vector<uint8_t> page = pattern(4096, 5), got(4096);
  int32_t h = file_io_open(A, "/swap", NEW, 128 * MB);
  CHECK(h > 0);
  EQ(path_size("/swap"), 128 * MB);
  if (exfat)
  {
    // exFAT fills the gap with zeros up to the first write, so write in order.
    std::vector<uint8_t> chunk(MB);
    for (uint32_t at = 0; at < 101 * MB; at += MB) EQ(file_io_write(A, h, chunk.data(), at, MB), MB);
  }
  EQ(file_io_write(A, h, page.data(), 100 * MB, 4096), 4096);
  for (int again = 0; again < 2; ++again)
  {
    EQ(file_io_read(A, h, got.data(), 0, 4096), 4096);
    const uint32_t before = card.reads;
    EQ(file_io_read(A, h, got.data(), 100 * MB, 4096), 4096);
    EQ(card.reads - before, 8); // the data and nothing else
    CHECK(got == page);
    EQ(file_io_sync(A, h), 0); // a path call sees the card's own size of the file
    const uint32_t path_before = card.reads;
    EQ(file_io_read_at(FILE_IO_SD, "/swap", 100 * MB, got.data(), 4096), 4096);
    if (!again) printf("  4 KB at 100 MB: 8 sectors through a handle, %u through a path\n",
                       (unsigned)(card.reads - path_before));
    CHECK(got == page);
    // The second time: closed and opened again.
    EQ(file_io_close(A, h), 0);
    h = file_io_open(A, "/swap", R | W, 0);
    CHECK(h > 0);
  }
  EQ(file_io_open(A, "/huge", NEW, 3000u * MB), FILE_IO_ERR_SPACE);
  EQ(path_size("/huge"), 0);
  CHECK(file_io_remove(FILE_IO_SD, "/huge"));
  EQ(file_io_close(A, h), 0);
  CHECK(file_io_remove(FILE_IO_SD, "/swap"));

  // Two files that grow in turns end up in pieces and still read back.
  const int32_t a = file_io_open(A, "/piecesA", NEW, 0), b = file_io_open(A, "/piecesB", NEW, 0);
  std::vector<uint8_t> want_a, want_b;
  for (int i = 0; i < 40; ++i)
  {
    const auto x = pattern(40000, i), y = pattern(40000, i + 100);
    EQ(file_io_write(A, a, x.data(), want_a.size(), 40000), 40000);
    EQ(file_io_write(A, b, y.data(), want_b.size(), 40000), 40000);
    want_a.insert(want_a.end(), x.begin(), x.end());
    want_b.insert(want_b.end(), y.begin(), y.end());
  }
  EQ(file_io_close(A, a), 0);
  EQ(file_io_close(A, b), 0);
  check_contents("/piecesA", want_a);
  h = file_io_open(A, "/piecesB", R, 0);
  std::vector<uint8_t> all(want_b.size());
  EQ(file_io_read(A, h, all.data(), 0, all.size()), all.size());
  CHECK(all == want_b);
  EQ(file_io_close(A, h), 0);
  CHECK(file_io_remove(FILE_IO_SD, "/piecesA") && file_io_remove(FILE_IO_SD, "/piecesB"));
}

static void card_change(MemoryCard &card, MemoryCard &other)
{
  const auto data = pattern(6000, 9);
  std::vector<uint8_t> got(6000);
  const int32_t h = file_io_open(A, "/kept", NEW, 0), g = file_io_open(A, "/grew", NEW, 0);
  EQ(file_io_write(A, h, data.data(), 0, 6000), 6000);
  EQ(file_io_sync(A, h), 0);
  EQ(file_io_write(A, h, data.data(), 6000, 5000), 5000); // not synced
  // Pulled out, and another card put in: nothing answers until a remount.
  insert(&other);
  EQ(file_io_read(A, h, got.data(), 0, 6000), FILE_IO_ERR_IO);
  EQ(file_io_write(A, h, data.data(), 0, 6000), FILE_IO_ERR_IO);
  CHECK(!file_io_exists(FILE_IO_SD, "/kept")); // remounts
  const auto untouched = other.data;
  EQ(file_io_read(A, h, got.data(), 0, 6000), FILE_IO_ERR_STORAGE);
  EQ(file_io_write(A, h, data.data(), 0, 6000), FILE_IO_ERR_STORAGE);
  EQ(file_io_sync(A, h), FILE_IO_ERR_STORAGE);
  EQ(file_io_close(A, h), FILE_IO_ERR_STORAGE);
  EQ(file_io_close(A, h), FILE_IO_ERR_ARGUMENTS);
  file_io_close_all(A);
  EQ(file_io_close(A, g), FILE_IO_ERR_ARGUMENTS);
  CHECK(other.data == untouched);
  // The first card again: synced data is there.
  insert(&card);
  const int32_t k = file_io_open(A, "/kept", R, 0);
  CHECK(k > 0);
  EQ(file_io_read(A, k, got.data(), 0, 6000), 6000);
  CHECK(got == data);
  file_io_close_all(A);
  // No card at all.
  insert(nullptr);
  SD.card()->awake = false;
  EQ(file_io_open(A, "/kept", R, 0), FILE_IO_ERR_STORAGE);
  insert(&card);
  CHECK(file_io_remove(FILE_IO_SD, "/kept") && file_io_remove(FILE_IO_SD, "/grew"));
}

static void full_card(bool exfat)
{
  // SdFat's ExFatPartition::bitmapFind() never returns when a file that ends in
  // the card's last cluster grows on a full card. Path calls hang there too.
  if (exfat) return;
  // A write that runs out of room fails, and the file system survives.
  MemoryCard small(640u * MB / 512u);
  format(small, exfat);
  insert(&small);
  const int32_t ballast = file_io_open(A, "/ballast", NEW, 600 * MB);
  CHECK(ballast > 0);
  EQ(file_io_close(A, ballast), 0);
  const int32_t h = file_io_open(A, "/fill", NEW, 0);
  CHECK(h > 0);
  const auto chunk = pattern(MB, 3);
  uint32_t at = 0;
  int32_t result;
  while ((result = file_io_write(A, h, chunk.data(), at, MB)) == (int32_t)MB) at += MB;
  EQ(result, FILE_IO_ERR_IO);
  CHECK(at > 20 * MB);
  std::vector<uint8_t> got(MB);
  EQ(file_io_read(A, h, got.data(), at - MB, MB), MB);
  CHECK(got == chunk);
  file_io_close_all(A);
  EQ(path_size("/fill"), at);
  CHECK(file_io_remove(FILE_IO_SD, "/fill") && file_io_remove(FILE_IO_SD, "/ballast"));
  insert(nullptr);
}

int main()
{
  for (const bool exfat : {false, true})
  {
    printf("%s\n", exfat ? "exFAT" : "FAT");
    MemoryCard card(1024u * MB / 512u), other(1024u * MB / 512u);
    format(card, exfat);
    format(other, exfat);
    insert(&card);
    read_write();
    owners();
    sharing();
    big(card, exfat);
    card_change(card, other);
    full_card(exfat);
  }
  printf("PASS (%d checks)\n", checks);
}

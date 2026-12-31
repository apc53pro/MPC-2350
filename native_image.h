#ifndef NATIVE_IMAGE_H
#define NATIVE_IMAGE_H

#include <stddef.h>
#include <stdint.h>

#include "native_abi.h"

// NARM image format 2.
//
// An image is a header, a section table, relocation and import tables, the
// program name and the section contents. Each section has a fixed placement
// chosen by the compiler; the loader puts it exactly there.
//
// Header (little endian, NARM_HEADER_BYTES):
//   0x00 magic 'NARM'          0x04 u16 header bytes   0x06 u8 major, u8 minor
//   0x08 u16 ABI major, minor  0x0c machine            0x10 flags
//   0x14 file bytes            0x18 entry offset in NARM_SECTION_CODE_FLASH
//   0x1c stack bytes           0x20 heap bytes
//   0x24 section table offset  0x28 section count
//   0x2c relocation offset     0x30 relocation count
//   0x34 import offset         0x38 import count
//   0x3c u16 API major, minor  0x40 capabilities low   0x44 capabilities high
//   0x48 CRC32 (of the file with these four bytes zero)
//   0x4c name offset           0x50 name bytes         0x54 build ID[16]
//
// Section entry (NARM_SECTION_BYTES): u8 type, u8 flags, u16 zero,
//   file offset, file bytes, memory bytes (file bytes plus zero fill).
//   Since API 1.26 CODE_SRAM and CODE_PSRAM may have zero-filled tails,
//   including entire sections with no payload. ADDRESS relocations to
//   file_bytes and memory_bytes give the start and exclusive end of a tail.
//   FLASH and SRAM_PREFER must also be usable directly from flash.
//
// Relocation (NARM_RELOCATION_BYTES): patch offset, target addend,
//   u8 patch section, u8 target section, u8 kind, u8 zero.
//   The word at patch offset in the patch section becomes the runtime
//   address of the target section plus the addend (plus 1 for
//   NARM_RELOC_THUMB_FUNC). Only data sections are patched, and the read-only
//   section may point only at flash sections, so it can live in flash.
//
// Registers at entry: r8 read-only data base, r9 data base, r10 context,
// r11 fast data base.

static const uint32_t NARM_MAGIC = 0x4d52414eu;
static const uint16_t NARM_HEADER_BYTES = 0x0064u;
static const uint8_t NARM_FORMAT_MAJOR = 2;
static const uint8_t NARM_FORMAT_MINOR = 0;
static const uint32_t NARM_MACHINE_ARMV8M_MAIN_THUMB2 = 0x00080001u;
static const uint32_t NARM_SECTION_BYTES = 16u;
static const uint32_t NARM_RELOCATION_BYTES = 12u;
static const uint32_t NARM_IMPORT_BYTES = 8u;
static const uint32_t NARM_CRC32_OFFSET = 0x48u;

enum NarmImageFlag : uint32_t
{
  NARM_FLAG_POSITION_INDEPENDENT = 1u << 0,
  NARM_FLAG_USES_FPU = 1u << 1,
  NARM_FLAG_COOPERATIVE_SAFEPOINTS = 1u << 2,
  NARM_FLAG_HAS_CRC32 = 1u << 3,
  NARM_FLAG_TRUSTED_PRIVILEGED = 1u << 4,
  NARM_FLAG_BACKGROUND_DEFAULT = 1u << 5,
  NARM_FLAG_MASK = 0x3fu
};

// Each type appears at most once. Code sections are position independent.
enum NarmSectionType : uint8_t
{
  NARM_SECTION_CODE_FLASH = 1,        // default functions; holds the entry
  NARM_SECTION_CODE_PSRAM = 2,        // __psram functions
  NARM_SECTION_CODE_SRAM = 3,         // __sram functions; SRAM or no launch
  NARM_SECTION_CODE_SRAM_PREFER = 4,  // __prefer_sram functions; SRAM, else flash
  NARM_SECTION_RODATA = 5,            // const data and strings, r8
  NARM_SECTION_DATA = 6,              // PSRAM data and bss, r9; heap follows
  NARM_SECTION_FAST_DATA = 7,         // SRAM data and bss, r11
  NARM_SECTION_TYPE_COUNT = 8
};

// NARM_SECTION_FAST_DATA only: every variable in it is __prefer_sram, so the
// whole section may fall back to PSRAM. Without it the section needs SRAM.
static const uint8_t NARM_SECTION_FLAG_PREFER = 1u;

// Only for a payload-free CODE_SRAM or CODE_PSRAM reservation. If no
// memory is available all references to the omitted section become null.
static const uint8_t NARM_SECTION_FLAG_OPTIONAL = 2u;

enum NarmRelocationKind : uint8_t
{
  NARM_RELOC_ADDRESS = 1,
  NARM_RELOC_THUMB_FUNC = 2
};

enum NarmStatus : int32_t
{
  NARM_OK = 0,
  NARM_INSTALL_PENDING = 1,  // Firmware only. Spawn returns the final PID or error.
  NARM_ERR_IO = -1,
  NARM_ERR_TRUNCATED = -2,
  NARM_ERR_MAGIC = -3,
  NARM_ERR_FORMAT = -4,
  NARM_ERR_MACHINE = -5,
  NARM_ERR_ABI = -6,
  NARM_ERR_API = -7,
  NARM_ERR_CAPABILITY = -8,
  NARM_ERR_SERVICE = -9,
  NARM_ERR_FLAGS = -10,
  NARM_ERR_LAYOUT = -11,
  NARM_ERR_ALIGNMENT = -12,
  NARM_ERR_SIZE = -13,
  NARM_ERR_CRC = -14,
  NARM_ERR_RELOCATION = -15,
  NARM_ERR_NO_PROCESS_SLOT = -16,
  NARM_ERR_NO_MEMORY = -17,
  NARM_ERR_CACHE = -18,
  NARM_ERR_FAULT = -19,
  NARM_ERR_BUSY = -20,
  NARM_ERR_NO_SRAM = -21
};

struct NarmDiagnostic
{
  NarmStatus code;
  uint32_t field_offset;
  uint32_t detail;
};

typedef bool (*NarmReadAtFn)(void *user, uint32_t offset, void *destination, uint32_t bytes);

struct NarmReader
{
  void *user;
  uint32_t file_bytes;
  NarmReadAtFn read_at;
};

typedef bool (*NarmServiceSupportedFn)(void *user,
                                       uint32_t service_id,
                                       uint16_t minimum_version);

struct NarmValidationPolicy
{
  uint32_t machine;
  uint16_t abi_major;
  uint16_t abi_minor;
  uint16_t api_major;
  uint16_t api_minor;
  uint32_t supported_flags;
  uint32_t required_flags;
  uint32_t capabilities_low;
  uint32_t capabilities_high;
  uint32_t max_file_bytes;
  uint32_t max_code_bytes;      // all code sections together
  uint32_t max_stack_bytes;
  uint32_t max_heap_bytes;
  uint32_t max_relocations;
  uint32_t max_imports;
  uint32_t max_name_bytes;
  void *service_user;
  NarmServiceSupportedFn service_supported;
};

struct NarmSection
{
  uint8_t type;
  uint8_t flags;
  uint32_t file_offset;
  uint32_t file_bytes;
  uint32_t memory_bytes;
};

struct NarmImageHeader
{
  uint32_t magic;
  uint16_t header_bytes;
  uint8_t format_major;
  uint8_t format_minor;
  uint16_t abi_major;
  uint16_t abi_minor;
  uint32_t machine;
  uint32_t flags;
  uint32_t file_bytes;
  uint32_t entry_offset;
  uint32_t stack_bytes;
  uint32_t heap_bytes;
  uint32_t section_file_offset;
  uint32_t section_count;
  uint32_t reloc_file_offset;
  uint32_t reloc_count;
  uint32_t import_file_offset;
  uint32_t import_count;
  uint16_t api_major;
  uint16_t api_minor;
  uint32_t capabilities_low;
  uint32_t capabilities_high;
  uint32_t crc32;
  uint32_t name_file_offset;
  uint32_t name_bytes;
  uint8_t build_id[16];
  // Filled from the section table; a missing section is all zero. Indexed
  // by NarmSectionType.
  NarmSection sections[NARM_SECTION_TYPE_COUNT];
};

struct NarmRelocation
{
  uint32_t patch_offset;
  uint32_t target_addend;
  uint8_t patch_section;
  uint8_t target_section;
  uint8_t kind;
};

struct NarmImport
{
  uint32_t service_id;
  uint16_t minimum_service_version;
  uint16_t flags;
};

NarmValidationPolicy narm_default_validation_policy();
const char *narm_status_string(NarmStatus status);

bool narm_read_exact(const NarmReader &reader,
                     uint32_t offset,
                     void *destination,
                     uint32_t bytes);

NarmStatus narm_decode_header(const NarmReader &reader,
                              NarmImageHeader &header,
                              NarmDiagnostic *diagnostic);

// Decodes and checks the header, sections, imports, relocations and CRC.
NarmStatus narm_validate_image(const NarmReader &reader,
                               const NarmValidationPolicy &policy,
                               NarmImageHeader &header,
                               NarmDiagnostic *diagnostic);

NarmStatus narm_read_relocation(const NarmReader &reader,
                                const NarmImageHeader &header,
                                uint32_t index,
                                NarmRelocation &relocation);

NarmStatus narm_read_import(const NarmReader &reader,
                            const NarmImageHeader &header,
                            uint32_t index,
                            NarmImport &import_entry);

uint32_t narm_calculate_crc32(const NarmReader &reader, bool *read_ok);

static inline bool narm_section_is_code(uint8_t type)
{
  return type >= NARM_SECTION_CODE_FLASH && type <= NARM_SECTION_CODE_SRAM_PREFER;
}

#endif

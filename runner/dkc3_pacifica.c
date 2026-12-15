#include "dkc3_pacifica.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
  kDkc3RomSize = 0x400000u,
  kDkc3MaxPatchBytes = 16u * 1024u * 1024u,
};

int g_dkc3_pacifica_enabled = 0;

void Dkc3PacificaSetEnabled(bool enabled) {
  g_dkc3_pacifica_enabled = enabled ? 1 : 0;
}

static void SetError(char *error, size_t error_size, const char *message) {
  if (!error || error_size == 0)
    return;
  (void)snprintf(error, error_size, "%s", message ? message : "unknown error");
}

static uint32_t ReadLe32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

static uint32_t Crc32Compute(const uint8_t *data, size_t length) {
  uint32_t crc = 0xFFFFFFFFu;
  for (size_t i = 0; i < length; i++) {
    crc ^= data[i];
    for (int bit = 0; bit < 8; bit++) {
      const uint32_t mask = (uint32_t)-(int32_t)(crc & 1u);
      crc = (crc >> 1) ^ (0xEDB88320u & mask);
    }
  }
  return ~crc;
}

Dkc3RomPatchFormat Dkc3PacificaDetectPatchFormat(const uint8_t *patch,
                                                 size_t patch_size) {
  if (!patch || patch_size < 4u)
    return kDkc3RomPatchUnknown;
  if (patch_size >= 5u && memcmp(patch, "PATCH", 5) == 0)
    return kDkc3RomPatchIps;
  if (patch_size >= 5u && memcmp(patch, "IPS32", 5) == 0)
    return kDkc3RomPatchIps32;
  if (memcmp(patch, "BPS1", 4) == 0)
    return kDkc3RomPatchBps;
  return kDkc3RomPatchUnknown;
}

static size_t ReadBe(const uint8_t *p, size_t width) {
  size_t value = 0;
  for (size_t i = 0; i < width; i++)
    value = (value << 8) | p[i];
  return value;
}

static bool ApplyIps(const uint8_t *src, size_t src_size,
                     const uint8_t *patch, size_t patch_size,
                     bool ips32, uint8_t **out_rom, size_t *out_size,
                     char *error, size_t error_size) {
  const size_t offset_width = ips32 ? 4u : 3u;
  const char *eof_marker = ips32 ? "EEOF" : "EOF";
  uint8_t *buf = (uint8_t *)malloc(src_size);
  if (!buf) {
    SetError(error, error_size, "out of memory allocating patched ROM buffer");
    return false;
  }
  memcpy(buf, src, src_size);
  size_t pos = 5u;
  size_t cur_size = src_size;
  bool saw_eof = false;

  while (pos < patch_size) {
    if (pos + offset_width <= patch_size &&
        memcmp(patch + pos, eof_marker, offset_width) == 0) {
      saw_eof = true;
      pos += offset_width;
      if (pos == patch_size)
        break;
      if (pos + offset_width == patch_size) {
        const size_t trunc_size = ReadBe(patch + pos, offset_width);
        if (trunc_size != kDkc3RomSize) {
          free(buf);
          SetError(error, error_size,
                   "IPS truncation produces an unsupported ROM size");
          return false;
        }
        cur_size = trunc_size;
        break;
      }
      free(buf);
      SetError(error, error_size, "IPS patch has trailing garbage after EOF");
      return false;
    }
    if (pos + offset_width + 2u > patch_size) {
      free(buf);
      SetError(error, error_size, "IPS patch record is truncated");
      return false;
    }
    const size_t offset = ReadBe(patch + pos, offset_width);
    pos += offset_width;
    const size_t length = ReadBe(patch + pos, 2u);
    pos += 2u;

    if (length == 0u) {
      if (pos + 3u > patch_size) {
        free(buf);
        SetError(error, error_size, "IPS RLE record is truncated");
        return false;
      }
      const size_t run = ReadBe(patch + pos, 2u);
      const uint8_t fill = patch[pos + 2u];
      pos += 3u;
      if (offset > kDkc3RomSize || run > kDkc3RomSize - offset) {
        free(buf);
        SetError(error, error_size,
                 "IPS RLE record writes past the 4 MiB HiROM image");
        return false;
      }
      memset(buf + offset, fill, run);
      if (offset + run > cur_size)
        cur_size = offset + run;
    } else {
      if (pos + length > patch_size) {
        free(buf);
        SetError(error, error_size, "IPS literal record is truncated");
        return false;
      }
      if (offset > kDkc3RomSize || length > kDkc3RomSize - offset) {
        free(buf);
        SetError(error, error_size,
                 "IPS literal record writes past the 4 MiB HiROM image");
        return false;
      }
      memcpy(buf + offset, patch + pos, length);
      pos += length;
      if (offset + length > cur_size)
        cur_size = offset + length;
    }
  }

  if (!saw_eof) {
    free(buf);
    SetError(error, error_size, "IPS patch is missing EOF terminator");
    return false;
  }

  *out_rom = buf;
  *out_size = cur_size;
  return true;
}

static bool BpsReadVarInt(const uint8_t *data, size_t end, size_t *pos,
                          uint64_t *out) {
  uint64_t value = 0;
  uint64_t shift = 1;
  for (int guard = 0; guard < 10; guard++) {
    if (*pos >= end)
      return false;
    const uint8_t x = data[(*pos)++];
    const uint64_t low = (uint64_t)(x & 0x7Fu);
    if (low > (UINT64_MAX - value) / shift)
      return false;
    value += low * shift;
    if (x & 0x80u) {
      *out = value;
      return true;
    }
    if (shift > (UINT64_MAX >> 7))
      return false;
    shift <<= 7;
    if (value > UINT64_MAX - shift)
      return false;
    value += shift;
  }
  return false;
}

static bool ApplyBps(const uint8_t *src, size_t src_size,
                     const uint8_t *patch, size_t patch_size,
                     uint8_t **out_rom, size_t *out_size,
                     char *error, size_t error_size) {
  if (patch_size < 19u) {
    SetError(error, error_size, "BPS patch is truncated");
    return false;
  }
  const size_t body_end = patch_size - 12u;
  const uint32_t expected_src_crc = ReadLe32(patch + body_end);
  const uint32_t expected_dst_crc = ReadLe32(patch + body_end + 4u);
  const uint32_t expected_patch_crc = ReadLe32(patch + body_end + 8u);

  const uint32_t actual_patch_crc = Crc32Compute(patch, patch_size - 4u);
  if (actual_patch_crc != expected_patch_crc) {
    SetError(error, error_size, "BPS patch CRC32 checksum mismatch");
    return false;
  }
  const uint32_t actual_src_crc = Crc32Compute(src, src_size);
  if (actual_src_crc != expected_src_crc) {
    SetError(error, error_size,
             "BPS source CRC32 does not match the verified DKC3 USA ROM");
    return false;
  }

  size_t pos = 4u;
  uint64_t bps_src_size = 0;
  uint64_t bps_dst_size = 0;
  uint64_t meta_size = 0;
  if (!BpsReadVarInt(patch, body_end, &pos, &bps_src_size) ||
      !BpsReadVarInt(patch, body_end, &pos, &bps_dst_size) ||
      !BpsReadVarInt(patch, body_end, &pos, &meta_size)) {
    SetError(error, error_size, "BPS header is malformed");
    return false;
  }
  if (bps_src_size != (uint64_t)src_size) {
    SetError(error, error_size,
             "BPS source size does not match the 4 MiB DKC3 USA ROM");
    return false;
  }
  if (bps_dst_size != kDkc3RomSize) {
    SetError(error, error_size,
             "BPS target size is not a 4 MiB HiROM image");
    return false;
  }
  if (meta_size > (uint64_t)(body_end - pos)) {
    SetError(error, error_size, "BPS metadata runs past the patch footer");
    return false;
  }
  pos += (size_t)meta_size;

  uint8_t *dst = (uint8_t *)malloc((size_t)bps_dst_size);
  if (!dst) {
    SetError(error, error_size, "out of memory allocating patched ROM buffer");
    return false;
  }

  size_t out_off = 0;
  int64_t src_rel = 0;
  int64_t dst_rel = 0;
  const size_t dst_total = (size_t)bps_dst_size;

  while (pos < body_end) {
    uint64_t cmd = 0;
    if (!BpsReadVarInt(patch, body_end, &pos, &cmd)) {
      free(dst);
      SetError(error, error_size, "BPS command stream is truncated");
      return false;
    }
    const uint64_t action = cmd & 3u;
    const uint64_t length_u64 = (cmd >> 2) + 1u;
    if (length_u64 > (uint64_t)(dst_total - out_off)) {
      free(dst);
      SetError(error, error_size, "BPS action writes past target ROM size");
      return false;
    }
    const size_t length = (size_t)length_u64;

    if (action == 0u) {
      /* SourceRead */
      if (out_off + length > src_size) {
        free(dst);
        SetError(error, error_size, "BPS SourceRead exceeds source ROM size");
        return false;
      }
      memcpy(dst + out_off, src + out_off, length);
      out_off += length;
    } else if (action == 1u) {
      /* TargetRead */
      if (length > body_end - pos) {
        free(dst);
        SetError(error, error_size, "BPS TargetRead exceeds patch payload");
        return false;
      }
      memcpy(dst + out_off, patch + pos, length);
      pos += length;
      out_off += length;
    } else if (action == 2u) {
      /* SourceCopy */
      uint64_t raw = 0;
      if (!BpsReadVarInt(patch, body_end, &pos, &raw)) {
        free(dst);
        SetError(error, error_size, "BPS SourceCopy offset is truncated");
        return false;
      }
      const uint64_t mag = raw >> 1;
      if (raw & 1u) {
        if (mag > (uint64_t)src_rel) {
          free(dst);
          SetError(error, error_size, "BPS SourceCopy reads out of bounds");
          return false;
        }
        src_rel -= (int64_t)mag;
      } else {
        if (mag > (uint64_t)src_size - (uint64_t)src_rel) {
          free(dst);
          SetError(error, error_size, "BPS SourceCopy reads out of bounds");
          return false;
        }
        src_rel += (int64_t)mag;
      }
      if (length_u64 > (uint64_t)src_size - (uint64_t)src_rel) {
        free(dst);
        SetError(error, error_size, "BPS SourceCopy reads out of bounds");
        return false;
      }
      memcpy(dst + out_off, src + (size_t)src_rel, length);
      src_rel += (int64_t)length;
      out_off += length;
    } else {
      /* TargetCopy */
      uint64_t raw = 0;
      if (!BpsReadVarInt(patch, body_end, &pos, &raw)) {
        free(dst);
        SetError(error, error_size, "BPS TargetCopy offset is truncated");
        return false;
      }
      const uint64_t mag = raw >> 1;
      if (raw & 1u) {
        if (mag > (uint64_t)dst_rel) {
          free(dst);
          SetError(error, error_size, "BPS TargetCopy reads out of bounds");
          return false;
        }
        dst_rel -= (int64_t)mag;
        if ((uint64_t)dst_rel >= (uint64_t)out_off) {
          free(dst);
          SetError(error, error_size, "BPS TargetCopy reads out of bounds");
          return false;
        }
      } else {
        if ((uint64_t)dst_rel >= (uint64_t)out_off ||
            mag >= (uint64_t)out_off - (uint64_t)dst_rel) {
          free(dst);
          SetError(error, error_size, "BPS TargetCopy reads out of bounds");
          return false;
        }
        dst_rel += (int64_t)mag;
      }
      for (size_t i = 0; i < length; i++) {
        dst[out_off++] = dst[(size_t)dst_rel++];
      }
    }
  }

  if (out_off != dst_total) {
    free(dst);
    SetError(error, error_size, "BPS output size did not reach target size");
    return false;
  }
  const uint32_t actual_dst_crc = Crc32Compute(dst, dst_total);
  if (actual_dst_crc != expected_dst_crc) {
    free(dst);
    SetError(error, error_size, "BPS target ROM CRC32 checksum mismatch");
    return false;
  }

  *out_rom = dst;
  *out_size = dst_total;
  return true;
}

bool Dkc3PacificaApplyPatchBytes(const uint8_t *vanilla_rom,
                                 size_t vanilla_size,
                                 const uint8_t *patch,
                                 size_t patch_size,
                                 uint8_t **out_rom,
                                 size_t *out_size,
                                 char *error,
                                 size_t error_size) {
  if (out_rom)
    *out_rom = NULL;
  if (out_size)
    *out_size = 0;
  if (!vanilla_rom || vanilla_size != kDkc3RomSize || !patch || !out_rom ||
      !out_size) {
    SetError(error, error_size, "invalid ROM or patch input");
    return false;
  }

  const Dkc3RomPatchFormat format =
      Dkc3PacificaDetectPatchFormat(patch, patch_size);
  bool ok = false;
  if (format == kDkc3RomPatchIps) {
    ok = ApplyIps(vanilla_rom, vanilla_size, patch, patch_size, false, out_rom,
                  out_size, error, error_size);
  } else if (format == kDkc3RomPatchIps32) {
    ok = ApplyIps(vanilla_rom, vanilla_size, patch, patch_size, true, out_rom,
                  out_size, error, error_size);
  } else if (format == kDkc3RomPatchBps) {
    ok = ApplyBps(vanilla_rom, vanilla_size, patch, patch_size, out_rom,
                  out_size, error, error_size);
  } else {
    SetError(error, error_size,
             "unsupported ROM patch format (expected IPS, IPS32, or BPS1)");
    return false;
  }
  if (!ok)
    return false;
  if (*out_size != kDkc3RomSize) {
    free(*out_rom);
    *out_rom = NULL;
    *out_size = 0;
    SetError(error, error_size,
             "patched ROM must remain a 4 MiB HiROM image");
    return false;
  }
  if (error && error_size > 0)
    error[0] = '\0';
  return true;
}

typedef struct Dkc3PcRange {
  uint32_t start;
  uint32_t end;
} Dkc3PcRange;

/* Compiled DKC3 banks whose upper half ($8000-$FFFF) holds recompiled code.
 * Expressed as 0-based PC bank indices (SNES $80..$BF -> PC bank 0x00..0x3F). */
static bool IsCompiledPcBank(uint32_t pc_bank) {
  switch (pc_bank) {
    case 0x00u: /* $80 */
    case 0x2Cu: /* $AC */
    case 0x32u: /* $B2 */
    case 0x33u: /* $B3 */
    case 0x34u: /* $B4 */
    case 0x35u: /* $B5 */
    case 0x36u: /* $B6 */
    case 0x37u: /* $B7 */
    case 0x38u: /* $B8 */
    case 0x39u: /* $B9 */
    case 0x3Bu: /* $BB */
    case 0x3Cu: /* $BC */
    case 0x3Eu: /* $BE */
    case 0x3Fu: /* $BF */
      return true;
    default:
      return false;
  }
}

/* Sorted PC-offset ranges inside the upper half ($8000-$FFFF) of compiled
 * banks where Project: Pacifica modifications are handled by runtime
 * tier-down guards, interpreter-only routines, the $BB:A64C sprite hook,
 * or uncompiled data/free-space regions. */
static const Dkc3PcRange kAllowedCompiledBankRanges[] = {
    {0x0089CAu, 0x008B0Bu}, /* $80:89CA-$8B0B CODE_8089CA (guarded) */
    {0x008B93u, 0x008C43u}, /* $80:8B93-$8C43 CODE_808B93 (guarded) */
    {0x008EA8u, 0x00912Fu}, /* $80:8EA8-$912F CODE_808EA8/808EBE (guarded) */
    {0x00920Du, 0x0092EBu}, /* $80:920D-$92EB CODE_80920D (guarded) */
    {0x0092F2u, 0x009399u}, /* $80:92F2-$9399 CODE_8092F2 (guarded) */
    {0x00CB00u, 0x010000u}, /* $C0:CB99+ free space & $00:FFC0..FFFF header */
    {0x2CB2A0u, 0x2D0000u}, /* $EC:B2A0+ free space (after $AC:B293) */
    {0x32B6EBu, 0x32B715u}, /* $B2:B6EB-$B715 toboggan despawn (guarded) */
    {0x32C6ACu, 0x32C6B7u}, /* $B2:C6AC-$C6B7 CODE_B2C6AC (guarded) */
    {0x32DD94u, 0x32DE43u}, /* $B2:DD94-$DE43 Boomer table (data/interp) */
    {0x32E702u, 0x32E753u}, /* $B2:E702-$E753 CODE_B2E702 (interp-only) */
    {0x32FCABu, 0x330000u}, /* $B2:FCAB-$FFFF unused data */
    {0x338259u, 0x3382ECu}, /* $B3:8259-$82EC CODE_B38259 (guarded) */
    {0x339637u, 0x339741u}, /* $B3:9637-$9741 CODE_B39637 (guarded) */
    {0x33A6F7u, 0x33A8E4u}, /* $B3:A6F7-$A8E4 CODE_B3A6F7 (guarded) */
    {0x33B253u, 0x33B280u}, /* $B3:B253-$B280 CODE_B3B253 (interp-only) */
    {0x33BF82u, 0x33BFB1u}, /* $B3:BF82-$BFB1 CODE_B3BF82 (interp-only) */
    {0x33C0F4u, 0x33C1F4u}, /* $B3:C0F4-$C1F4 CODE_B3C0F4 (guarded) */
    {0x33C243u, 0x33C371u}, /* $B3:C243-$C371 DrainPipe water/scroll */
    {0x33C396u, 0x33C3BFu}, /* $B3:C396-$C3BF CODE_B3C396 (interp-only) */
    {0x33EFA0u, 0x33F071u}, /* $B3:EFA0-$F071 CODE_B3EFA0 (guarded) */
    {0x348497u, 0x3485D5u}, /* $B4:8497-$85D5 Funky Gyro (interp-only) */
    {0x3496E6u, 0x3497EDu}, /* $B4:96E6-$97ED Boomer text (interp-only) */
    {0x349856u, 0x3498BFu}, /* $B4:9856-$98BF Boomer costs (interp-only) */
    {0x34B063u, 0x34B391u}, /* $B4:B063-$B391 CODE_B4B063 (guarded) */
    {0x34B854u, 0x34B87Cu}, /* $B4:B854-$B87C CODE_B4B854 (interp-only) */
    {0x34B89Du, 0x34B906u}, /* $B4:B89D-$B906 CODE_B4B89D (interp-only) */
    {0x34B909u, 0x34B970u}, /* $B4:B909-$B970 CODE_B4B909 (guarded) */
    {0x34B9F3u, 0x34BA62u}, /* $B4:B9F3-$BA62 CODE_B4B9F3 (guarded) */
    {0x34BBDDu, 0x34BCC0u}, /* $B4:BBDD-$BCC0 submap/new-game (guarded) */
    {0x34C93Bu, 0x34C9DDu}, /* $B4:C93B-$C9DD Main Map init (interp-only) */
    {0x34CB2Eu, 0x34CC34u}, /* $B4:CB2E-$CC34 Main Map frame (interp-only) */
    {0x34CE39u, 0x350000u}, /* $B4:CE39-$CEBA (interp) & $B4:CEBA-$FFFF data */
    {0x36A5DCu, 0x36A638u}, /* $B6:A5DC-$A638 Koin read/write (guarded) */
    {0x37D48Au, 0x37D78Eu}, /* $B7:D48A-$D78E camera bounds (guarded) */
    {0x37E4A8u, 0x37E783u}, /* $B7:E4A8-$E783 banana loader (guarded) */
    {0x37EDDAu, 0x37F3C5u}, /* $B7:EDDA-$F3C5 tilemap desc (guarded) */
    {0x37F440u, 0x380000u}, /* $B7:F440-$FFFF unused data */
    {0x389F76u, 0x389FAEu}, /* $B8:9F76-$9FAE swim exit air (interp-only) */
    {0x398000u, 0x39A000u}, /* $F9:8000-$9FFF free space (before $B9:A000) */
    {0x39B84Cu, 0x39BC42u}, /* $B9:B84C-$BC42 bonus check (guarded) */
    {0x3B8C76u, 0x3B8D90u}, /* $BB:8C76-$8D90 upload list (guarded) */
    {0x3B8DE4u, 0x3B8E38u}, /* $BB:8DE4-$8E38 palette ptrs (guarded) */
    {0x3B9644u, 0x3B9726u}, /* $BB:9644-$9726 sprite pal (guarded) */
    {0x3B97AEu, 0x3B9A87u}, /* $BB:97AE-$9A87 level header/tint (guarded) */
    {0x3B9EDCu, 0x3B9EF0u}, /* $BB:9EDC-$9EF0 trunk priority (guarded) */
    {0x3BA0D1u, 0x3BA12Eu}, /* $BB:A0D1-$A12E water init (guarded) */
    {0x3BA154u, 0x3BA19Fu}, /* $BB:A154-$A19F water tiles DMA (guarded) */
    {0x3BA3D6u, 0x3BA47Au}, /* $BB:A3D6-$A47A sprite loader 1 (guarded) */
    {0x3BA647u, 0x3BA6B2u}, /* $BB:A647-$A6B2 sprite loader 2 ($BB:A64C) */
    {0x3BA786u, 0x3BA853u}, /* $BB:A786-$A853 SSS lookup (interp-only) */
    {0x3BA85Fu, 0x3BA9ACu}, /* $BB:A85F-$A9AC SSS lookup (interp-only) */
    {0x3BC843u, 0x3BC924u}, /* $BB:C843-$C924 flagpole reads (interp-only) */
    {0x3BD132u, 0x3BD1ABu}, /* $BB:D132-$D1AB green banana (interp-only) */
    {0x3BD42Au, 0x3BD517u}, /* $BB:D42A-$D517 HUD coin caps (guarded) */
    {0x3BD51Cu, 0x3BD56Bu}, /* $BB:D51C-$D56B coin progress (guarded) */
    {0x3CE93Eu, 0x3CF800u}, /* $FC:E93E-$F7FF free space before $BC:F800 */
    {0x3E8000u, 0x3EC000u}, /* $FE:8000-$BFFF free space before $BE:C000 */
    {0x3EE920u, 0x3F0000u}, /* $FE:EA00-$FFFF free space after $BE:E916 */
    {0x3F8000u, 0x3FF000u}, /* $FF:8000-$EFFF free space before $BF:F000 */
    {0x3FF0A0u, 0x400000u}, /* $FF:F300-$FFFF free space after $BF:F092 */
};

static bool IsAllowedCompiledPcOffset(uint32_t pc_offset) {
  size_t lo = 0;
  size_t hi = sizeof(kAllowedCompiledBankRanges) /
              sizeof(kAllowedCompiledBankRanges[0]);
  while (lo < hi) {
    const size_t mid = lo + (hi - lo) / 2u;
    if (pc_offset < kAllowedCompiledBankRanges[mid].start)
      hi = mid;
    else if (pc_offset >= kAllowedCompiledBankRanges[mid].end)
      lo = mid + 1u;
    else
      return true;
  }
  return false;
}

bool Dkc3PacificaVerifyDiff(const uint8_t *vanilla_rom,
                            const uint8_t *patched_rom,
                            size_t rom_size,
                            bool allow_unverified,
                            char *error,
                            size_t error_size) {
  if (!vanilla_rom || !patched_rom || rom_size != kDkc3RomSize) {
    SetError(error, error_size, "invalid ROM buffers for patch verification");
    return false;
  }
  size_t changed_bytes = 0;
  for (uint32_t pc = 0; pc < kDkc3RomSize; pc++) {
    if (vanilla_rom[pc] == patched_rom[pc])
      continue;
    changed_bytes++;
    if (allow_unverified)
      continue;
    const uint32_t pc_bank = pc >> 16;
    const uint32_t offset = pc & 0xFFFFu;
    if (offset >= 0x8000u && IsCompiledPcBank(pc_bank) &&
        !IsAllowedCompiledPcOffset(pc)) {
      if (error && error_size > 0) {
        (void)snprintf(
            error, error_size,
            "ROM patch modifies unguarded compiled code at $%02X:%04X "
            "(PC 0x%06X); set DKC3_PACIFICA_ALLOW_UNVERIFIED_PATCH=1 only "
            "for development testing",
            (unsigned)(0x80u + pc_bank), (unsigned)offset, (unsigned)pc);
      }
      return false;
    }
  }
  if (changed_bytes == 0u) {
    SetError(error, error_size, "ROM patch made no changes to the base ROM");
    return false;
  }
  if (error && error_size > 0)
    error[0] = '\0';
  return true;
}

bool Dkc3PacificaApplyPatchFile(uint8_t *rom,
                                size_t rom_size,
                                const char *patch_path,
                                bool allow_unverified,
                                char *error,
                                size_t error_size) {
  if (!rom || rom_size != kDkc3RomSize || !patch_path || !patch_path[0]) {
    SetError(error, error_size, "invalid ROM buffer or patch path");
    return false;
  }
  FILE *stream = fopen(patch_path, "rb");
  if (!stream) {
    SetError(error, error_size, "unable to open ROM patch file");
    return false;
  }
  if (fseek(stream, 0, SEEK_END) != 0) {
    (void)fclose(stream);
    SetError(error, error_size, "unable to seek ROM patch file");
    return false;
  }
  const long length = ftell(stream);
  if (length <= 0 || (unsigned long)length > kDkc3MaxPatchBytes ||
      fseek(stream, 0, SEEK_SET) != 0) {
    (void)fclose(stream);
    SetError(error, error_size, "ROM patch file is empty or too large");
    return false;
  }
  uint8_t *patch = (uint8_t *)malloc((size_t)length);
  if (!patch) {
    (void)fclose(stream);
    SetError(error, error_size, "out of memory reading ROM patch file");
    return false;
  }
  const size_t got = fread(patch, 1, (size_t)length, stream);
  const int closed = fclose(stream);
  if (got != (size_t)length || closed != 0) {
    free(patch);
    SetError(error, error_size, "unable to read complete ROM patch file");
    return false;
  }

  uint8_t *patched = NULL;
  size_t patched_size = 0;
  const bool applied = Dkc3PacificaApplyPatchBytes(
      rom, rom_size, patch, (size_t)length, &patched, &patched_size, error,
      error_size);
  free(patch);
  if (!applied)
    return false;

  if (!Dkc3PacificaVerifyDiff(rom, patched, rom_size, allow_unverified, error,
                              error_size)) {
    free(patched);
    return false;
  }

  memcpy(rom, patched, rom_size);
  free(patched);
  if (error && error_size > 0)
    error[0] = '\0';
  return true;
}

/* Exact 43 entry PCs of generated functions whose bodies execute a
 * Project: Pacifica hook and therefore tier down to the 65816 interpreter
 * when Pacifica mode is active. CODE_BBA647 ($BB:A647) stays compiled with
 * its targeted $BB:A64C hook so widescreen object scanning remains active. */
static const uint32_t kPacificaBounceExclusions[] = {
    0x8089CAu, 0x808B93u, 0x808EA8u, 0x808EBEu, 0x80920Du, 0x8092F2u,
    0xB2B1C2u, 0xB2B2B5u, 0xB2B394u, 0xB2B503u, 0xB2C6ACu,
    0xB38259u, 0xB39637u, 0xB3A6F7u, 0xB3C0F4u, 0xB3C2C4u, 0xB3EFA0u,
    0xB4800Cu, 0xB4B063u, 0xB4B909u, 0xB4B9F3u, 0xB4BBDDu, 0xB4BBF7u,
    0xB4BC11u,
    0xB6A5DCu, 0xB6A604u,
    0xB7B000u, 0xB7B006u, 0xB7E49Cu,
    0xB9B84Cu,
    0xBB8567u, 0xBB856Du, 0xBB8570u, 0xBB9644u, 0xBB97AEu, 0xBB9934u,
    0xBB9EDCu, 0xBBA0D1u, 0xBBA154u, 0xBBA3D6u, 0xBBD42Au, 0xBBD51Cu,
    0xBBD52Du,
};

const uint32_t *Dkc3PacificaBounceExclusions(size_t *count_out) {
  if (count_out) {
    *count_out = sizeof(kPacificaBounceExclusions) /
                 sizeof(kPacificaBounceExclusions[0]);
  }
  return kPacificaBounceExclusions;
}

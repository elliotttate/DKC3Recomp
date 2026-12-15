#include "dkc3_pacifica.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { kRomSize = 0x400000u };

static int Check(int condition, const char *message) {
  if (condition) return 0;
  fprintf(stderr, "FAIL: %s\n", message);
  return 1;
}

static uint32_t TestCrc32(const uint8_t *data, size_t len) {
  uint32_t crc = 0xFFFFFFFFu;
  for (size_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (int b = 0; b < 8; b++) {
      const uint32_t mask = (uint32_t)-(int32_t)(crc & 1u);
      crc = (crc >> 1) ^ (0xEDB88320u & mask);
    }
  }
  return ~crc;
}

static void WriteLe32(uint8_t *dst, uint32_t v) {
  dst[0] = (uint8_t)(v & 0xFFu);
  dst[1] = (uint8_t)((v >> 8) & 0xFFu);
  dst[2] = (uint8_t)((v >> 16) & 0xFFu);
  dst[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static size_t EncodeBpsNumber(uint8_t *dst, uint64_t value) {
  size_t n = 0;
  for (;;) {
    uint8_t b = (uint8_t)(value & 0x7Fu);
    value >>= 7;
    if (value == 0) {
      dst[n++] = (uint8_t)(b | 0x80u);
      return n;
    }
    dst[n++] = b;
    value -= 1u;
  }
}

/* Build a valid BPS1 patch that writes `payload` at `offset` in a 4 MiB ROM. */
static size_t BuildSimpleBps(const uint8_t *src, uint32_t offset,
                             const uint8_t *payload, size_t payload_len,
                             uint8_t *out_bps) {
  uint8_t *target = (uint8_t *)malloc(kRomSize);
  if (!target) return 0;
  memcpy(target, src, kRomSize);
  memcpy(target + offset, payload, payload_len);

  size_t pos = 0;
  memcpy(out_bps + pos, "BPS1", 4);
  pos += 4;
  pos += EncodeBpsNumber(out_bps + pos, kRomSize);
  pos += EncodeBpsNumber(out_bps + pos, kRomSize);
  pos += EncodeBpsNumber(out_bps + pos, 0);

  if (offset > 0) {
    /* SourceRead prefix */
    pos += EncodeBpsNumber(out_bps + pos, (((uint64_t)offset - 1u) << 2) | 0u);
  }
  /* TargetRead modified bytes */
  pos += EncodeBpsNumber(out_bps + pos, (((uint64_t)payload_len - 1u) << 2) | 1u);
  memcpy(out_bps + pos, payload, payload_len);
  pos += payload_len;
  const uint32_t tail = kRomSize - offset - (uint32_t)payload_len;
  if (tail > 0) {
    /* SourceRead suffix */
    pos += EncodeBpsNumber(out_bps + pos, (((uint64_t)tail - 1u) << 2) | 0u);
  }

  WriteLe32(out_bps + pos, TestCrc32(src, kRomSize));
  pos += 4;
  WriteLe32(out_bps + pos, TestCrc32(target, kRomSize));
  pos += 4;
  WriteLe32(out_bps + pos, TestCrc32(out_bps, pos));
  pos += 4;
  free(target);
  return pos;
}

int main(void) {
  /* 1. Disabled by default and toggleable. */
  if (Check(!Dkc3PacificaEnabled(), "Pacifica should default to disabled"))
    return 1;
  Dkc3PacificaSetEnabled(true);
  if (Check(Dkc3PacificaEnabled(), "Pacifica should enable cleanly"))
    return 1;
  Dkc3PacificaSetEnabled(false);
  if (Check(!Dkc3PacificaEnabled(), "Pacifica should disable cleanly"))
    return 1;

  /* 2. Bounce exclusions cover 43 unique entries and omit $BB:A647. */
  size_t exclusion_count = 0;
  const uint32_t *exclusions = Dkc3PacificaBounceExclusions(&exclusion_count);
  if (Check(exclusions != NULL && exclusion_count == 43u,
            "expected 43 Pacifica bounce exclusions"))
    return 1;
  for (size_t i = 0; i < exclusion_count; i++) {
    if (Check(exclusions[i] != 0xBBA647u,
              "CODE_BBA647 must stay compiled for widescreen scanning"))
      return 1;
    for (size_t j = i + 1u; j < exclusion_count; j++) {
      if (Check(exclusions[i] != exclusions[j],
                "duplicate PC in bounce exclusions"))
        return 1;
    }
  }

  /* 3. Format detection. */
  const uint8_t ips_magic[] = {'P', 'A', 'T', 'C', 'H'};
  const uint8_t ips32_magic[] = {'I', 'P', 'S', '3', '2'};
  const uint8_t bps_magic[] = {'B', 'P', 'S', '1'};
  const uint8_t bad_magic[] = {'U', 'P', 'S', '1', 0};
  if (Check(Dkc3PacificaDetectPatchFormat(ips_magic, sizeof ips_magic) ==
                kDkc3RomPatchIps, "detect IPS") ||
      Check(Dkc3PacificaDetectPatchFormat(ips32_magic, sizeof ips32_magic) ==
                kDkc3RomPatchIps32, "detect IPS32") ||
      Check(Dkc3PacificaDetectPatchFormat(bps_magic, sizeof bps_magic) ==
                kDkc3RomPatchBps, "detect BPS1") ||
      Check(Dkc3PacificaDetectPatchFormat(bad_magic, sizeof bad_magic) ==
                kDkc3RomPatchUnknown, "reject unknown patch format"))
    return 1;

  uint8_t *vanilla = (uint8_t *)calloc(1u, kRomSize);
  if (Check(vanilla != NULL, "allocate synthetic 4 MiB ROM"))
    return 1;
  for (size_t i = 0; i < kRomSize; i += 4096u)
    vanilla[i] = (uint8_t)((i >> 12) & 0xFFu);

  /* 4. Classic IPS literal + RLE patch inside allowed Pacifica regions. */
  const uint8_t ips_patch[] = {
      'P', 'A', 'T', 'C', 'H',
      /* Literal 4-byte JML at $B4:BBDD (PC 0x34BBDD) */
      0x34, 0xBB, 0xDD, 0x00, 0x04, 0x5C, 0x00, 0xEA, 0xFE,
      /* RLE 8 bytes of 0xEA at $FE:EA00 (PC 0x3EEA00) */
      0x3E, 0xEA, 0x00, 0x00, 0x00, 0x00, 0x08, 0xEA,
      'E', 'O', 'F',
  };
  uint8_t *patched = NULL;
  size_t patched_size = 0;
  char error[256] = {0};
  if (Check(Dkc3PacificaApplyPatchBytes(vanilla, kRomSize, ips_patch,
                                        sizeof ips_patch, &patched,
                                        &patched_size, error, sizeof error),
            "IPS apply should succeed") ||
      Check(patched_size == kRomSize, "IPS patched size == 4 MiB") ||
      Check(patched[0x34BBDD] == 0x5Cu && patched[0x34BBE0] == 0xFEu,
            "IPS literal bytes written") ||
      Check(patched[0x3EEA00] == 0xEAu && patched[0x3EEA07] == 0xEAu,
            "IPS RLE bytes written") ||
      Check(Dkc3PacificaVerifyDiff(vanilla, patched, kRomSize, false, error,
                                   sizeof error),
            "diff in guarded function + free space should pass")) {
    free(patched);
    free(vanilla);
    return 1;
  }
  free(patched);

  /* 5. Diff verifier fails closed on unguarded compiled code. */
  uint8_t *bad_rom = (uint8_t *)malloc(kRomSize);
  if (Check(bad_rom != NULL, "allocate bad_rom")) {
    free(vanilla);
    return 1;
  }
  memcpy(bad_rom, vanilla, kRomSize);
  /* $B4:8021 (PC 0x348021) is an unguarded compiled function. */
  bad_rom[0x348021] ^= 0xFFu;
  if (Check(!Dkc3PacificaVerifyDiff(vanilla, bad_rom, kRomSize, false, error,
                                    sizeof error),
            "unguarded compiled code edit must fail closed") ||
      Check(strstr(error, "$B4:8021") != NULL,
            "error message should name offending SNES address $B4:8021") ||
      Check(Dkc3PacificaVerifyDiff(vanilla, bad_rom, kRomSize, true, error,
                                   sizeof error),
            "dev allow_unverified override should permit test patch")) {
    free(bad_rom);
    free(vanilla);
    return 1;
  }

  /* 6. Empty / no-op diff is rejected. */
  memcpy(bad_rom, vanilla, kRomSize);
  if (Check(!Dkc3PacificaVerifyDiff(vanilla, bad_rom, kRomSize, false, error,
                                    sizeof error),
            "empty patch diff must be rejected")) {
    free(bad_rom);
    free(vanilla);
    return 1;
  }
  free(bad_rom);

  /* 7. Checksum-verified BPS1 apply + corruption rejection. */
  uint8_t bps_buf[256];
  const uint8_t hook_bytes[4] = {0x22, 0x06, 0x94, 0xFE};
  const size_t bps_len =
      BuildSimpleBps(vanilla, 0x3BA64Cu, hook_bytes, sizeof hook_bytes, bps_buf);
  if (Check(bps_len > 19u, "built synthetic BPS1 patch") ||
      Check(Dkc3PacificaApplyPatchBytes(vanilla, kRomSize, bps_buf, bps_len,
                                        &patched, &patched_size, error,
                                        sizeof error),
            "valid BPS1 patch should apply") ||
      Check(memcmp(patched + 0x3BA64Cu, hook_bytes, sizeof hook_bytes) == 0,
            "BPS1 wrote $BB:A64C hook bytes") ||
      Check(Dkc3PacificaVerifyDiff(vanilla, patched, kRomSize, false, error,
                                   sizeof error),
            "BPS1 diff at $BB:A64C should pass")) {
    free(patched);
    free(vanilla);
    return 1;
  }
  free(patched);

  /* Flip a byte in BPS patch -> patch CRC32 must reject. */
  bps_buf[bps_len - 1u] ^= 0x01u;
  if (Check(!Dkc3PacificaApplyPatchBytes(vanilla, kRomSize, bps_buf, bps_len,
                                         &patched, &patched_size, error,
                                         sizeof error),
            "corrupted BPS1 CRC32 must fail")) {
    free(patched);
    free(vanilla);
    return 1;
  }
  bps_buf[bps_len - 1u] ^= 0x01u;

  /* 7b. Truncated IPS missing EOF terminator must fail closed. */
  {
    const uint8_t no_eof_ips[] = {'P', 'A', 'T', 'C', 'H',
                                  0x3B, 0xA6, 0x4C, 0x00, 0x01, 0x22};
    if (Check(!Dkc3PacificaApplyPatchBytes(vanilla, kRomSize, no_eof_ips,
                                           sizeof no_eof_ips, &patched,
                                           &patched_size, error, sizeof error),
              "IPS missing EOF terminator must fail")) {
      free(patched);
      free(vanilla);
      return 1;
    }
  }

  /* 7c. BPS SourceCopy with huge relative offset must fail without overflow. */
  {
    uint8_t bad_bps[128];
    size_t len = 0;
    memcpy(bad_bps + len, "BPS1", 4);
    len += 4;
    len += EncodeBpsNumber(bad_bps + len, kRomSize);
    len += EncodeBpsNumber(bad_bps + len, kRomSize);
    len += EncodeBpsNumber(bad_bps + len, 0);
    /* Action 2 (SourceCopy), length 1 -> cmd = (0 << 2) | 2 = 2 */
    len += EncodeBpsNumber(bad_bps + len, 2u);
    /* Huge positive offset (raw = UINT64_MAX - 1 -> mag = INT64_MAX) */
    len += EncodeBpsNumber(bad_bps + len, UINT64_MAX - 1u);
    const uint32_t src_crc = TestCrc32(vanilla, kRomSize);
    WriteLe32(bad_bps + len, src_crc);
    len += 4;
    WriteLe32(bad_bps + len, src_crc);
    len += 4;
    const uint32_t patch_crc = TestCrc32(bad_bps, len);
    WriteLe32(bad_bps + len, patch_crc);
    len += 4;
    if (Check(!Dkc3PacificaApplyPatchBytes(vanilla, kRomSize, bad_bps, len,
                                           &patched, &patched_size, error,
                                           sizeof error),
              "BPS SourceCopy overflow offset must fail")) {
      free(patched);
      free(vanilla);
      return 1;
    }
  }

  /* 8. End-to-end file apply via Dkc3PacificaApplyPatchFile. */
  const char *tmp_bps = "test_pacifica_tmp.bps";
  FILE *f = fopen(tmp_bps, "wb");
  if (Check(f != NULL && fwrite(bps_buf, 1, bps_len, f) == bps_len &&
                fclose(f) == 0,
            "write temporary BPS patch file")) {
    (void)remove(tmp_bps);
    free(vanilla);
    return 1;
  }
  uint8_t *rom_copy = (uint8_t *)malloc(kRomSize);
  if (Check(rom_copy != NULL, "allocate rom_copy")) {
    (void)remove(tmp_bps);
    free(vanilla);
    return 1;
  }
  memcpy(rom_copy, vanilla, kRomSize);
  if (Check(Dkc3PacificaApplyPatchFile(rom_copy, kRomSize, tmp_bps, false,
                                       error, sizeof error),
            "Dkc3PacificaApplyPatchFile should succeed on valid BPS") ||
      Check(memcmp(rom_copy + 0x3BA64Cu, hook_bytes, sizeof hook_bytes) == 0,
            "in-place file patch wrote expected bytes")) {
    (void)remove(tmp_bps);
    free(rom_copy);
    free(vanilla);
    return 1;
  }
  (void)remove(tmp_bps);
  free(rom_copy);
  free(vanilla);
  return 0;
}

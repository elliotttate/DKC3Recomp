#ifndef DKC3_PACIFICA_H
#define DKC3_PACIFICA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct CpuState;

/* Separate save root used when an optional Project: Pacifica patch is active,
 * keeping vanilla saves/save.srm and quick saves untouched. */
#define DKC3_PACIFICA_SAVE_ROOT "saves/pacifica"
#define DKC3_PACIFICA_SRAM_PATH "saves/pacifica/save.srm"
#define DKC3_PACIFICA_PATCH_CACHE_DIR "saves/patch-cache"

typedef enum Dkc3RomPatchFormat {
  kDkc3RomPatchUnknown = 0,
  kDkc3RomPatchIps,
  kDkc3RomPatchIps32,
  kDkc3RomPatchBps,
} Dkc3RomPatchFormat;

/* Global fast-path flag read by the 44 generated functions that hold
 * Project: Pacifica hook anchors. Zero by default (vanilla DKC3). */
extern int g_dkc3_pacifica_enabled;

static inline bool Dkc3PacificaEnabled(void) {
  return g_dkc3_pacifica_enabled != 0;
}

void Dkc3PacificaSetEnabled(bool enabled);

/* Detect IPS, IPS32, or BPS1 patch header. */
Dkc3RomPatchFormat Dkc3PacificaDetectPatchFormat(const uint8_t *patch,
                                                 size_t patch_size);

/* Apply an IPS, IPS32, or checksum-verified BPS1 patch onto a verified
 * 4 MiB DKC3 USA ROM image, returning a newly allocated buffer on success. */
bool Dkc3PacificaApplyPatchBytes(const uint8_t *vanilla_rom,
                                 size_t vanilla_size,
                                 const uint8_t *patch,
                                 size_t patch_size,
                                 uint8_t **out_rom,
                                 size_t *out_size,
                                 char *error,
                                 size_t error_size);

/* Verify that every byte modified between a verified 4 MiB vanilla ROM and a
 * patched 4 MiB ROM lies outside unguarded statically-recompiled code. Fails
 * closed with the first unguarded SNES address on mismatch when
 * `allow_unverified` is false; passing `allow_unverified = true` skips
 * code-range verification and is for development only. */
bool Dkc3PacificaVerifyDiff(const uint8_t *vanilla_rom,
                            const uint8_t *patched_rom,
                            size_t rom_size,
                            bool allow_unverified,
                            char *error,
                            size_t error_size);

/* Read an IPS/IPS32/BPS1 patch file from disk, apply it to the verified
 * mutable 4 MiB ROM buffer in place, and verify all code-bank diffs unless
 * `allow_unverified` is true (development-only bypass). */
bool Dkc3PacificaApplyPatchFile(uint8_t *rom,
                                size_t rom_size,
                                const char *patch_path,
                                bool allow_unverified,
                                char *error,
                                size_t error_size);

/* Entry PCs of the 43 statically-recompiled functions that tier down to the
 * 65816 interpreter when Project: Pacifica is enabled, so interp_bridge does
 * not bounce calls or jump arrivals back into their vanilla compiled bodies. */
const uint32_t *Dkc3PacificaBounceExclusions(size_t *count_out);

/* Implemented in runner/dkc3_game.c where snesrecomp runtime headers live. */
void Dkc3PacificaConfigureRuntime(void);
uint16_t Dkc3PacificaLookupSpriteDataX(struct CpuState *cpu,
                                       uint16_t vanilla_value);

#ifdef __cplusplus
}
#endif

#endif

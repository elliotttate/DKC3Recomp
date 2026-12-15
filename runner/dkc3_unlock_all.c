#include "dkc3_unlock_all.h"

#include <string.h>

static uint16_t Read16(const uint8_t *wram, uint16_t addr) {
  return (uint16_t)((uint16_t)wram[addr] |
                    ((uint16_t)wram[(uint16_t)(addr + 1u)] << 8));
}

static uint32_t Read24(const uint8_t *wram, uint16_t addr) {
  return (uint32_t)wram[addr] |
         ((uint32_t)wram[(uint16_t)(addr + 1u)] << 8) |
         ((uint32_t)wram[(uint16_t)(addr + 2u)] << 16);
}

static void Write16(uint8_t *wram, uint16_t addr, uint16_t value) {
  wram[addr] = (uint8_t)(value & 0xFFu);
  wram[(uint16_t)(addr + 1u)] = (uint8_t)((value >> 8) & 0xFFu);
}

static uint8_t VanillaProgressMask(uint16_t addr) {
  if (addr == 0x0634u || addr == 0x068Du || addr == 0x068Eu)
    return 0x00u;
  if (addr == kDkc3UnlockAllKnautilusAddr)
    return 0x05u; /* $01 unlocked | $04 bypasses $B4:BAAB for W8 Path 9 */
  return 0x01u;
}

static uint8_t PacificaProgressMask(uint16_t addr) {
  if (addr == kDkc3UnlockAllPacificaSwankyAddr ||
      addr == kDkc3UnlockAllPacificaWrinklyAddr)
    return 0x81u; /* $80 hut flag | $01 unlocked */
  return 0x01u;
}

static uint8_t ApplyBits(uint8_t *byte_ptr, uint8_t mask) {
  const uint8_t added = (uint8_t)(mask & (uint8_t)(~(*byte_ptr)));
  *byte_ptr = (uint8_t)(*byte_ptr | added);
  return added;
}

static void StripProgressByte(uint8_t *byte_ptr, uint8_t added) {
  /* `added` only contains bits that were 0 before Dkc3UnlockAllBeginFrame, so
   * any already-set bit (such as a genuine bit-0 unlock) is excluded from
   * `added` and never cleared here, while other newly added synthetic bits
   * (such as Knautilus $04 or a Pacifica hut's $80) are still stripped. */
  if (added == 0u)
    return;
  uint8_t clear_mask = added;
  /* If the stage/boss genuinely gained cleared bit $02 during the frame, keep
   * its unlocked bit $01 so a beaten level remains visible if the toggle is
   * later turned off. */
  if ((*byte_ptr & 0x02u) != 0u)
    clear_mask = (uint8_t)(clear_mask & (uint8_t)~0x01u);
  *byte_ptr = (uint8_t)(*byte_ptr & (uint8_t)~clear_mask);
}

bool Dkc3UnlockAllEnabledFromEnv(const char *env_value) {
  return env_value != NULL && env_value[0] != '\0' &&
         !(env_value[0] == '0' && env_value[1] == '\0');
}

bool Dkc3UnlockAllSceneEligible(uint32_t main_loop_vector, uint16_t scene_id) {
  if (main_loop_vector == kDkc3UnlockAllMainLoopOverworldInit ||
      main_loop_vector == kDkc3UnlockAllMainLoopOverworld ||
      main_loop_vector == kDkc3UnlockAllMainLoopFunky)
    return true;
  if (main_loop_vector == kDkc3UnlockAllMainLoopHutInit &&
      (scene_id & 0x00FFu) == kDkc3UnlockAllSceneFunky)
    return true;
  return false;
}

void Dkc3UnlockAllBeginFrame(Dkc3UnlockAllFrameOverlay *overlay, uint8_t *wram,
                             size_t wram_size, bool enabled,
                             bool pacifica_enabled) {
  if (!overlay)
    return;
  memset(overlay, 0, sizeof *overlay);
  if (!enabled || !wram || wram_size < kDkc3UnlockAllMinWramSize)
    return;

  const uint32_t main_loop = Read24(wram, kDkc3UnlockAllMainLoopVectorAddr);
  const uint16_t scene_id = Read16(wram, kDkc3UnlockAllSceneIdAddr);
  if (!Dkc3UnlockAllSceneEligible(main_loop, scene_id))
    return;

  overlay->active = true;

  /* Funky's Rentals vehicle unlock bits ($0611 bits $3C00 -> $0612 $3C). */
  overlay->vehicle_high_added =
      ApplyBits(&wram[kDkc3UnlockAllVehicleFlagsAddr + 1u],
                kDkc3UnlockAllVehicleHighMask);

  const bool is_overworld =
      (main_loop == kDkc3UnlockAllMainLoopOverworldInit ||
       main_loop == kDkc3UnlockAllMainLoopOverworld);
  if (!is_overworld)
    return;

  /* Overworld world-state event flags ($05FD: W3 waterfall, W8 Knautilus,
   * Main Map Kaos Kore cliff). */
  overlay->event_low_added =
      ApplyBits(&wram[kDkc3UnlockAllEventFlagsAddr],
                kDkc3UnlockAllEventLowMask);
  overlay->event_high_added =
      ApplyBits(&wram[kDkc3UnlockAllEventFlagsAddr + 1u],
                kDkc3UnlockAllEventHighMask);

  /* Boomer's paid-bomb count ($05FF) for Krematoa stages 1..5. */
  const uint16_t boomer_count = Read16(wram, kDkc3UnlockAllBoomerCountAddr);
  if (boomer_count < kDkc3UnlockAllBoomerTarget) {
    overlay->boomer_overridden = true;
    overlay->saved_boomer_count = boomer_count;
    Write16(wram, kDkc3UnlockAllBoomerCountAddr, kDkc3UnlockAllBoomerTarget);
  }

  /* Vanilla overworld worlds, stages, bosses, cabins, caves, Swanky/Wrinkly. */
  for (uint16_t i = 0; i < kDkc3UnlockAllVanillaCount; i++) {
    const uint16_t addr = (uint16_t)(kDkc3UnlockAllVanillaStart + i);
    const uint8_t mask = VanillaProgressMask(addr);
    if (mask != 0u)
      overlay->vanilla_added[i] = ApplyBits(&wram[addr], mask);
  }

  /* Vanilla Main Map init ($B4:C9A0) requires Razor Ridge cleared ($0694 & 2)
   * to patch the open Kaos Kore cliff and clear collision ($7E:86D7..$86DB).
   * Pulse bit 1 only on this single init frame and strip it right after. */
  const uint16_t world = Read16(wram, kDkc3UnlockAllWorldAddr);
  if (!pacifica_enabled &&
      main_loop == kDkc3UnlockAllMainLoopOverworldInit && world == 0u) {
    if ((wram[kDkc3UnlockAllRazorRidgeWorldAddr] & 0x02u) == 0u) {
      wram[kDkc3UnlockAllRazorRidgeWorldAddr] =
          (uint8_t)(wram[kDkc3UnlockAllRazorRidgeWorldAddr] | 0x02u);
      overlay->kaoskore_init_pulse_added = true;
    }
  }

  /* Project: Pacifica World 9 progress block ($06B0..$06B9). */
  if (pacifica_enabled) {
    overlay->pacifica_applied = true;
    for (uint16_t i = 0; i < kDkc3UnlockAllPacificaCount; i++) {
      const uint16_t addr = (uint16_t)(kDkc3UnlockAllPacificaStart + i);
      overlay->pacifica_added[i] =
          ApplyBits(&wram[addr], PacificaProgressMask(addr));
    }
  }

  /* Submap walk-past-unbeaten-stage cache ($1C65 bit $02 at $B4:B84B). Only
   * overlaid during the overworld main loop ($B4:B179). */
  if (main_loop == kDkc3UnlockAllMainLoopOverworld) {
    if ((wram[kDkc3UnlockAllWalkProgressAddr] & 0x02u) == 0u) {
      wram[kDkc3UnlockAllWalkProgressAddr] =
          (uint8_t)(wram[kDkc3UnlockAllWalkProgressAddr] | 0x02u);
      overlay->walk_bit_added = true;
      overlay->walk_after_value = wram[kDkc3UnlockAllWalkProgressAddr];
    }
  }
}

void Dkc3UnlockAllEndFrame(Dkc3UnlockAllFrameOverlay *overlay, uint8_t *wram,
                           size_t wram_size) {
  if (!overlay || !overlay->active)
    return;
  if (wram && wram_size >= kDkc3UnlockAllMinWramSize) {
    /* Strip the single-frame Kaos Kore pulse on $0694 BEFORE stripping
     * vanilla_added[] so bit $02 does not look like a genuine clear. */
    if (overlay->kaoskore_init_pulse_added) {
      wram[kDkc3UnlockAllRazorRidgeWorldAddr] =
          (uint8_t)(wram[kDkc3UnlockAllRazorRidgeWorldAddr] & (uint8_t)~0x02u);
    }

    if (overlay->walk_bit_added &&
        wram[kDkc3UnlockAllWalkProgressAddr] == overlay->walk_after_value) {
      wram[kDkc3UnlockAllWalkProgressAddr] =
          (uint8_t)(wram[kDkc3UnlockAllWalkProgressAddr] & (uint8_t)~0x02u);
    }

    if (overlay->pacifica_applied) {
      for (uint16_t i = 0; i < kDkc3UnlockAllPacificaCount; i++) {
        const uint16_t addr = (uint16_t)(kDkc3UnlockAllPacificaStart + i);
        StripProgressByte(&wram[addr], overlay->pacifica_added[i]);
      }
    }

    for (uint16_t i = 0; i < kDkc3UnlockAllVanillaCount; i++) {
      const uint16_t addr = (uint16_t)(kDkc3UnlockAllVanillaStart + i);
      StripProgressByte(&wram[addr], overlay->vanilla_added[i]);
    }

    if (overlay->boomer_overridden &&
        Read16(wram, kDkc3UnlockAllBoomerCountAddr) ==
            kDkc3UnlockAllBoomerTarget) {
      Write16(wram, kDkc3UnlockAllBoomerCountAddr, overlay->saved_boomer_count);
    }

    if (overlay->event_low_added != 0u) {
      wram[kDkc3UnlockAllEventFlagsAddr] =
          (uint8_t)(wram[kDkc3UnlockAllEventFlagsAddr] &
                    (uint8_t)~overlay->event_low_added);
    }
    if (overlay->event_high_added != 0u) {
      wram[kDkc3UnlockAllEventFlagsAddr + 1u] =
          (uint8_t)(wram[kDkc3UnlockAllEventFlagsAddr + 1u] &
                    (uint8_t)~overlay->event_high_added);
    }
    if (overlay->vehicle_high_added != 0u) {
      wram[kDkc3UnlockAllVehicleFlagsAddr + 1u] =
          (uint8_t)(wram[kDkc3UnlockAllVehicleFlagsAddr + 1u] &
                    (uint8_t)~overlay->vehicle_high_added);
    }
  }
  memset(overlay, 0, sizeof *overlay);
}

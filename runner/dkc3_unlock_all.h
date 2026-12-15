#ifndef DKC3_UNLOCK_ALL_H
#define DKC3_UNLOCK_ALL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Non-destructive overworld progression overlay for DKC3 USA (En,Fr) and
 * Project: Pacifica (World 9).
 *
 * Cartridge facts verified from the USA ROM (banks $80, $B2, $B4) and
 * Project: Pacifica (World 9 WRAM $06B0..$06BF):
 * - Direct-page $004E (24-bit) holds the active main-loop vector installed by
 *   $80:8003 before each frame yields at WAI:
 *     $B4:B087  overworld init (Main Map + all world submaps)
 *     $B4:B179  overworld main loop
 *     $B4:807B  hut init ($05E3 low byte $02 = Funky's Rentals, $00 = Wrinkly)
 *     $B4:813A  Funky's Rentals main loop
 * - $05E5 (16-bit) is the active world (0 = Northern Kremisphere Main Map,
 *   1..8 = vanilla Worlds 1..8, 9 = Project: Pacifica).
 * - $05FD (16-bit) holds overworld world-state event flags:
 *     $0002  Cotton-Top Cove waterfall open to Squirt's Showdown ($B4:C020)
 *     $0100  Krematoa erupted volcano + Knautilus risen ($B4:C36D)
 *     $0800  Kaos Kore cliff already exploded ($B4:C9A0)
 * - $05FF (16-bit) is Boomer's paid-bomb count (0..5), checked by $B4:BABF
 *   for Krematoa nodes 3..7 and indexed into a 6-byte table at $B2:DE3D.
 * - $0611 (16-bit) bits $0400/$0800/$1000/$2000 ($3C00) gate Motor Boat,
 *   Hover Craft, Turbo Ski, and Gyrocopter in Funky's Rentals ($B4:A372).
 * - $0633, $0635..$068C, $068F..$0696 hold vanilla node/world progress bytes
 *   (bit 0 = unlocked/enterable, bit 1 = cleared, bits 2..4 = bonus coins,
 *   bit 5 = DK Coin, bit 7 = hut/boss/cave marker). Completion % at $80:B18E
 *   counts cleared/bonus bits and ignores bit 0.
 * - $0656 (Knautilus) has bit 7 set at new game; bit 2 ($04) takes the early
 *   allow branch at $B4:BA89 so Krematoa Path 9 (Boomer's -> Knautilus) opens
 *   without exceeding $05FF = 5.
 * - $1C65 caches the occupied node's progress byte on the overworld; $B4:B84B
 *   tests bit 1 ($02) to permit walking past unbeaten stages. It is only
 *   overlaid during $B4:B179 (never inside Funky's, which reuses $1C65).
 * - In Project: Pacifica mode, $06B0..$06B7 hold World 9's Main Map flag,
 *   6 stages, and Barbos (bit 0 = unlocked); $06B8..$06B9 hold World 9
 *   Swanky's and Wrinkly's ($81 = hut + unlocked).
 *
 * The host applies this overlay immediately before an eligible CPU frame and
 * strips every synthetic bit immediately after the frame returns, so WRAM is
 * always authentic between frames (quick saves, rewind, KONG tracker, File
 * Select, levels, Wrinkly's Save Cave, and SRAM saves).
 */
enum {
  kDkc3UnlockAllMainLoopVectorAddr = 0x004Eu,
  kDkc3UnlockAllMainLoopOverworldInit = 0xB4B087u,
  kDkc3UnlockAllMainLoopOverworld = 0xB4B179u,
  kDkc3UnlockAllMainLoopHutInit = 0xB4807Bu,
  kDkc3UnlockAllMainLoopFunky = 0xB4813Au,

  kDkc3UnlockAllSceneIdAddr = 0x05E3u,
  kDkc3UnlockAllSceneFunky = 0x0002u,
  kDkc3UnlockAllWorldAddr = 0x05E5u,
  kDkc3UnlockAllEventFlagsAddr = 0x05FDu,
  kDkc3UnlockAllBoomerCountAddr = 0x05FFu,
  kDkc3UnlockAllVehicleFlagsAddr = 0x0611u,
  kDkc3UnlockAllWalkProgressAddr = 0x1C65u,

  kDkc3UnlockAllVanillaStart = 0x0633u,
  kDkc3UnlockAllVanillaEnd = 0x0696u,
  kDkc3UnlockAllVanillaCount =
      (kDkc3UnlockAllVanillaEnd - kDkc3UnlockAllVanillaStart) + 1u,
  kDkc3UnlockAllKnautilusAddr = 0x0656u,
  kDkc3UnlockAllRazorRidgeWorldAddr = 0x0694u,

  kDkc3UnlockAllPacificaStart = 0x06B0u,
  kDkc3UnlockAllPacificaEnd = 0x06B9u,
  kDkc3UnlockAllPacificaCount =
      (kDkc3UnlockAllPacificaEnd - kDkc3UnlockAllPacificaStart) + 1u,
  kDkc3UnlockAllPacificaSwankyAddr = 0x06B8u,
  kDkc3UnlockAllPacificaWrinklyAddr = 0x06B9u,

  kDkc3UnlockAllBoomerTarget = 5u,
  kDkc3UnlockAllEventLowMask = 0x02u,   /* $05FD bit $0002: W3 waterfall */
  kDkc3UnlockAllEventHighMask = 0x09u,  /* $05FD bits $0100 | $0800 */
  kDkc3UnlockAllVehicleHighMask = 0x3Cu, /* $0611 bits $3C00: all 4 vehicles */
  kDkc3UnlockAllMinWramSize = 0x1C67u,
};

typedef struct Dkc3UnlockAllFrameOverlay {
  bool active;
  bool pacifica_applied;
  bool kaoskore_init_pulse_added;
  bool boomer_overridden;
  bool walk_bit_added;
  uint8_t event_low_added;
  uint8_t event_high_added;
  uint8_t vehicle_high_added;
  uint8_t walk_after_value;
  uint16_t saved_boomer_count;
  uint8_t vanilla_added[kDkc3UnlockAllVanillaCount];
  uint8_t pacifica_added[kDkc3UnlockAllPacificaCount];
} Dkc3UnlockAllFrameOverlay;

/* Returns true only when env_value is non-NULL, non-empty, and not "0". */
bool Dkc3UnlockAllEnabledFromEnv(const char *env_value);

/* Returns true only when the upcoming frame runs the overworld or Funky's
 * Rentals (never levels, Wrinkly's Save Cave, Brothers Bear, or File Select). */
bool Dkc3UnlockAllSceneEligible(uint32_t main_loop_vector, uint16_t scene_id);

/* Applies the non-destructive synthetic unlock overlay to `wram` for one
 * eligible frame when `enabled` is true. Records only bits that transitioned
 * 0 -> 1 so Dkc3UnlockAllStripFrame restores real WRAM cleanly. */
void Dkc3UnlockAllBeginFrame(Dkc3UnlockAllFrameOverlay *overlay, uint8_t *wram,
                             size_t wram_size, bool enabled,
                             bool pacifica_enabled);

/* Strips every synthetic bit added by Dkc3UnlockAllBeginFrame while preserving
 * all genuine progress written during the frame (including bit 0 on any stage
 * that genuinely gained cleared bit 1 during the frame). Safe to call even
 * when `overlay->active` is false. */
void Dkc3UnlockAllEndFrame(Dkc3UnlockAllFrameOverlay *overlay, uint8_t *wram,
                           size_t wram_size);

#ifdef __cplusplus
}
#endif

#endif

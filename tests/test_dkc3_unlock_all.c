#include "dkc3_unlock_all.h"

#include <stdio.h>
#include <string.h>

static int s_failures;

static void Check(int condition, const char *message) {
  if (!condition) {
    fprintf(stderr, "FAIL: %s\n", message);
    s_failures++;
  }
}

static void SetVector(uint8_t *wram, uint32_t vec24) {
  wram[kDkc3UnlockAllMainLoopVectorAddr] = (uint8_t)(vec24 & 0xFFu);
  wram[kDkc3UnlockAllMainLoopVectorAddr + 1u] = (uint8_t)((vec24 >> 8) & 0xFFu);
  wram[kDkc3UnlockAllMainLoopVectorAddr + 2u] = (uint8_t)((vec24 >> 16) & 0xFFu);
}

static void Set16(uint8_t *wram, uint16_t addr, uint16_t val) {
  wram[addr] = (uint8_t)(val & 0xFFu);
  wram[(uint16_t)(addr + 1u)] = (uint8_t)((val >> 8) & 0xFFu);
}

static uint16_t Get16(const uint8_t *wram, uint16_t addr) {
  return (uint16_t)((uint16_t)wram[addr] |
                    ((uint16_t)wram[(uint16_t)(addr + 1u)] << 8));
}

int main(void) {
  Check(!Dkc3UnlockAllEnabledFromEnv(NULL), "NULL env enables");
  Check(!Dkc3UnlockAllEnabledFromEnv(""), "empty env enables");
  Check(!Dkc3UnlockAllEnabledFromEnv("0"), "\"0\" env enables");
  Check(Dkc3UnlockAllEnabledFromEnv("1"), "\"1\" env does not enable");
  Check(Dkc3UnlockAllEnabledFromEnv("true"), "\"true\" env does not enable");

  /* Scene eligibility: overworld and Funky's Rentals only. */
  Check(Dkc3UnlockAllSceneEligible(kDkc3UnlockAllMainLoopOverworldInit, 0u),
        "overworld init not eligible");
  Check(Dkc3UnlockAllSceneEligible(kDkc3UnlockAllMainLoopOverworld, 0u),
        "overworld main loop not eligible");
  Check(Dkc3UnlockAllSceneEligible(kDkc3UnlockAllMainLoopFunky, 0x0002u),
        "Funky main loop not eligible");
  Check(Dkc3UnlockAllSceneEligible(kDkc3UnlockAllMainLoopHutInit, 0x8002u),
        "Funky init with high flag bit not eligible");
  Check(!Dkc3UnlockAllSceneEligible(kDkc3UnlockAllMainLoopHutInit, 0x0000u),
        "Wrinkly init unexpectedly eligible");
  Check(!Dkc3UnlockAllSceneEligible(0xB49930u, 0x0000u),
        "Wrinkly main loop unexpectedly eligible");
  Check(!Dkc3UnlockAllSceneEligible(0xB38076u, 0x0000u),
        "level gameplay unexpectedly eligible");
  Check(!Dkc3UnlockAllSceneEligible(0x80803Fu, 0x0000u),
        "file select unexpectedly eligible");
  Check(!Dkc3UnlockAllSceneEligible(0xB4874Eu, 0x0004u),
        "Brothers Bear unexpectedly eligible");
  Check(!Dkc3UnlockAllSceneEligible(0xB48D82u, 0x000Au),
        "Boomer unexpectedly eligible");

  uint8_t wram[0x2000u];
  uint8_t baseline[0x2000u];
  Dkc3UnlockAllFrameOverlay overlay;

  /* Disabled is a strict no-op even on the overworld. */
  memset(wram, 0, sizeof wram);
  SetVector(wram, kDkc3UnlockAllMainLoopOverworld);
  memcpy(baseline, wram, sizeof wram);
  Dkc3UnlockAllBeginFrame(&overlay, wram, sizeof wram, false, false);
  Check(!overlay.active, "disabled overlay became active");
  Check(memcmp(wram, baseline, sizeof wram) == 0,
        "disabled overlay modified WRAM");
  Dkc3UnlockAllEndFrame(&overlay, wram, sizeof wram);
  Check(memcmp(wram, baseline, sizeof wram) == 0,
        "disabled strip modified WRAM");

  /* Ineligible scene (Wrinkly's Save Cave) is untouched even when enabled. */
  memset(wram, 0, sizeof wram);
  SetVector(wram, 0xB49930u);
  memcpy(baseline, wram, sizeof wram);
  Dkc3UnlockAllBeginFrame(&overlay, wram, sizeof wram, true, true);
  Check(!overlay.active, "Wrinkly scene activated overlay");
  Check(memcmp(wram, baseline, sizeof wram) == 0,
        "Wrinkly scene modified WRAM");

  /* Vanilla Main Map init: unlocks worlds 1-8, stages, bosses, caves,
   * Funky vehicles, Boomer 5, event flags, and single-frame Kaos Kore pulse;
   * leaves unused slots and Pacifica RAM untouched; restores byte-for-byte. */
  memset(wram, 0, sizeof wram);
  SetVector(wram, kDkc3UnlockAllMainLoopOverworldInit);
  Set16(wram, kDkc3UnlockAllWorldAddr, 0u);
  wram[0x0657u] = 0x3Fu; /* Lakeside Limbo genuinely 100% cleared */
  wram[0x068Fu] = 0x01u; /* World 1 already unlocked */
  Set16(wram, kDkc3UnlockAllVehicleFlagsAddr, 0x0400u); /* Motor Boat owned */
  Set16(wram, kDkc3UnlockAllBoomerCountAddr, 2u);
  wram[0x06B0u] = 0x00u; /* Pacifica RAM must stay untouched in vanilla */
  memcpy(baseline, wram, sizeof wram);

  Dkc3UnlockAllBeginFrame(&overlay, wram, sizeof wram, true, false);
  Check(overlay.active, "vanilla overworld init overlay not active");
  Check((wram[0x068Fu] & 0x01u) != 0u && (wram[0x0696u] & 0x01u) != 0u,
        "worlds 1-8 not opened");
  Check(wram[0x0694u] == 0x03u,
        "vanilla Main Map init missing single-frame Razor Ridge $02 pulse");
  Check(wram[0x0634u] == 0u && wram[0x068Du] == 0u && wram[0x068Eu] == 0u,
        "unused progress bytes were modified");
  Check(wram[0x0656u] == 0x05u, "Knautilus did not get $01|$04 unlock mask");
  Check(wram[0x067Eu] == 0x01u, "Rocket Rush did not unlock without clear bit");
  Check(Get16(wram, kDkc3UnlockAllVehicleFlagsAddr) == 0x3C00u,
        "Funky vehicle flags did not open all 4 vehicles");
  Check(Get16(wram, kDkc3UnlockAllEventFlagsAddr) == 0x0902u,
        "event flags did not open W3/W7/W8 gates");
  Check(Get16(wram, kDkc3UnlockAllBoomerCountAddr) == 5u,
        "Boomer count not raised to 5");
  Check(wram[0x06B0u] == 0u && wram[0x06B9u] == 0u,
        "vanilla mode touched Pacifica WRAM");
  Check(wram[kDkc3UnlockAllWalkProgressAddr] == 0u,
        "overworld init unexpectedly modified $1C65");

  Dkc3UnlockAllEndFrame(&overlay, wram, sizeof wram);
  Check(!overlay.active, "overlay stayed active after end frame");
  Check(memcmp(wram, baseline, sizeof wram) == 0,
        "vanilla Main Map init did not restore WRAM byte-for-byte");

  /* Overworld main loop: overlays $1C65 bit $02 without pulsing $0694 bit $02,
   * and preserves genuine clears written during the frame. */
  memset(wram, 0, sizeof wram);
  SetVector(wram, kDkc3UnlockAllMainLoopOverworld);
  wram[kDkc3UnlockAllWalkProgressAddr] = 0x01u;
  memcpy(baseline, wram, sizeof wram);

  Dkc3UnlockAllBeginFrame(&overlay, wram, sizeof wram, true, false);
  Check(wram[kDkc3UnlockAllWalkProgressAddr] == 0x03u,
        "overworld loop did not set $1C65 walk bit $02");
  Check(wram[0x0694u] == 0x01u,
        "overworld loop pulsed $0694 clear bit outside Main Map init");
  /* Simulate player legitimately clearing K3 stage $0673 with all bonuses. */
  wram[0x0673u] |= 0x3Eu;
  Dkc3UnlockAllEndFrame(&overlay, wram, sizeof wram);
  Check(wram[0x0673u] == 0x3Fu,
        "genuinely cleared stage lost unlocked/clear bits on strip");
  Check(wram[0x0674u] == 0x00u,
        "unbeaten stage retained synthetic unlock bit on strip");
  Check(wram[kDkc3UnlockAllWalkProgressAddr] == 0x01u,
        "$1C65 walk bit not restored cleanly");

  /* A genuinely unlocked-but-uncleared stage ($01) is never stripped. */
  memset(wram, 0, sizeof wram);
  SetVector(wram, kDkc3UnlockAllMainLoopOverworld);
  wram[0x0675u] = 0x01u;
  Dkc3UnlockAllBeginFrame(&overlay, wram, sizeof wram, true, false);
  Dkc3UnlockAllEndFrame(&overlay, wram, sizeof wram);
  Check(wram[0x0675u] == 0x01u,
        "genuinely unlocked-but-uncleared stage lost bit 0 on strip");

  /* If $B4:B892 overwrote $1C65 with a genuinely cleared node ($03), keep it. */
  memset(wram, 0, sizeof wram);
  SetVector(wram, kDkc3UnlockAllMainLoopOverworld);
  wram[kDkc3UnlockAllWalkProgressAddr] = 0x01u;
  Dkc3UnlockAllBeginFrame(&overlay, wram, sizeof wram, true, false);
  wram[kDkc3UnlockAllWalkProgressAddr] = 0x3Fu; /* arrived at 100% node */
  Dkc3UnlockAllEndFrame(&overlay, wram, sizeof wram);
  Check(wram[kDkc3UnlockAllWalkProgressAddr] == 0x3Fu,
        "arrived cleared node $1C65 was corrupted on strip");

  /* Funky's Rentals: only vehicle flags overlaid; $1C65 timer untouched! */
  memset(wram, 0, sizeof wram);
  SetVector(wram, kDkc3UnlockAllMainLoopFunky);
  Set16(wram, kDkc3UnlockAllVehicleFlagsAddr, 0x0400u);
  wram[kDkc3UnlockAllWalkProgressAddr] = 0x11u;
  memcpy(baseline, wram, sizeof wram);

  Dkc3UnlockAllBeginFrame(&overlay, wram, sizeof wram, true, true);
  Check(overlay.active, "Funky loop overlay not active");
  Check(Get16(wram, kDkc3UnlockAllVehicleFlagsAddr) == 0x3C00u,
        "Funky loop did not unlock all vehicles");
  Check(wram[kDkc3UnlockAllWalkProgressAddr] == 0x11u,
        "Funky loop corrupted $1C65 menu timer");
  Check(wram[0x068Fu] == 0u && wram[0x06B0u] == 0u,
        "Funky loop unnecessarily modified map progress bytes");
  Dkc3UnlockAllEndFrame(&overlay, wram, sizeof wram);
  Check(memcmp(wram, baseline, sizeof wram) == 0,
        "Funky loop did not restore WRAM byte-for-byte");

  /* Project: Pacifica World 9 overlay + clean restore preserving $10 bits. */
  memset(wram, 0, sizeof wram);
  SetVector(wram, kDkc3UnlockAllMainLoopOverworldInit);
  Set16(wram, kDkc3UnlockAllWorldAddr, 0u);
  wram[0x06B1u] = 0x10u; /* Pacifica 2-bonus marker bit */
  wram[0x06B2u] = 0x10u;
  memcpy(baseline, wram, sizeof wram);

  Dkc3UnlockAllBeginFrame(&overlay, wram, sizeof wram, true, true);
  Check(wram[0x0694u] == 0x01u,
        "Pacifica Main Map init should use $05FD $0800 instead of $0694 $02");
  Check((Get16(wram, kDkc3UnlockAllEventFlagsAddr) & 0x0800u) != 0u,
        "Pacifica Main Map init did not set $05FD $0800");
  Check(wram[0x06B0u] == 0x01u, "Pacifica World 9 Main Map flag not unlocked");
  Check(wram[0x06B1u] == 0x11u && wram[0x06B7u] == 0x01u,
        "Pacifica stages/Barbos not unlocked");
  Check(wram[0x06B8u] == 0x81u && wram[0x06B9u] == 0x81u,
        "Pacifica Swanky/Wrinkly did not get $81 hut+unlock mask");
  Dkc3UnlockAllEndFrame(&overlay, wram, sizeof wram);
  Check(memcmp(wram, baseline, sizeof wram) == 0,
        "Pacifica overlay did not restore WRAM byte-for-byte");

  if (s_failures == 0) printf("dkc3_unlock_all: all checks passed\n");
  return s_failures == 0 ? 0 : 1;
}

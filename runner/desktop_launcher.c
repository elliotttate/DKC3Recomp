#include "desktop_launcher.h"

#include "dkc3_pacifica.h"
#include "dkc3_video.h"
#include "launcher_profile.h"

#include <SDL.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#define DKC3_LAUNCHER_MKDIR(path) _mkdir(path)
#else
#include <sys/stat.h>
#define DKC3_LAUNCHER_MKDIR(path) mkdir(path, 0755)
#endif

#ifndef DKC3_RELEASE_VERSION
#define DKC3_RELEASE_VERSION "dev"
#endif

enum { kDkc3AudioRate = 32040 };
enum {
  kDkc3BindingUp = 0,
  kDkc3BindingDown,
  kDkc3BindingLeft,
  kDkc3BindingRight,
  kDkc3BindingA,
  kDkc3BindingB,
  kDkc3BindingX,
  kDkc3BindingY,
  kDkc3BindingL,
  kDkc3BindingR,
  kDkc3BindingStart,
  kDkc3BindingSelect,
  kDkc3BindingCount,
};
enum {
  kDkc3AssistRewind = 0,
  kDkc3AssistFastForward,
  kDkc3AssistSaveState,
  kDkc3AssistLoadState,
  kDkc3AssistCount,
};

static char s_assets_path[4096] = "assets";

static int ClampInt(int value, int minimum, int maximum) {
  if (value < minimum) return minimum;
  if (value > maximum) return maximum;
  return value;
}

/* The widescreen edge policy is DKC3-specific presentation state persisted
 * beside the shared launcher settings. */
static int s_widescreen_edge = kDkc3VideoEdgeGlide;
static int s_upscaler = 0;
static int s_reconstruct_mode = 3;
static int s_reconstruct_strength = 100;
static int s_reconstruct_softness = 50;
static int s_reconstruct_shading = 60;
static int s_haptics_enabled = 1;
static int s_kong_badges = 1;
static int s_pause_crate_spawn = 0;
static int s_show_hidden_objects = 0;
static int s_unlock_all_levels = 0;

int Dkc3LauncherUpscaler(void) { return s_upscaler; }
void Dkc3LauncherSetUpscaler(int upscaler) {
  s_upscaler = ClampInt(upscaler, 0, 2);
}
int Dkc3LauncherReconstructMode(void) { return s_reconstruct_mode; }
void Dkc3LauncherSetReconstructMode(int mode) {
  s_reconstruct_mode = ClampInt(mode, 0, 4);
}
int Dkc3LauncherReconstructStrength(void) { return s_reconstruct_strength; }
void Dkc3LauncherSetReconstructStrength(int percent) {
  s_reconstruct_strength = ClampInt(percent, 0, 100);
}
int Dkc3LauncherReconstructSoftness(void) { return s_reconstruct_softness; }
void Dkc3LauncherSetReconstructSoftness(int percent) {
  s_reconstruct_softness = ClampInt(percent, 0, 100);
}
int Dkc3LauncherReconstructShading(void) { return s_reconstruct_shading; }
void Dkc3LauncherSetReconstructShading(int percent) {
  s_reconstruct_shading = ClampInt(percent, 0, 100);
}
int Dkc3LauncherHaptics(void) { return s_haptics_enabled; }
void Dkc3LauncherSetHaptics(int enabled) {
  s_haptics_enabled = enabled != 0;
}
int Dkc3LauncherKongBadges(void) { return s_kong_badges; }
void Dkc3LauncherSetKongBadges(int enabled) {
  s_kong_badges = enabled != 0;
}
int Dkc3LauncherPauseCrateSpawn(void) { return s_pause_crate_spawn; }
void Dkc3LauncherSetPauseCrateSpawn(int enabled) {
  s_pause_crate_spawn = enabled != 0;
}
int Dkc3LauncherShowHiddenObjects(void) { return s_show_hidden_objects; }
void Dkc3LauncherSetShowHiddenObjects(int enabled) {
  s_show_hidden_objects = enabled != 0;
}
int Dkc3LauncherUnlockAllLevels(void) { return s_unlock_all_levels; }
void Dkc3LauncherSetUnlockAllLevels(int enabled) {
  s_unlock_all_levels = enabled != 0;
}

int Dkc3LauncherWidescreenEdge(void) {
  return s_widescreen_edge;
}

void Dkc3LauncherSetWidescreenEdge(int policy) {
  s_widescreen_edge = ClampInt(policy, kDkc3VideoEdgeReflect,
                               kDkc3VideoEdgePolicyCount - 1);
}

void Dkc3LauncherSettingsDefault(RecompLauncherCSettings *settings) {
  if (!settings) return;
  memset(settings, 0, sizeof *settings);
  settings->output_method = 1;
  settings->window_scale = 3;
  settings->linear_filter = 0;
  settings->renderer = 1;
  settings->texture_filter = 0;
  settings->screen_kind = 0;
  settings->widescreen = 0;
#ifdef __APPLE__
  /* The Mac's 16:10 panel; the native and 16:9 presentations stay a menu
   * choice away. */
  settings->aspect_index = kDkc3VideoAspect16x10;
#else
  settings->aspect_index = kDkc3VideoAspectNative;
#endif
  settings->enable_audio = 1;
  settings->audio_freq = kDkc3AudioRate;
  settings->volume = 100;
  settings->player_src[0] = 1;
  settings->player_src[1] = 2;
  settings->deadzone[0] = 24;
  settings->deadzone[1] = 24;
  settings->skip_launcher = 0;
  settings->assist_tools = 0;
  settings->rom_patch_enabled = 0;
  settings->rom_patch_path[0] = '\0';
  settings->rom_patch_source_path[0] = '\0';
  const int keyboard[kDkc3BindingCount] = {
      SDL_SCANCODE_UP, SDL_SCANCODE_DOWN, SDL_SCANCODE_LEFT,
      SDL_SCANCODE_RIGHT, SDL_SCANCODE_X, SDL_SCANCODE_Z,
      SDL_SCANCODE_S, SDL_SCANCODE_A, SDL_SCANCODE_Q, SDL_SCANCODE_W,
      SDL_SCANCODE_RETURN, SDL_SCANCODE_RSHIFT,
  };
  const int gamepad[kDkc3BindingCount] = {
      RECOMP_LAUNCHER_PAD_BUTTON(SDL_CONTROLLER_BUTTON_DPAD_UP),
      RECOMP_LAUNCHER_PAD_BUTTON(SDL_CONTROLLER_BUTTON_DPAD_DOWN),
      RECOMP_LAUNCHER_PAD_BUTTON(SDL_CONTROLLER_BUTTON_DPAD_LEFT),
      RECOMP_LAUNCHER_PAD_BUTTON(SDL_CONTROLLER_BUTTON_DPAD_RIGHT),
      RECOMP_LAUNCHER_PAD_BUTTON(SDL_CONTROLLER_BUTTON_B),
      RECOMP_LAUNCHER_PAD_BUTTON(SDL_CONTROLLER_BUTTON_A),
      RECOMP_LAUNCHER_PAD_BUTTON(SDL_CONTROLLER_BUTTON_Y),
      RECOMP_LAUNCHER_PAD_BUTTON(SDL_CONTROLLER_BUTTON_X),
      RECOMP_LAUNCHER_PAD_BUTTON(SDL_CONTROLLER_BUTTON_LEFTSHOULDER),
      RECOMP_LAUNCHER_PAD_BUTTON(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER),
      RECOMP_LAUNCHER_PAD_BUTTON(SDL_CONTROLLER_BUTTON_START),
      RECOMP_LAUNCHER_PAD_BUTTON(SDL_CONTROLLER_BUTTON_BACK),
  };
  for (int player = 0; player < 2; player++) {
    memcpy(settings->player_key_bind[player], keyboard, sizeof keyboard);
    memcpy(settings->player_pad_bind[player], gamepad, sizeof gamepad);
  }
  settings->assist_key_bind[kDkc3AssistRewind] = SDL_SCANCODE_1;
  settings->assist_key_bind[kDkc3AssistFastForward] = SDL_SCANCODE_2;
  settings->assist_key_bind[kDkc3AssistSaveState] = SDL_SCANCODE_F5;
  settings->assist_key_bind[kDkc3AssistLoadState] = SDL_SCANCODE_F9;
  settings->assist_pad_bind[kDkc3AssistRewind] =
      RECOMP_LAUNCHER_PAD_AXIS(SDL_CONTROLLER_AXIS_TRIGGERLEFT, 1);
  settings->assist_pad_bind[kDkc3AssistFastForward] =
      RECOMP_LAUNCHER_PAD_AXIS(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 1);
}

void Dkc3LauncherSettingsLoad(RecompLauncherCSettings *settings) {
  if (!settings) return;
  FILE *file = fopen("launcher.cfg", "r");
  if (!file) return;
  bool saw_aspect_index = false;
  int legacy_widescreen = -1;
  char line[640];
  while (fgets(line, sizeof line, file)) {
    line[strcspn(line, "\r\n")] = '\0';
    if (strncmp(line, "RomPatchPath=", 13) == 0) {
      (void)snprintf(settings->rom_patch_path, sizeof settings->rom_patch_path,
                     "%s", line + 13);
      continue;
    }
    if (strncmp(line, "RomPatchSourcePath=", 19) == 0) {
      (void)snprintf(settings->rom_patch_source_path,
                     sizeof settings->rom_patch_source_path, "%s", line + 19);
      continue;
    }
    char key[48];
    int value = 0;
    if (sscanf(line, "%47[^=]=%d", key, &value) != 2) continue;
    if (strcmp(key, "WindowScale") == 0)
      settings->window_scale = ClampInt(value, 1, 4);
    else if (strcmp(key, "Fullscreen") == 0)
      settings->fullscreen = ClampInt(value, 0, 2);
    else if (strcmp(key, "Renderer") == 0)
      settings->renderer = ClampInt(value, 0, 1);
    else if (strcmp(key, "TextureFilter") == 0)
      settings->texture_filter = ClampInt(value, 0, 1);
    else if (strcmp(key, "LinearFilter") == 0) {
      settings->linear_filter = value != 0;
      settings->texture_filter = value != 0;
    } else if (strcmp(key, "ScreenKind") == 0)
      settings->screen_kind = ClampInt(value, 0, 3);
    else if (strcmp(key, "AspectIndex") == 0) {
      settings->aspect_index =
          ClampInt(value, kDkc3VideoAspectNative,
                   kDkc3VideoAspectCount - 1);
      saw_aspect_index = true;
    } else if (strcmp(key, "Widescreen") == 0)
      legacy_widescreen = value != 0;
    else if (strcmp(key, "WidescreenEdge") == 0)
      Dkc3LauncherSetWidescreenEdge(value);
    else if (strcmp(key, "Upscaler") == 0)
      Dkc3LauncherSetUpscaler(value);
    else if (strcmp(key, "ReconstructMode") == 0)
      Dkc3LauncherSetReconstructMode(value);
    else if (strcmp(key, "ReconstructStrength") == 0)
      Dkc3LauncherSetReconstructStrength(value);
    else if (strcmp(key, "ReconstructSoftness") == 0)
      Dkc3LauncherSetReconstructSoftness(value);
    else if (strcmp(key, "ReconstructShading") == 0)
      Dkc3LauncherSetReconstructShading(value);
    else if (strcmp(key, "HapticsEnabled") == 0)
      Dkc3LauncherSetHaptics(value);
    else if (strcmp(key, "KongBadges") == 0)
      Dkc3LauncherSetKongBadges(value);
    else if (strcmp(key, "PauseCrateSpawn") == 0)
      Dkc3LauncherSetPauseCrateSpawn(value);
    else if (strcmp(key, "ShowHiddenObjects") == 0)
      Dkc3LauncherSetShowHiddenObjects(value);
    else if (strcmp(key, "UnlockAllLevels") == 0)
      Dkc3LauncherSetUnlockAllLevels(value);
    else if (strcmp(key, "EnableAudio") == 0)
      settings->enable_audio = value != 0;
    else if (strcmp(key, "AudioFrequency") == 0)
      settings->audio_freq = ClampInt(value, 8000, 192000);
    else if (strcmp(key, "Volume") == 0)
      settings->volume = ClampInt(value, 0, 100);
    else if (strcmp(key, "Player1Source") == 0)
      settings->player_src[0] = ClampInt(value, 0, 2);
    else if (strcmp(key, "Player2Source") == 0)
      settings->player_src[1] = ClampInt(value, 0, 2);
    else if (strcmp(key, "Player1Deadzone") == 0)
      settings->deadzone[0] = ClampInt(value, 0, 100);
    else if (strcmp(key, "Player2Deadzone") == 0)
      settings->deadzone[1] = ClampInt(value, 0, 100);
    else if (strcmp(key, "SkipLauncher") == 0)
      settings->skip_launcher = value != 0;
    else if (strcmp(key, "AssistTools") == 0)
      settings->assist_tools = value != 0;
    else if (strcmp(key, "RomPatchEnabled") == 0)
      settings->rom_patch_enabled = value != 0;
    else {
      int player = 0;
      int binding = 0;
      if (sscanf(key, "Player%dKey%d", &player, &binding) == 2 &&
          player >= 1 && player <= 2 &&
          binding >= 0 && binding < RECOMP_LAUNCHER_MAX_BINDINGS) {
        settings->player_key_bind[player - 1][binding] =
            ClampInt(value, 0, 512);
      } else if (sscanf(key, "Player%dPad%d", &player, &binding) == 2 &&
                 player >= 1 && player <= 2 &&
                 binding >= 0 &&
                 binding < RECOMP_LAUNCHER_MAX_BINDINGS) {
        settings->player_pad_bind[player - 1][binding] =
            ClampInt(value, 0, 255);
      } else if (sscanf(key, "AssistKey%d", &binding) == 1 &&
                 binding >= 0 &&
                 binding < RECOMP_LAUNCHER_MAX_ASSIST_BINDINGS) {
        settings->assist_key_bind[binding] = ClampInt(value, 0, 512);
      } else if (sscanf(key, "AssistPad%d", &binding) == 1 &&
                 binding >= 0 &&
                 binding < RECOMP_LAUNCHER_MAX_ASSIST_BINDINGS) {
        settings->assist_pad_bind[binding] = ClampInt(value, 0, 255);
      }
    }
  }
  (void)fclose(file);
  if (!saw_aspect_index && legacy_widescreen >= 0)
    settings->aspect_index = legacy_widescreen
        ? kDkc3VideoAspect16x9 : kDkc3VideoAspectNative;
  settings->aspect_index =
      ClampInt(settings->aspect_index, kDkc3VideoAspectNative,
               kDkc3VideoAspectCount - 1);
  settings->widescreen =
      settings->aspect_index != kDkc3VideoAspectNative;
}

bool Dkc3LauncherSettingsSave(const RecompLauncherCSettings *settings) {
  if (!settings) return false;
  FILE *file = fopen("launcher.cfg", "w");
  if (!file) return false;
  bool ok = fprintf(file,
                    "WindowScale=%d\nFullscreen=%d\nRenderer=%d\n"
                    "TextureFilter=%d\nScreenKind=%d\nAspectIndex=%d\n"
                    "Widescreen=%d\n"
                    "WidescreenEdge=%d\n"
                    "Upscaler=%d\nReconstructMode=%d\n"
                    "ReconstructStrength=%d\n"
                    "ReconstructSoftness=%d\nReconstructShading=%d\n"
                    "HapticsEnabled=%d\n"
                    "KongBadges=%d\n"
                    "PauseCrateSpawn=%d\n"
                    "ShowHiddenObjects=%d\n"
                    "UnlockAllLevels=%d\n"
                    "EnableAudio=%d\n"
                    "AudioFrequency=%d\n"
                    "Volume=%d\nPlayer1Source=%d\nPlayer2Source=%d\n"
                    "Player1Deadzone=%d\nPlayer2Deadzone=%d\n"
                    "SkipLauncher=%d\nAssistTools=%d\n"
                    "RomPatchEnabled=%d\nRomPatchPath=%s\n",
                    ClampInt(settings->window_scale, 1, 4),
                    ClampInt(settings->fullscreen, 0, 2),
                    ClampInt(settings->renderer, 0, 1),
                    ClampInt(settings->texture_filter, 0, 1),
                    ClampInt(settings->screen_kind, 0, 3),
                    ClampInt(settings->aspect_index,
                             kDkc3VideoAspectNative,
                             kDkc3VideoAspectCount - 1),
                    ClampInt(settings->aspect_index,
                             kDkc3VideoAspectNative,
                             kDkc3VideoAspectCount - 1) !=
                        kDkc3VideoAspectNative,
                    s_widescreen_edge,
                    s_upscaler, s_reconstruct_mode, s_reconstruct_strength,
                    s_reconstruct_softness, s_reconstruct_shading,
                    s_haptics_enabled,
                    s_kong_badges,
                    s_pause_crate_spawn,
                    s_show_hidden_objects,
                    s_unlock_all_levels,
                    settings->enable_audio != 0,
                    ClampInt(settings->audio_freq, 8000, 192000),
                    ClampInt(settings->volume, 0, 100),
                    ClampInt(settings->player_src[0], 0, 2),
                    ClampInt(settings->player_src[1], 0, 2),
                    ClampInt(settings->deadzone[0], 0, 100),
                    ClampInt(settings->deadzone[1], 0, 100),
                    settings->skip_launcher != 0,
                    settings->assist_tools != 0,
                    settings->rom_patch_enabled != 0,
                    settings->rom_patch_path) > 0;
  for (int player = 0; ok && player < 2; player++) {
    for (int binding = 0; ok && binding < kDkc3BindingCount; binding++) {
      ok = fprintf(file, "Player%dKey%d=%d\nPlayer%dPad%d=%d\n",
                   player + 1, binding,
                   ClampInt(settings->player_key_bind[player][binding],
                            0, 512),
                   player + 1, binding,
                   ClampInt(settings->player_pad_bind[player][binding],
                            0, 255)) > 0;
    }
  }
  for (int action = 0; ok && action < kDkc3AssistCount; action++) {
    ok = fprintf(file, "AssistKey%d=%d\nAssistPad%d=%d\n",
                 action, ClampInt(settings->assist_key_bind[action], 0, 512),
                 action, ClampInt(settings->assist_pad_bind[action], 0, 255)) >
         0;
  }
  if (fclose(file) != 0) ok = false;
  return ok;
}

bool Dkc3LauncherReadRomCache(char *path, size_t capacity) {
  if (!path || capacity == 0) return false;
  path[0] = '\0';
  FILE *file = fopen("rom.cfg", "r");
  if (!file) return false;
  bool read = fgets(path, (int)capacity, file) != NULL;
  (void)fclose(file);
  if (!read) return false;
  path[strcspn(path, "\r\n")] = '\0';
  if (!path[0]) return false;
  file = fopen(path, "rb");
  if (!file) {
    path[0] = '\0';
    return false;
  }
  (void)fclose(file);
  return true;
}

bool Dkc3LauncherWriteRomCache(const char *path) {
  if (!path || !path[0]) return false;
  FILE *file = fopen("rom.cfg", "w");
  if (!file) return false;
  bool ok = fprintf(file, "%s\n", path) > 0;
  if (fclose(file) != 0) ok = false;
  return ok;
}

void Dkc3LauncherSetAssetsPath(const char *path) {
  if (!path || !path[0])
    path = "assets";
  (void)snprintf(s_assets_path, sizeof s_assets_path, "%s", path);
}

static void EnsurePatchCacheDirectory(void) {
  if (DKC3_LAUNCHER_MKDIR("saves") != 0 && errno != EEXIST)
    return;
  (void)DKC3_LAUNCHER_MKDIR(DKC3_PACIFICA_PATCH_CACHE_DIR);
}

int Dkc3LauncherRun(RecompLauncherCSettings *settings,
                    const char *initial_rom, char *selected_rom,
                    size_t selected_capacity,
                    const char *const *renderer_labels,
                    size_t renderer_count) {
  /* DKC3 USA (En,Fr), headerless. */
  static const uint8_t known_sha256[][32] = {{
      0x22, 0x77, 0xa2, 0xd8, 0xdd, 0xdb, 0x01, 0xfe,
      0x5c, 0xb0, 0xae, 0x9a, 0x0f, 0xa2, 0x25, 0xd4,
      0x2b, 0x3a, 0x11, 0xad, 0xcc, 0xae, 0xaf, 0xa1,
      0x8e, 0x3c, 0x33, 0x9b, 0x37, 0x94, 0xa3, 0x2b,
  }};
  static const char *const known_sha1_hex[] = {
      "d737e90d91dba8620fd5c2985eb6ff2cda7f23f9",
  };
  if (!settings || !selected_rom || selected_capacity == 0) return 1;
  EnsurePatchCacheDirectory();
  RecompLauncherCGameInfo game;
  RecompLauncherCSettings defaults;
  memset(&game, 0, sizeof game);
  Dkc3LauncherSettingsDefault(&defaults);
  (void)launcher_profile_apply("snes", &game);
  game.name = "Donkey Kong Country 3: Dixie Kong's Double Trouble!";
  game.region = "USA (En,Fr)";
  game.expected_crc = 0x448EEC19u;
  game.has_expected_crc = 1;
  game.known_sha256 = known_sha256;
  game.num_known_sha256 = sizeof known_sha256 / sizeof known_sha256[0];
  game.known_sha1_hex = known_sha1_hex;
  game.num_known_sha1 = sizeof known_sha1_hex / sizeof known_sha1_hex[0];
  game.widescreen_supported = 0;
  static const char *const aspect_labels[] = {
      "4:3 (Native)", "16:10 (Widescreen)", "16:9 (Widescreen)",
      "21:9 (Ultrawide)"};
  game.aspect_labels = aspect_labels;
  game.num_aspect_labels =
      (int)(sizeof aspect_labels / sizeof aspect_labels[0]);
  game.aspect_experimental = 1;
  game.aspect_setting_label = "Aspect ratio";
  game.aspect_setting_help =
      "Streamable gameplay extends to the selected width. Bounded and "
      "unsupported scenes remain centered rather than inventing side art.";
  game.has_renderer = renderer_labels && renderer_count > 1;
  game.has_texture_filter = 1;
  game.has_screen_kind = 1;
  game.renderer_labels = renderer_labels;
  game.num_renderers = (int)renderer_count;
  game.num_players = 2;
  game.sram_path =
      (settings->rom_patch_enabled && settings->rom_patch_path[0])
          ? DKC3_PACIFICA_SRAM_PATH
          : "saves/save.srm";
  /* recomp-ui's dashboard renders the top-right "Mods" button only when
   * game.mods is non-NULL under RECOMP_UI_ENABLE_MODS=1, while draw_mods()
   * displays the ROM Patch card and skips the package list when package
   * callbacks are NULL. */
  static const RecompLauncherCModProvider rom_patch_mods = {0};
  game.mods = &rom_patch_mods;
  game.rom_patch_supported = 1;
  game.rom_patch_cache_dir = DKC3_PACIFICA_PATCH_CACHE_DIR;
  game.rom_patch_note =
      "Optional gameplay expansion (disabled by default): import a "
      "Project: Pacifica .bps/.ips patch for a new game to add World 9 "
      "(Pacifica) with rebalanced progression and isolated saves under "
      "saves/pacifica/. Vanilla saves remain untouched.";
  game.hide_rebind = 0;
  game.settings_bindings = 1;
  game.has_assist_tools = 1;
  game.assist_tools_note =
      "Enables rewind, fast-forward, and five file save-state slots. "
      "The game window discloses when this optional mode is active.";
  static const char *const assist_labels[kDkc3AssistCount] = {
      "Rewind", "Fast-forward", "Save state", "Load state",
  };
  game.assist_binding_labels = assist_labels;
  game.assist_binding_count = kDkc3AssistCount;
  game.credits_text =
      "Donkey Kong Country 3: Dixie Kong's Double Trouble!\n"
      "Original game developed by Rare and published by Nintendo.\n\n"
      "Native-port foundation\n"
      "DKC3Recomp, SNESrecomp, recomp-ui, and their contributors.\n\n"
      "The complete named original-game credits will be added from the "
      "curated list supplied by the project owner.";
  game.default_settings = &defaults;
  return recomp_launcher_run_window(
      DKC3_PRODUCT_TITLE, settings, &game, s_assets_path,
      initial_rom && initial_rom[0] ? initial_rom : NULL, selected_rom,
      selected_capacity);
}

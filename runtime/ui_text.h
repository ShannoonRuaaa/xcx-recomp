// Text the host shows the player (runtime/ui_text.c): one catalog, keyed by stable ids. The software keyboard reads it
// in the game's language (ui_text); the menu and the performance overlay read it in the menu language (menu_text).
#pragma once
#include <stddef.h>

typedef enum {
    // Software keyboard
    UI_SWKBD_TITLE,          // caption of the text-entry window
    UI_SWKBD_PROMPT,         // prompt when the game gives no header, guide or sub text
    UI_SWKBD_DEFAULT_NAME,   // text the entry starts with when the game gives none, so a controller can confirm it
    UI_SWKBD_OK,
    UI_SWKBD_CANCEL,
    UI_SWKBD_PAD_HINT,       // how a controller answers

    // Menu, tabs and bottom row. Each menu catalog covers every English ID.
    UI_MENU_FIRST,
    UI_MENU_TITLE = UI_MENU_FIRST,
    UI_MENU_TAB_DISPLAY, UI_MENU_TAB_GRAPHICS, UI_MENU_TAB_GAME, UI_MENU_TAB_SOUND, UI_MENU_TAB_CONTROLS,
    UI_MENU_TAB_ADVANCED,
    UI_MENU_CONTINUE, UI_MENU_QUIT,
    UI_MENU_STYLE, UI_MENU_STYLE_DESC, UI_MENU_STYLE_GAME, UI_MENU_STYLE_CLASSIC,   // Menu style (Game tab)
    UI_MENU_HINT_CHANGE, UI_MENU_HINT_BACK, UI_MENU_HINT_TABS,   // the F1 menu's button hints, after the game's
    UI_QUIT_CONFIRM, UI_QUIT_YES, UI_QUIT_NO,   // the Quit Game prompt (L+R+ZL+ZR held)
    // the prompt that asks which controller plays on which half of a split screen
    UI_PADS_TITLE, UI_PADS_TOP, UI_PADS_BOTTOM, UI_PADS_ASK_TOP, UI_PADS_ASK_BOTTOM, UI_PADS_KEYBOARD, UI_PADS_KEYS,
    UI_PADS_ADD, UI_PADS_USE, UI_PADS_CHOOSE, UI_PADS_CHOOSE_DESC, UI_PADS_ADD_FIRST, UI_PADS_TOP_ONLY,
    UI_COUCH_GROUP,   // group heading over the Game tab's two rows for a second player on this PC
    UI_COUCH_ADD, UI_COUCH_ADD_DESC, UI_COUCH_NO_SPLIT, UI_COUCH_IN_ROOM, UI_COUCH_THERE,
    UI_COUCH_FAILED, UI_COUCH_NO_START, UI_COUCH_REOPEN, UI_COUCH_REOPEN_DESC,   // Add a player on this PC
    UI_COUCH_OWN,     // the setting couch_player names the first player's own folder
    UI_COUCH_UPDATES, // the second game's Check for updates row
    UI_COUCH_FIXED,   // why a half of the split screen has no window size or display mode
    UI_DECK_DESKTOP_KEYS,   // the Steam Deck Desktop Layout tip (runtime/deck_keys.h)
    UI_MENU_ON, UI_MENU_OFF, UI_MENU_AUTO, UI_MENU_DEFAULT_MARK,      // "default" beside the default value
    UI_MENU_AFTER_RESTART,    // note on a setting that is read at start
    UI_MENU_SET_BY_ENV,       // note on a setting an environment variable fixes
    UI_MENU_SAVE_FAILED,
    UI_MENU_VERSION,          // "XCX Recomp %s, game %s": the port version and the game update, beside the title

    // Display and Graphics
    UI_MENU_FULLSCREEN, UI_MENU_FULLSCREEN_DESC, UI_MENU_MODE_WINDOW, UI_MENU_MODE_BORDERLESS, UI_MENU_MODE_FULLSCREEN,
    UI_MENU_WINDOW_SIZE, UI_MENU_WINDOW_SIZE_DESC, UI_MENU_WINDOW_SIZE_CUSTOM,
    UI_MENU_PRESENT, UI_MENU_PRESENT_DESC, UI_MENU_PRESENT_MAILBOX, UI_MENU_PRESENT_VSYNC, UI_MENU_PRESENT_IMMEDIATE,
    UI_MENU_PRESENT_IN_USE,   // "in use: %s" under the value when the swapchain got another mode than the setting
    UI_MENU_GPU, UI_MENU_GPU_DESC, UI_MENU_GPU_AUTO,
    UI_MENU_PERF_OVERLAY, UI_MENU_PERF_OVERLAY_DESC, UI_MENU_PERF_OFF, UI_MENU_PERF_FPS, UI_MENU_PERF_FULL,
    UI_MENU_PERF_SCALE, UI_MENU_PERF_SCALE_DESC,
    UI_PERF_LINE_FPS,
    UI_MENU_PICTURE_GROUP,    // Display: group heading over Picture fit and Brightness
    UI_MENU_OVERLAY_GROUP,    // Display: group heading over the performance overlay row
    UI_MENU_QUALITY_GROUP,    // Graphics: group heading over console mode, render scale, upscaler, sharpness and
                              // texture filtering
    UI_MENU_OUTPUT_RES, UI_MENU_OUTPUT_RES_DESC,
    UI_MENU_RENDER_SCALE, UI_MENU_RENDER_SCALE_DESC, UI_MENU_RENDER_SCALE_GAME,
    UI_MENU_ANISO, UI_MENU_ANISO_DESC, UI_MENU_ANISO_GAME, UI_MENU_ANISO_2X, UI_MENU_ANISO_4X, UI_MENU_ANISO_8X,
    UI_MENU_ANISO_16X,
    UI_MENU_UPSCALER, UI_MENU_UPSCALER_DESC, UI_MENU_UPSCALER_FSR, UI_MENU_UPSCALER_BILINEAR, UI_MENU_UPSCALER_DLSS,
    UI_MENU_UPSCALER_FSR4, UI_MENU_UPSCALER_FSR3, UI_MENU_UPSCALER_RCAS,
    UI_MENU_UPSCALER_OFF_NGX, UI_MENU_UPSCALER_OFF_LIBRARY, UI_MENU_UPSCALER_OFF_FOREIGN, UI_MENU_UPSCALER_OFF_LOG,
    UI_MENU_PICTURE_FIT, UI_MENU_PICTURE_FIT_DESC, UI_MENU_PICTURE_FIT_KEEP, UI_MENU_PICTURE_FIT_STRETCH,
    UI_MENU_WORLD_GROUP,      // group heading over the world detail rows of the Graphics tab
    UI_MENU_EFFECTS_GROUP,    // group heading over the effect rows of the Graphics tab
    UI_MENU_RAIN_DROPLETS, UI_MENU_RAIN_DROPLETS_DESC,
    UI_MENU_AO, UI_MENU_AO_DESC, UI_MENU_AO_ORIGINAL, UI_MENU_AO_LIGHT, UI_MENU_AO_MEDIUM, UI_MENU_AO_STRONG, UI_MENU_AO_RAY,   // Effects: Ambient occlusion (Original / Light / Medium / Strong / Screen-space rays)
    UI_MENU_BLOOM, UI_MENU_BLOOM_DESC, UI_MENU_BLOOM_ORIGINAL, UI_MENU_BLOOM_SOFT, UI_MENU_BLOOM_STRONG, UI_MENU_BLOOM_INTENSE,   // Effects: Bloom (Off / Soft / Original / Strong / Intense)
    UI_MENU_BOKEH, UI_MENU_BOKEH_DESC, UI_MENU_BOKEH_HORIZON, UI_MENU_BOKEH_VISTA, UI_MENU_BOKEH_PORTRAIT,
    UI_MENU_BOKEH_SKY, UI_MENU_BOKEH_SKY_DESC, UI_MENU_BOKEH_SKY_SHARP, UI_MENU_BOKEH_SKY_SOFT,
    UI_MENU_BOKEH_CLOUDS, UI_MENU_BOKEH_CLOUDS_DESC, UI_MENU_BOKEH_CLOUDS_SHARP, UI_MENU_BOKEH_CLOUDS_SOFT,
    UI_MENU_WATER_REFL, UI_MENU_WATER_REFL_DESC, UI_MENU_WATER_REFL_INLAND, UI_MENU_WATER_REFL_ALL,   // Effects: Water reflections (Off / Lakes and rivers / All water)
    UI_MENU_SIM_ONLINE_GROUP,  // group heading over the Game tab's simulated online rows
    UI_MENU_SIM_ONLINE, UI_MENU_SIM_ONLINE_DESC,   // the Online mode row
    UI_MENU_ONLINE_OFF, UI_MENU_ONLINE_SIMULATED, UI_MENU_ONLINE_COOP, UI_MENU_ONLINE_HYBRID, UI_MENU_ONLINE_SOON, UI_MENU_ONLINE_PENDING, UI_MENU_ONLINE_RESTART,
    UI_MENU_SIM_ACTIVITY, UI_MENU_SIM_ACTIVITY_DESC, UI_MENU_SIM_ACTIVITY_QUIET, UI_MENU_SIM_ACTIVITY_STEADY,
    UI_MENU_SIM_ACTIVITY_LIVELY, UI_MENU_SIM_ACTIVITY_OFF, UI_MENU_SIM_COOP_NOTE,
    UI_MENU_COOP_PLAYERS, UI_MENU_COOP_PLAYERS_DESC, UI_MENU_COOP_PLAYERS_NOTE,
    UI_MENU_GRASS, UI_MENU_GRASS_DESC, UI_MENU_GRASS_ORIGINAL, UI_MENU_GRASS_15, UI_MENU_GRASS_2, UI_MENU_GRASS_3,
    UI_MENU_GRASS_FAR, UI_MENU_GRASS_FAR_DESC, UI_MENU_GRASS_FAR_FULL, UI_MENU_GRASS_FAR_LIGHTER, UI_MENU_GRASS_FAR_ORIGINAL,
    UI_MENU_GRASS_BEND, UI_MENU_GRASS_BEND_DESC,
    UI_MENU_OBJECT_LOD, UI_MENU_OBJECT_LOD_DESC, UI_MENU_OBJECT_LOD_ORIGINAL,
    UI_MENU_OBJECT_LOD_STEP,   // "+%s m": one step of the object detail range, %s the metres
    UI_MENU_OBJECT_LOD_MODE, UI_MENU_OBJECT_LOD_MODE_DESC, UI_MENU_OBJECT_LOD_AUTO, UI_MENU_OBJECT_LOD_FIXED,
    UI_MENU_OBJECT_LOD_NOW,    // "now +%.0f m": the range Auto has in effect
    UI_MENU_CROWD, UI_MENU_CROWD_DESC, UI_MENU_CROWD_ORIGINAL,
    UI_MENU_CROWD_STEP,        // "%sx": one step of the crowd distance, %s the multiplier
    UI_MENU_SHARPNESS, UI_MENU_SHARPNESS_DESC, UI_MENU_SHARPNESS_BILINEAR,
    UI_MENU_BRIGHTNESS, UI_MENU_BRIGHTNESS_DESC,
    UI_MENU_HDR_GROUP,        // group heading over the HDR rows
    UI_MENU_HDR, UI_MENU_HDR_DESC, UI_MENU_HDR_PEAK, UI_MENU_HDR_PEAK_DESC, UI_MENU_HDR_GAME, UI_MENU_HDR_GAME_DESC,
    UI_MENU_HDR_UI, UI_MENU_HDR_UI_DESC, UI_MENU_HDR_HUE, UI_MENU_HDR_HUE_DESC,
    UI_MENU_HDR_GAMMA, UI_MENU_HDR_GAMMA_DESC, UI_MENU_HDR_GAMMA_22, UI_MENU_HDR_GAMMA_SRGB,

    // Game
    UI_MENU_FRAME_QUEUE, UI_MENU_FRAME_QUEUE_DESC,
    UI_MENU_FPS_LIMIT, UI_MENU_FPS_LIMIT_DESC, UI_MENU_FPS_30, UI_MENU_FPS_40, UI_MENU_FPS_45, UI_MENU_FPS_60,
    UI_MENU_FPS_72, UI_MENU_FPS_80, UI_MENU_FPS_90, UI_MENU_FPS_120, UI_MENU_FPS_144,
    UI_MENU_FPS_DISPLAY, UI_MENU_FPS_DISPLAY_HZ, UI_MENU_FPS_UNLOCK_OFF,
    UI_MENU_CUTSCENE_FPS, UI_MENU_CUTSCENE_FPS_DESC, UI_MENU_CUTSCENE_30, UI_MENU_CUTSCENE_MIXED, UI_MENU_CUTSCENE_LIMIT,
    UI_MENU_GAME_LANG, UI_MENU_GAME_LANG_DESC, UI_MENU_GAME_LANG_AUTO,
    UI_MENU_VOICE_LANG, UI_MENU_VOICE_LANG_DESC, UI_MENU_VOICE_JA, UI_MENU_VOICE_EN,
    UI_MENU_BATTLE_MUSIC, UI_MENU_BATTLE_MUSIC_DESC, UI_MENU_BATTLE_MUSIC_BIG,
    UI_MENU_OVERDRIVE_MUSIC, UI_MENU_OVERDRIVE_MUSIC_DESC, UI_MENU_OVERDRIVE_MUSIC_KEEP,
    UI_MENU_OPERATION_MODE, UI_MENU_OPERATION_MODE_DESC, UI_MENU_MODE_DOCKED, UI_MENU_MODE_HANDHELD,
    UI_MENU_DAY_NIGHT_GROUP, UI_MENU_DAY_LENGTH, UI_MENU_DAY_LENGTH_DESC, UI_MENU_DAY_ORIGINAL, UI_MENU_DAY_STOPPED, UI_MENU_DAY_STEP,
    UI_MENU_NEEDS_GAME_200, UI_MENU_DAY_NO_CLOCK,
    UI_MENU_DAWN_DUSK, UI_MENU_DAWN_DUSK_DESC, UI_MENU_DAWN_DUSK_SMOOTHED, UI_MENU_DAWN_DUSK_EXTENDED,
    UI_MENU_DARK_NIGHTS, UI_MENU_DARK_NIGHTS_DESC, UI_MENU_DARK_NIGHTS_DARKER, UI_MENU_DARK_NIGHTS_DARKEST,
    UI_MENU_BATTLE_GROUP, UI_MENU_BATTLE_RESULTS, UI_MENU_BATTLE_RESULTS_DESC, UI_MENU_BATTLE_RESULTS_STREAMLINED,
    UI_MENU_BATTLE_SPOILS, UI_MENU_BATTLE_SPOILS_DESC, UI_MENU_BATTLE_SPOILS_STREAMLINED,
    UI_MENU_TARGET_LINES,
    UI_MENU_MOVED, UI_MENU_MOVED_DESC,   // where the row of a feature that is a mod now was

    // Sound
    UI_MENU_VOLUME, UI_MENU_VOLUME_DESC,
    UI_MENU_SPEAKER_SETUP, UI_MENU_SPEAKER_SETUP_DESC, UI_MENU_SPEAKER_STEREO, UI_MENU_SPEAKER_51,

    // Controls
    UI_MENU_MOTION, UI_MENU_MOTION_DESC,
    UI_MENU_RUMBLE_STRENGTH, UI_MENU_RUMBLE_STRENGTH_DESC,
    UI_MENU_RUMBLE_CURVE, UI_MENU_RUMBLE_CURVE_DESC,
    UI_MENU_RUMBLE_TRIGGERS, UI_MENU_RUMBLE_TRIGGERS_DESC,
    UI_MENU_GLYPH_GROUP, UI_MENU_WALK_GROUP,   // group headings of the Controls tab
    // the Controls tab's two devices (a pane on its first page, then the page's name): the name, what is on the page,
    // and the description while the pane is selected
    UI_MENU_PAD_GROUP, UI_MENU_PAD_ABOUT, UI_MENU_PAD_DESC, UI_MENU_KEYBOARD_GROUP, UI_MENU_KEYBOARD_ABOUT, UI_MENU_KEYBOARD_DESC,
    UI_MENU_DEVICE_IN_USE,   // on the pane of the device used last
    UI_MENU_GLYPH_STYLE, UI_MENU_GLYPH_STYLE_DESC, UI_MENU_GLYPH_UNSUPPORTED, UI_MENU_GLYPH_APPEARANCE, UI_MENU_GLYPH_APPEARANCE_DESC,
    UI_MENU_GLYPH_AUTOMATIC, UI_MENU_GLYPH_STEAM, UI_MENU_GLYPH_KEYBOARD,   // Controls: the button icon type list
    UI_MENU_GLYPH_COLORED, UI_MENU_GLYPH_STANDARD,                           // Controls: the button appearance list
    UI_MENU_PAD_LAYOUT, UI_MENU_PAD_LAYOUT_DESC, UI_MENU_PAD_LAYOUT_AUTO, UI_MENU_PAD_LAYOUT_NINTENDO,
    UI_MENU_PAD_LAYOUT_XBOX,
    UI_MENU_PAD_LAYOUT_IN_USE,   // "in use: %s": the button Automatic picked for the connected pad
    UI_MENU_WALK_KEY, UI_MENU_WALK_KEY_DESC, UI_MENU_WALK_SCALE, UI_MENU_WALK_SCALE_DESC,
    UI_MENU_MOUSE_SENS, UI_MENU_MOUSE_SENS_DESC,
    UI_MENU_STICK_GROUP,      // group heading over the stick rows of the Controls tab
    UI_MENU_STICK_DEAD_L, UI_MENU_STICK_DEAD_L_DESC, UI_MENU_STICK_DEAD_R, UI_MENU_STICK_DEAD_R_DESC,
    UI_MENU_STICK_SHAPE, UI_MENU_STICK_SHAPE_DESC, UI_MENU_STICK_SHAPE_AXIS, UI_MENU_STICK_SHAPE_ROUND,
    UI_MENU_STICK_CALIBRATE, UI_MENU_STICK_CALIBRATE_DESC, UI_MENU_STICK_CALIBRATING, UI_MENU_STICK_CALIBRATED,
    UI_MENU_STICK_MOVED, UI_MENU_STICK_NO_PAD, UI_MENU_STICK_CLEAR, UI_MENU_STICK_CLEAR_DESC, UI_MENU_STICK_CLEAR_NONE,
    UI_MENU_STICK_LEGEND,

    // Controls tab: the remapping rows (ui/binds_page.cpp)
    UI_BINDS_HELP, UI_BINDS_COL_KEY1, UI_BINDS_COL_KEY2, UI_BINDS_COL_PAD,
    UI_BINDS_GROUP_BUTTONS, UI_BINDS_GROUP_MOVE, UI_BINDS_GROUP_CAMERA, UI_BINDS_GROUP_ACTIONS, UI_BINDS_GROUP_OTHER,
    UI_BINDS_PRESS_KEY,       // "Press a key or mouse button for %s"
    UI_BINDS_PRESS_PAD,       // "Press a controller button for %s"
    UI_BINDS_CANCEL_HINT,     // "Esc cancels, or wait %d s"
    UI_BINDS_TAKEN,           // "%s was taken from %s": the key, the action that lost it
    UI_BINDS_NEEDED,          // "This menu needs %s, ...": the controller button that stays where it is
    UI_BINDS_SWAPPED,         // "%s swapped with %s": the two actions
    UI_KEY_LAYOUT, UI_KEY_LAYOUT_DESC, UI_KEY_LAYOUT_XCX, UI_KEY_LAYOUT_CLASSIC,
    UI_BINDS_RESET_KEYS, UI_BINDS_RESET_KEYS_DESC, UI_BINDS_RESET_PAD, UI_BINDS_RESET_PAD_DESC,
    UI_BINDS_RESET_SURE, UI_BINDS_NO_PAD,
    UI_BINDS_GROUP_PAD, UI_BINDS_HELP_PAD,   // %s: the controller button that clears a cell
    // the actions, in action order (input_map.h B_A .. B_SCREENSHOT)
    UI_BIND_A, UI_BIND_B, UI_BIND_X, UI_BIND_Y, UI_BIND_LCLICK, UI_BIND_RCLICK, UI_BIND_L, UI_BIND_R, UI_BIND_ZL,
    UI_BIND_ZR, UI_BIND_PLUS, UI_BIND_MINUS, UI_BIND_LEFT, UI_BIND_UP, UI_BIND_RIGHT, UI_BIND_DOWN,
    UI_BIND_LSTICK_LEFT, UI_BIND_LSTICK_UP, UI_BIND_LSTICK_RIGHT, UI_BIND_LSTICK_DOWN,
    UI_BIND_RSTICK_LEFT, UI_BIND_RSTICK_UP, UI_BIND_RSTICK_RIGHT, UI_BIND_RSTICK_DOWN,
    UI_BIND_SCREENSHOT,
    // what each button does, the name its row leads with, and its second use (battle, Skell) or a detail,
    // both in action order up to D-pad down
    UI_BIND_DO_A, UI_BIND_DO_B, UI_BIND_DO_X, UI_BIND_DO_Y, UI_BIND_DO_LCLICK, UI_BIND_DO_RCLICK, UI_BIND_DO_L,
    UI_BIND_DO_R, UI_BIND_DO_ZL, UI_BIND_DO_ZR, UI_BIND_DO_PLUS, UI_BIND_DO_MINUS, UI_BIND_DO_LEFT, UI_BIND_DO_UP,
    UI_BIND_DO_RIGHT, UI_BIND_DO_DOWN,
    UI_BIND_ALSO_A, UI_BIND_ALSO_B, UI_BIND_ALSO_X, UI_BIND_ALSO_Y, UI_BIND_ALSO_LCLICK, UI_BIND_ALSO_RCLICK,
    UI_BIND_ALSO_L, UI_BIND_ALSO_R, UI_BIND_ALSO_ZL, UI_BIND_ALSO_ZR, UI_BIND_ALSO_PLUS, UI_BIND_ALSO_MINUS,
    UI_BIND_ALSO_LEFT, UI_BIND_ALSO_UP, UI_BIND_ALSO_RIGHT, UI_BIND_ALSO_DOWN,
    UI_BIND_DESC_LEFT, UI_BIND_DESC_UP, UI_BIND_DESC_RIGHT, UI_BIND_DESC_DOWN,
    // what an action does in the world, in action order up to Minus
    UI_BIND_DESC_A, UI_BIND_DESC_B, UI_BIND_DESC_X, UI_BIND_DESC_Y, UI_BIND_DESC_LCLICK, UI_BIND_DESC_RCLICK,
    UI_BIND_DESC_L, UI_BIND_DESC_R, UI_BIND_DESC_ZL, UI_BIND_DESC_ZR, UI_BIND_DESC_PLUS, UI_BIND_DESC_MINUS,
    UI_BIND_DESC_MOVE, UI_BIND_DESC_CAMERA, UI_BIND_DESC_SCREENSHOT,
    // key names, in key id order KEY_SPACE .. KEY_PAGEDOWN (letters, digits, F keys and punctuation show as themselves)
    UI_KEY_SPACE, UI_KEY_TAB, UI_KEY_LSHIFT, UI_KEY_LCTRL, UI_KEY_UP, UI_KEY_DOWN, UI_KEY_LEFT, UI_KEY_RIGHT,
    UI_KEY_MOUSE_L, UI_KEY_MOUSE_R, UI_KEY_MOUSE_M, UI_KEY_MOUSE_X1, UI_KEY_MOUSE_X2,
    UI_KEY_ENTER, UI_KEY_BACKSPACE, UI_KEY_RSHIFT, UI_KEY_RCTRL, UI_KEY_LALT, UI_KEY_CAPSLOCK, UI_KEY_INSERT,
    UI_KEY_DELETE, UI_KEY_HOME, UI_KEY_END, UI_KEY_PAGEUP, UI_KEY_PAGEDOWN,
    UI_KEY_NUM_FMT,           // "Num %s": a numpad key
    // gamepad buttons, in pad id order PAD_SOUTH .. PAD_TOUCHPAD, then the PlayStation face labels
    UI_PAD_SOUTH, UI_PAD_EAST, UI_PAD_WEST, UI_PAD_NORTH, UI_PAD_LSTICK, UI_PAD_RSTICK, UI_PAD_L, UI_PAD_R,
    UI_PAD_START, UI_PAD_BACK, UI_PAD_DPAD_LEFT, UI_PAD_DPAD_UP, UI_PAD_DPAD_RIGHT, UI_PAD_DPAD_DOWN, UI_PAD_ZL,
    UI_PAD_ZR, UI_PAD_SHARE, UI_PAD_PADDLE_R1, UI_PAD_PADDLE_L1, UI_PAD_PADDLE_R2, UI_PAD_PADDLE_L2, UI_PAD_TOUCHPAD,
    UI_PAD_CROSS, UI_PAD_CIRCLE, UI_PAD_SQUARE, UI_PAD_TRIANGLE,

    // Game tab, Language group: its heading, then the menu's own language (the game and voice language ids are above)
    UI_MENU_LANG_GROUP,
    UI_MENU_MENU_LANG, UI_MENU_MENU_LANG_DESC, UI_MENU_MENU_LANG_AUTO,

    // Language names, each in its own language and the same in every row (game language and menu language lists)
    UI_MENU_LANGNAME_EN, UI_MENU_LANGNAME_JA, UI_MENU_LANGNAME_FR, UI_MENU_LANGNAME_DE, UI_MENU_LANGNAME_IT,
    UI_MENU_LANGNAME_ES, UI_MENU_LANGNAME_NL, UI_MENU_LANGNAME_PT, UI_MENU_LANGNAME_ZH_HANS,
    UI_MENU_LANGNAME_ZH_HANT, UI_MENU_LANGNAME_KO,

    // Advanced
    UI_MENU_ADV_WARNING,
    UI_MENU_GROUP_SCHED, UI_MENU_GROUP_SHADERS, UI_MENU_GROUP_TEXMEM, UI_MENU_GROUP_FIXES, UI_MENU_GROUP_VULKAN,
    UI_MENU_GROUP_DIAG,
    UI_MENU_AP_FIRST, UI_MENU_AP_FIRST_DESC,
    UI_MENU_ASYNC_PREEMPT, UI_MENU_ASYNC_PREEMPT_DESC, UI_MENU_PREEMPT_OFF, UI_MENU_PREEMPT_ON,
    UI_MENU_PREEMPT_INHERIT,
    UI_MENU_LOW_MEMORY, UI_MENU_LOW_MEMORY_DESC,
    UI_MENU_REPLAY_ASYNC, UI_MENU_REPLAY_ASYNC_DESC, UI_MENU_VK_RECORDER, UI_MENU_VK_RECORDER_DESC,
    UI_MENU_MIRROR_COW, UI_MENU_MIRROR_COW_DESC, UI_MENU_MIRROR_COW_NO_MIRROR,
    UI_MENU_FREE_CORES, UI_MENU_FREE_CORES_DESC,
    UI_MENU_TIMER_1MS, UI_MENU_TIMER_1MS_DESC, UI_MENU_FAST_CORES, UI_MENU_FAST_CORES_DESC,
    UI_MENU_PIPE_WAIT, UI_MENU_PIPE_WAIT_DESC, UI_MENU_PIPE_WAIT_DEFAULT, UI_MENU_PIPE_WAIT_DRAW,
    UI_MENU_PIPE_SKIP, UI_MENU_PIPE_SKIP_DESC, UI_MENU_PIPE_SKIP_STRICT, UI_MENU_PIPE_SKIP_ANY,
    UI_MENU_PIPE_SKIP_FULLSCREEN,
    UI_MENU_LIB_PREBUILD, UI_MENU_LIB_PREBUILD_DESC,
    UI_MENU_LIB_PREBUILD_THREADS, UI_MENU_LIB_PREBUILD_THREADS_DESC,
    UI_MENU_PIPE_PREBUILD, UI_MENU_PIPE_PREBUILD_DESC,
    UI_MENU_PREWARM_XLATE, UI_MENU_PREWARM_XLATE_DESC,
    UI_MENU_SHADER_PREPARE, UI_MENU_SHADER_PREPARE_DESC,
    UI_MENU_SHADER_PREPARE_THREADS, UI_MENU_SHADER_PREPARE_THREADS_DESC,
    UI_MENU_SHADER_PREPARE_NOW, UI_MENU_SHADER_PREPARE_NOW_DESC,   // the menu's button
    UI_MENU_SHADER_PREPARE_STATE_RUNNING, UI_MENU_SHADER_PREPARE_STATE_DONE, UI_MENU_SHADER_PREPARE_STATE_NO_SEED,
    UI_MENU_SHADER_PREPARE_STATE_UNAVAILABLE, UI_MENU_SHADER_CLEAR_FAILED,
    UI_MENU_SHADER_CLEAR, UI_MENU_SHADER_CLEAR_DESC, UI_MENU_SHADER_CLEAR_PENDING, UI_MENU_SHADER_CLEAR_CONFIRM,
    UI_MENU_SHADER_CLEAR_YES,
    UI_MENU_GPL, UI_MENU_GPL_DESC,
    UI_MENU_MEMORY, UI_MENU_MEMORY_DESC, UI_MENU_MEMORY_AUTO, UI_MENU_MEMORY_IMPORT, UI_MENU_MEMORY_MIRROR,
    UI_MENU_MEMORY_VERIFY,
    UI_MENU_TEX_VRAM_PRESSURE, UI_MENU_TEX_VRAM_PRESSURE_DESC,
    UI_MENU_TEX_ALIAS, UI_MENU_TEX_ALIAS_DESC,
    UI_MENU_FIX_C0, UI_MENU_FIX_C0_DESC,
    UI_MENU_FIX_ZERO, UI_MENU_FIX_ZERO_DESC,
    UI_MENU_BIND_SKIP, UI_MENU_BIND_SKIP_DESC,
    UI_MENU_SHADER_MEMO, UI_MENU_SHADER_MEMO_DESC,
    UI_MENU_PIPE_MEMO, UI_MENU_PIPE_MEMO_DESC,
    UI_MENU_DYN_DELTA, UI_MENU_DYN_DELTA_DESC,
    UI_MENU_TEX_MEMO, UI_MENU_TEX_MEMO_DESC,
    UI_MENU_DESC_TEMPLATE, UI_MENU_DESC_TEMPLATE_DESC,
    UI_MENU_PUSH_SKIP, UI_MENU_PUSH_SKIP_DESC,
    UI_MENU_SPLIT_DRAWS, UI_MENU_SPLIT_DRAWS_DESC,
    UI_MENU_VK_VALIDATION, UI_MENU_VK_VALIDATION_DESC, UI_MENU_VK_VALIDATION_MISSING,
    UI_MENU_VK_DYN_VERTEX, UI_MENU_VK_DYN_VERTEX_DESC, UI_MENU_VK_DYN_A2C, UI_MENU_VK_DYN_A2C_DESC,
    UI_MENU_VK_DRAW_BARRIER, UI_MENU_VK_DRAW_BARRIER_DESC,
    UI_MENU_VK_SUBGROUP_PIN, UI_MENU_VK_SUBGROUP_PIN_DESC,
    UI_MENU_TRACE, UI_MENU_TRACE_DESC,
    UI_MENU_FLIGHT, UI_MENU_FLIGHT_DESC,
    UI_MENU_FLIGHT_SPIKE_MS, UI_MENU_FLIGHT_SPIKE_MS_DESC,
    UI_MENU_FREEZE_REPORT, UI_MENU_FREEZE_REPORT_DESC,
    UI_MENU_MOD_AUTHOR, UI_MENU_MOD_AUTHOR_DESC,
    UI_MENU_INPUT_RECORD, UI_MENU_INPUT_RECORD_DESC,
    UI_MENU_OPEN_LOG, UI_MENU_OPEN_LOG_DESC,
    UI_MENU_COPY_INFO, UI_MENU_COPY_INFO_DESC, UI_MENU_COPY_INFO_DONE,
    UI_MENU_ACTION_FAILED,    // beside a button whose action did not work (no clipboard, no folder)
    UI_MENU_BUG_REPORT, UI_MENU_BUG_REPORT_DESC,
    UI_MENU_BUG_REPORT_BUSY,  // beside the button while the zip is written
    UI_MENU_BUG_REPORT_DONE,  // "Saved to %s": the zip's path, under the button after it was written
    UI_MENU_BUG_REPORT_SAVE, UI_MENU_BUG_REPORT_SAVE_DESC,   // the opt-in row: the save goes into the zip too
    UI_MENU_SHOT_SAVED, UI_MENU_SHOT_FAILED,   // the F12 note: "%s" the file's name
    UI_MENU_RESET, UI_MENU_RESET_DESC, UI_MENU_RESET_CONFIRM, UI_MENU_RESET_YES, UI_MENU_RESET_NO,

    // Performance overlay
    UI_MENU_OV_FPS, UI_MENU_OV_FRAME_MS, UI_MENU_OV_GAME_PCT, UI_MENU_OV_MAX_MS,
    UI_MENU_OV_GPU, UI_MENU_OV_CPU, UI_MENU_OV_RAM, UI_MENU_OV_VRAM, UI_MENU_OV_TEMP, UI_MENU_OV_POWER,
    UI_MENU_OV_CLOCK, UI_MENU_OV_NONE,
    UI_MENU_OV_REPLAY, UI_MENU_OV_GPU_TIME, UI_MENU_OV_PRESENT_TIME, UI_MENU_OV_GPU_GAME, UI_MENU_OV_PIPE_WAIT,
    UI_MENU_OV_SHADER_WAIT,
    UI_MENU_OV_TEX_UPLOADS,
    UI_MENU_OV_SHADER_PREPARE,   // "%d%%": the corner line while the shader seed is prepared in the background
    // number formats of the overlay's cells (printf, one number each)
    UI_MENU_OV_FMT_PCT, UI_MENU_OV_FMT_TEMP, UI_MENU_OV_FMT_POWER, UI_MENU_OV_FMT_MHZ, UI_MENU_OV_FMT_GB,
    UI_MENU_OV_FMT_GB_OF, UI_MENU_OV_GAME_GB, UI_MENU_OV_FMT_MS, UI_MENU_OV_PER_FRAME,
    // the picture lines: window, game image and 3D scene sizes, the scaling to the window, frame limit and presentation
    UI_MENU_OV_WINDOW, UI_MENU_OV_OUTPUT, UI_MENU_OV_SCENE, UI_MENU_OV_SCALING, UI_MENU_OV_LIMIT, UI_MENU_OV_PRESENT,
    UI_MENU_OV_FMT_SIZE,      // "%ux%u"
    UI_MENU_OV_FMT_SCENE,     // "%ux%u, %.0f%%": the scene and its share of the game image's width
    UI_MENU_OV_FMT_FSR,       // "AMD FSR 1, sharpness %d%%"
    UI_MENU_OV_FMT_RCAS,      // "Bilinear + sharpen, sharpness %d%%"
    UI_MENU_OV_SCALE_NONE, UI_MENU_OV_SCALE_BILINEAR,
    // the Upscaler line: DLAA (DLSS at the game resolution), no temporal upscaler, and DLSS or FSR 3/4 waiting for a restart
    UI_MENU_OV_UPSCALER, UI_MENU_OV_TUP_DLAA, UI_MENU_OV_TUP_OFF,
    UI_MENU_OV_FMT_TUP_PENDING,   // "%s (%s after restart)": the one running, then the one chosen
    UI_MENU_LAST_ID = UI_MENU_OV_FMT_TUP_PENDING,
    // Controller palette in the SDL text-entry window; existing catalog ids remain stable.
    UI_SWKBD_GRID_HINT, UI_SWKBD_PALETTE, UI_SWKBD_SPACE, UI_SWKBD_BACKSPACE, UI_SWKBD_UNBOUND, UI_SWKBD_SHIFT, UI_SWKBD_MOMENTARY_SHIFT,
    UI_MENU_TAB_MODS,
    // The Mods tab's game-file mods (runtime/ui/mods_page.cpp)
    UI_MODS_STATUS_NO_SAVE,   // a status line's text at the title (runtime/mod_status.h)
    UI_MODS_STATUS_RULES_LEFT_OUT,        // a mod.json's "logic" has an error (runtime/mod_rules.c, left_out_lines)
    UI_MODS_STATUS_NOT_DRAWN,             // its drawing is off or was stopped (mod_draw.c)
    UI_MODS_STATUS_NO_ROW,                // its mod.json asks for a row in the game's menu that it can't have (mod_screen.c)
    UI_MODS_STATUS_PAGE_STOPPED,          // its page was stopped (mod_screen.c)
    UI_MODS_PAGE_STOPPED,                 // the same as a notice, with the mod's id
    UI_MODS_STATUS_RULES_LEFT_OUT_RULE,   // the same, in its rule %d
    UI_MODS_LIBRARY, UI_MODS_LOADING, UI_MODS_DOWNLOADING, UI_MODS_WORKING, UI_MODS_REFRESH, UI_MODS_INSTALL,
    UI_MODS_UPDATE, UI_MODS_REMOVE, UI_MODS_REMOVE_CONFIRM, UI_MODS_BUILTIN, UI_MODS_ON, UI_MODS_STATE_AVAILABLE, UI_MODS_STATE_ON, UI_MODS_STATE_LUA_LIMIT,
    UI_MODS_STATE_OFF, UI_MODS_STATE_UPDATE, UI_MODS_NEEDS, UI_MODS_NEEDS_BAD, UI_MODS_NUMBERED,
    UI_MODS_NOT_APPLIED, UI_MODS_WRONG_VERSION, UI_MODS_VERSIONS_BAD, UI_MODS_VARIANTS_BAD, UI_MODS_OVER, UI_MODS_BUILDING, UI_MODS_READY, UI_MODS_UNBUILT, UI_MODS_NOTICE_ONE, UI_MODS_NOTICE_MANY,
    UI_MODS_NOTICE_MOVED, UI_MODS_BY,
    UI_MODS_SOURCE, UI_MODS_KIND_ROMFS, UI_MODS_KIND_LUA, UI_MODS_KIND_LUA_NOW, UI_MODS_KIND_LUA_NEW,
    UI_MODS_EMPTY, UI_MODS_LUA, UI_MODS_NO_LUA, UI_MODS_STATE_PARTS, UI_MODS_HIDDEN,
    // Before an install replaces a mod folder that may be somebody's only copy (mod_library.h, modlib_ask;
    // ui/mods_page.cpp). %s: the names, in the order of the English text
    UI_CAT_COPY_TITLE,          // the heading: the library's mod and its version
    UI_CAT_COPY_OTHER,          // another mod with the same id: its name and author
    UI_CAT_COPY_OTHER_NOBODY,   // the same with no author known
    UI_CAT_COPY_HAND,           // put in the mods folder by hand
    UI_CAT_COPY_CHANGED,        // files changed after the install
    UI_CAT_COPY_UNKNOWN,        // installed before installs kept a record of the files
    UI_CAT_COPY_KEPT,           // where the old folder goes
    UI_CAT_COPY_REPLACE,        // the choice beside UI_MODS_RESTART_NO (Cancel)
    // Why a mod of the library can't be installed here: beside a grayed Install
    UI_CAT_LIBRARY_UNMET,       // %s: the capability this game lacks or has off (docs/mod-state.md)
    UI_CAT_LIBRARY_NEWER,
    // A mod's settings page (docs/mod-settings.md)
    UI_MODS_SETTINGS, UI_MODS_SETTINGS_OFF, UI_MODS_SETTINGS_NEXT_START, UI_MODS_SETTINGS_CHANGED, UI_MODS_SETTINGS_REFUSED,
    // a page's note about its stored settings (runtime/mod_settings.h, MOD_NOTE_*)
    UI_MODS_SETTINGS_SAVED,
    UI_MODS_SETTINGS_SAVED_COPY,   // saved, and the file as it was kept beside it (%s: its name)
    UI_MODS_SETTINGS_SAVE_FAILED,
    UI_MODS_SETTINGS_NO_PLACE,     // no settings folder: the values last until the game closes
    UI_MODS_SETTINGS_UNFIT,        // stored values the page no longer allows (%d: how many)
    UI_MODS_SETTINGS_UNREADABLE,   // the file can't be read
    UI_MODS_SETTINGS_REJECTED,     // the file is no settings file this build understands
    // Credits (credits.h): the line under a setting's description (ui/option_rows.cpp) and the Credits tab
    UI_MENU_TAB_CREDITS,
    UI_CREDIT_ADDED,          // "Added by %s": the row's credit (the names)
    UI_CREDIT_PART,           // "%s by %s": a value's own credit (the value's name, the names)
    UI_CREDIT_BASED,          // " · based on %s": after either, the project the code came from
    UI_CREDIT_AND,            // " and " before the last name
    UI_CREDIT_SEP,            // ", " between the other names
    UI_CREDITS_INTRO, UI_CREDITS_COLLABORATORS, UI_CREDITS_CONTRIBUTORS, UI_CREDITS_MOD_AUTHORS, UI_CREDITS_MODS_NOTE,
    UI_CREDITS_MODS_UNREACHABLE, UI_CREDITS_BUILT_ON, UI_CREDITS_THANKS,
    // The Cheats tab (runtime/ui/menu.cpp tab_cheats, runtime/cheats.c)
    UI_MENU_TAB_CHEATS, UI_MENU_CHEATS, UI_MENU_CHEATS_DESC, UI_CHEATS_CREDITS, UI_CHEATS_WARN, UI_CHEATS_NONE, UI_CHEATS_DESC, UI_CHEATS_BUILTIN, UI_CHEATS_MASTER,
    UI_CHEATS_REFUSED, UI_CHEATS_CODE, UI_CHEATS_BAD, UI_CHEATS_NOTE_CODE, UI_CHEATS_NOTE_BAD, UI_CHEATS_NOTE_MASTER,
    UI_CHEATS_RELOAD, UI_CHEATS_RELOAD_DESC, UI_CHEATS_OTHER_BUILDS, UI_CHEATS_WHERE, UI_CHEATS_BUILD,
    UI_CHEATS_PATCHED, UI_CHEATS_NOT_BUILT, UI_CHEATS_UNSUPPORTED, UI_CHEATS_NOTE_SETUP, UI_CHEATS_BUTTONS,
    // The Mods tab's priority list of game-file mods (runtime/ui/mods_page.cpp)
    UI_MODS_PRIORITY, UI_MODS_PRIORITY_NOTE, UI_MODS_IDS, UI_MODS_UP, UI_MODS_DOWN, UI_MODS_MERGES, UI_MODS_MERGES_STALE, UI_MODS_TURN_OFF,
    UI_MODS_MERGE_NOW, UI_MODS_MERGE_NOW_DESC, UI_MODS_MERGING, UI_MODS_MERGES_NEXT, UI_MODS_MERGES_NEXT_NONE,
    UI_MODS_MERGES_START, UI_MODS_MERGE_AUTO, UI_MODS_MERGE_AUTO_DESC,
    UI_MODS_PRIORITY_OF, UI_MODS_DETAILS_HINT, UI_MODS_DETAILS_NONE, UI_MODS_UNDO, UI_MODS_UNDO_DESC, UI_MODS_RESTART,
    UI_MODS_RESTART_CONFIRM, UI_MODS_RESTART_YES, UI_MODS_RESTART_NO, UI_MODS_RESTART_FAILED, UI_MODS_LIST_WRITE_FAILED, UI_MODS_AUTHOR_MODE,
    UI_MODS_CHANGED_UPDATED, UI_MODS_CHANGED_ON,
    UI_CHEATS_LIST, UI_CHEATS_LIST_DESC, UI_CHEATS_LIST_BUILTIN, UI_CHEATS_LIST_FILES,
    UI_CHEATS_CHEST_NOTE,
    UI_CHEATS_CLASH_NOTE, UI_CHEATS_CLASH_MORE, UI_CHEATS_GROUP_CLASH,
    // The Cheats tab's rows for a group of built-in cheats (runtime/ui/menu.cpp kCheatGroups)
    UI_CHEATS_GROUP_NOTE, UI_CHEATS_GROUP_NOW, UI_CHEATS_GROUP_SPEED, UI_CHEATS_GROUP_HOVER,
    UI_CHEATS_GROUP_SOUL_VOICE, UI_CHEATS_GROUP_AFFINITY,
    UI_CHEATS_GROUP_CLASS_EXP, UI_CHEATS_GROUP_EXP, UI_CHEATS_GROUP_DAMAGE, UI_CHEATS_GROUP_ENEMY_STATS,
    UI_CHEATS_GROUP_CHESTS, UI_CHEATS_GROUP_DROPS, UI_CHEATS_GROUP_WEAPON_TYPE,
    UI_MODS_MAP_PIECES, UI_MODS_MAP_STALE,
    // The Cheats tab: a cheat on until the next start only, and Turn all off (runtime/ui/menu.cpp tab_cheats)
    UI_CHEATS_SESSION_MARK, UI_CHEATS_MARK_PAD, UI_CHEATS_MARK_MOUSE, UI_CHEATS_SESSION_HINT, UI_CHEATS_GROUP_SESSION_HINT, UI_CHEATS_ALL_OFF,
    UI_CHEATS_ALL_OFF_DESC, UI_CHEATS_ALL_OFF_COUNT, UI_CHEATS_ALL_OFF_NONE, UI_CHEATS_ALL_OFF_AGAIN,
    // The text entry the native squad screens open for the join code (runtime/native_ui_adapter.c): its prompt
    UI_NATIVE_JOIN_CODE_PROMPT,
    // The in-squad details screen's timer label when the add-on sends none (it must fit the label's 13 bytes)
    UI_NATIVE_IN_SQUAD_LABEL,
    // The co-op add-on's words on the game's squad screens (runtime/coop_addon.c), in the game's language: the failure
    // window's text, the two toasts, the details screen's label and its field's text for a copied passcode. Each must
    // fit the row it borrows in that language (runtime/message_text.h; tests/native_ui/message_text_test.c checks it).
    UI_COOP_SQUAD_FULL, UI_COOP_REMOVED, UI_COOP_ENDED, UI_COOP_PLAYERS, UI_COOP_COPIED, UI_COOP_RESTARTING,
    UI_COOP_YOURS,
    UI_MENU_UI_FIT, UI_MENU_UI_FIT_DESC,
    // In-game updates (runtime/ui/update_ui.cpp). Menu text: the title strip's version plate, the update window, the
    // Game tab's row.
    UI_UPD_PLATE_AVAILABLE,   // "%s available": the newer version, after the installed one in the title strip
    UI_UPD_PLATE_IMPORTANT,   // the same for a release marked critical
    UI_UPD_LAUNCHER,          // "RecompLauncher" after the version when the launcher started the game
    UI_UPD_HINT_SEE,          // "See %s": the footer hint that opens the update window
    UI_UPD_TITLE,             // "Update to %s": the window's title tab
    UI_UPD_YOU_HAVE, UI_UPD_NEW, UI_UPD_SIZE_MB,   // the window's version rows; "%s · %.0f MB"
    UI_UPD_SKIP, UI_UPD_RELEASE_PAGE,
    UI_UPD_PAGE_SCAN,         // over the release page's QR code and address, where no browser can show (Steam's game mode)
    UI_UPD_NOTES_FOR,         // "What's new in %s": the newest release's notes
    UI_UPD_ALSO_SINCE,        // heading over the notes of the releases between the installed one and the newest
    UI_UPD_NO_NOTES,
    UI_UPD_IMPORTANT_NOTE,    // "%s fixes an important problem": %s the newest release since yours marked critical
    UI_UPD_HINT_SELECT, UI_UPD_HINT_CLOSE, UI_UPD_HINT_SCROLL,
    UI_UPD_GROUP, UI_UPD_CHECK, UI_UPD_CHECK_DESC, UI_UPD_DAILY, UI_UPD_LAUNCHER_NOTE,
    // the update window's download and switch (runtime/update_get.c)
    UI_UPD_GET, UI_UPD_GET_AGAIN,   // the Update button; after a failure
    UI_UPD_DOWNLOADING,       // "Downloading: %.0f of %.0f MB"
    UI_UPD_VERIFYING, UI_UPD_UNPACKING, UI_UPD_CANCEL,
    UI_UPD_READY,             // "%s is ready: it installs when you quit."
    UI_UPD_RESTART, UI_UPD_DROP, UI_UPD_SAVES_NOTE, UI_UPD_STOPPED,
    UI_UPD_ERR_OFFLINE, UI_UPD_ERR_DOWNLOAD, UI_UPD_ERR_CHECKSUM,
    UI_UPD_ERR_DISK,          // "%.1f GB" the room needed
    UI_UPD_ERR_WRITE, UI_UPD_ERR_DAMAGED,
    UI_UPD_LAST_FAILED, UI_UPD_LAST_NEEDS_FILES,   // "%s" the version the last update was for
    // the background build and going back (runtime/update_get.c upg_stage_*, upg_rollback_*)
    UI_UPD_BUILDING,          // "Building %s: %.0f%%": the bar while it builds
    UI_UPD_BUILD_PAUSES, UI_UPD_BUILD_WAITING,   // at the title; "%s ... (%.0f%% done)" paused in the world
    UI_UPD_BUILD_KEEP, UI_UPD_BUILD_KEEP_NOTE, UI_UPD_BUILD_PAUSE,
    UI_UPD_STAGED,            // "%s is built: ..."
    UI_UPD_BUILD_FAILED, UI_UPD_SWAP_NOTE,
    UI_UPD_ROLLBACK,          // "Go back to %s"
    UI_UPD_ROLLBACK_NOTE, UI_UPD_KEPT,
    UI_UPD_PLATE_KEPT,        // "%s kept": the plate after an update that kept the old version
    UI_UPD_TITLE_KEPT,        // the window's title when only going back is offered
    UI_UPD_KEPT_ABOUT,        // its text: "%s" the installed version, "%s" the kept one
    // The status window (nothing newer): its title, the status lines, the failure reasons, Check now, "5 min ago"
    UI_UPD_ST_TITLE,
    UI_UPD_ST_CURRENT,        // "Up to date · checked %s": %s is a UI_UPD_AGO_* text
    UI_UPD_ST_CHECKING, UI_UPD_ST_NEVER,
    UI_UPD_ST_FAILED,         // "The last check failed (%s)": %s when (UI_UPD_AGO_*)
    UI_UPD_ST_LAST_GOOD,      // "Last successful check: %s"
    UI_UPD_ST_SKIPPED,        // "You skipped %s": the newer release's version, under "Up to date"
    UI_UPD_ST_OFF,
    UI_UPD_ST_OFF_HINT,       // "Turn it on in the %s tab: %s.": the Game tab's name, then the row's (UI_UPD_CHECK)
    UI_UPD_WHY_OFFLINE, UI_UPD_WHY_GITHUB, UI_UPD_WHY_RATE, UI_UPD_WHY_LIST, UI_UPD_WHY_LOCAL,
    UI_UPD_CHECK_NOW,
    UI_UPD_CHECK_NOW_WAIT,    // "Check now (%d s)": the seconds until it can be pressed again
    UI_UPD_AGO_NOW, UI_UPD_AGO_MIN, UI_UPD_AGO_HOURS, UI_UPD_AGO_DAY, UI_UPD_AGO_DAYS,   // %d: minutes, hours, days
    // The title screen's card: drawn in the game, so in the game's language (ui_text), every game language.
    UI_UPD_CARD_KIND,         // the kind label at the card's top right
    UI_UPD_CARD_TITLE,        // "XCX Recomp %s is out"
    UI_UPD_CARD_PRESS,        // "Press %s to see what's new": %s is where the F1 cap (a pad: Minus and Plus) is drawn
    UI_UPD_CARD_IMPORTANT,    // the second line for a release marked critical
    UI_UPD_CARD_READY, UI_UPD_CARD_READY_LINE, UI_UPD_CARD_READY_PRESS,   // the card when the background build is done
    // The character creator's Modify row and the rows of its window (runtime/creator_modify.c): drawn by the game, so in
    // the game's language (ui_text), every game language. Short: a row of the list holds about 20 Latin letters.
    UI_CREATOR_MODIFY, UI_CREATOR_SIZE, UI_CREATOR_SIDE, UI_CREATOR_UP, UI_CREATOR_FORWARD, UI_CREATOR_TILT, UI_CREATOR_RESET,
    // What's new (runtime/ui/update_ui.cpp upd_ui_whats_new): menu text, the window and the Game tab's row
    UI_WN_TITLE,              // "What's new in %s": the window's title tab
    UI_WN_NAME,               // "What's new": the button that opens it, and where F1's B leads after its Try it or Credits
    UI_WN_TRY,                // a highlight's button and the footer hint: opens F1 on the setting it adds
    UI_WN_THANKS,             // "Thanks to the people who made %s": over the release's contributors
    UI_WN_ROW, UI_WN_ROW_DESC,
    // What mods need of each other (runtime/mod_catalog_deps.c, mod_catalog_version.c): menu text
    UI_CAT_NEED_MISSING,      // %s: the needed mod, with its version range
    UI_CAT_NEED_HAS,          // %s the same, %s the installed version
    UI_CAT_NEED_NO_VERSION,   // %s the same: the installed one gives no version to compare
    UI_CAT_NEED_BAD_RANGE,    // %s: the needed mod and the range as written
    UI_CAT_NEED_OFF,          // %s: the needed mod
    UI_CAT_NEED_CANT_RUN,     // %s: the needed mod
    UI_CAT_CONFLICT,          // %s: the other mod
    UI_CAT_CONFLICT_BOTH,     // %s, %s: two mods that would both turn on
    // A version range in words, each %s a version as written: ">=1.0" "1.0 or later", "1.x" "any 1.x"
    UI_CAT_VERSION_GE, UI_CAT_VERSION_GT, UI_CAT_VERSION_LE, UI_CAT_VERSION_LT, UI_CAT_VERSION_FROM_BEFORE,
    UI_CAT_VERSION_FROM_TO, UI_CAT_VERSION_SERIES,
    // The list of mods (runtime/mod_catalog.h): menu text. UI_CAT_CATEGORY_* follow CatCategory's order.
    UI_CAT_CATEGORY_OTHER, UI_CAT_CATEGORY_BATTLE, UI_CAT_CATEGORY_EXPLORATION, UI_CAT_CATEGORY_STORY,
    UI_CAT_CATEGORY_CHARACTERS, UI_CAT_CATEGORY_GEAR, UI_CAT_CATEGORY_VISUALS, UI_CAT_CATEGORY_AUDIO,
    UI_CAT_CATEGORY_INTERFACE, UI_CAT_CATEGORY_QOL, UI_CAT_CATEGORY_CHEATS, UI_CAT_CATEGORY_ONLINE, UI_CAT_CATEGORY_CLASSIC,
    UI_CAT_LIBRARY_SRC_BUILTIN,   // the CAT_SRC_* names (cat_source_name)
    UI_CAT_LIBRARY_SRC_NEXUS,
    UI_CAT_LIBRARY_SRC_GAMEBANANA,
    UI_CAT_LIBRARY_SRC_IMPORTED,
    UI_CAT_LIBRARY_LIBRARY,       // cat_source_name of a mod from the library's own list
    UI_CAT_LIBRARY_PART_DESC,     // a part of an entry folded into one row (%s: the entry's name)
    UI_CAT_LIBRARY_GROUP_TAG,     // a folded entry's tagline (%d: parts)
    UI_CAT_LIBRARY_GROUP_TAG_ONE, // ... when one part is here
    UI_CAT_LIBRARY_INCLUDES,      // an entry in parts that isn't installed: its parts' names (%s: the names, ", " between)
    // The Mod Catalog's window (runtime/ui/catalog_window.cpp, catalog_kit.cpp): menu text
    UI_CAT_TITLE,
    UI_CAT_NEW,               // the tag of a mod that came since the first visit and was not looked at
    UI_CAT_UPDATED,           // ... of one updated since the player looked at it
    UI_CAT_PAGE_NEXT_START, UI_CAT_BADGE_NEXT_LOAD,   // on a card: its switch waits for the next start, the next load
    UI_CAT_BADGE_NEEDS,       // on a card, %d: how many mods it needs
    UI_CAT_GRID_AWAY,         // on a card the filter no longer lists (just switched), until the filter changes
    UI_CAT_CHIP_ALL, UI_CAT_CHIP_ON, UI_CAT_CHIP_OFF, UI_CAT_CHIP_SETTINGS, UI_CAT_CHIP_ATTENTION, UI_CAT_CHIP_NEW,
    UI_CAT_CATEGORY, UI_CAT_AUTHOR, UI_CAT_SOURCE, UI_CAT_SORT,   // the pick lists ("Category: %s")
    UI_CAT_ANY, UI_CAT_ANYONE, UI_CAT_SOURCE_ANY,   // ... and their "any"
    UI_CAT_SORT_DEFAULT, UI_CAT_SORT_NAME, UI_CAT_SORT_RECENT, UI_CAT_SORT_AUTHOR, UI_CAT_SORT_CATEGORY, UI_CAT_SORT_ATTENTION,
    UI_CAT_SEARCH_HINT,       // in the empty search box
    UI_CAT_SEARCH_PROMPT,     // over the menu's text entry
    UI_CAT_SHOWN,             // %d of %d: the cards shown, all of them
    UI_CAT_SETTINGS_HITS, UI_CAT_MODS_HITS,   // the heads over a search's settings and its cards, %d: how many
    UI_CAT_HIT_IN,            // %s, %s: the mod, its setting
    UI_CAT_HITS_MORE,         // %d: settings hits past those shown
    UI_CAT_AND_MORE,          // %d: mods past those a line of the box that asks has room for
    UI_CAT_NO_MATCH, UI_CAT_CLEAR,
    UI_CAT_OURS_MISSING,      // over the cards while a mod that comes with the game has no folder (docs/mod-folders.md)
    UI_CAT_HINT_TOGGLE, UI_CAT_HINT_SEARCH, UI_CAT_HINT_BACK,   // the footer's words
    UI_CAT_PICK,              // ... for A while a pick list is open, and on a setting the search found
    UI_CAT_CHANGE_CATEGORY, UI_CAT_CHANGE_AUTHOR, UI_CAT_CHANGE_SOURCE, UI_CAT_CHANGE_SORT,   // ... on a closed pick list
    UI_CAT_FILTER,            // ... on a filter chip
    UI_CAT_CONFIRM_ON, UI_CAT_CONFIRM_OFF, UI_CAT_ALSO_ON, UI_CAT_ALSO_OFF,   // the confirm (%s: the mod)
    UI_CAT_BLOCKED,           // %s: the mod; the reason follows
    UI_CAT_NEXT_LOAD, UI_CAT_NEXT_START,
    UI_CAT_YES, UI_CAT_NO, UI_CAT_OK,
    UI_CAT_REFUSED,           // %s: the mod, %s: one of the four below
    UI_CAT_LEFT_OFF,          // %s: a mod a refused change turned off and could not turn on again; UI_CAT_REFUSED follows
    UI_CAT_REFUSED_WHY, UI_CAT_ORDER_WHY_LUA_LIMIT, UI_CAT_QUEUE_WHY_FILES, UI_CAT_JOB_WHY_CANT_WRITE,
    UI_CAT_PAD_OPEN,          // the banner on F1 > Mods
    UI_CAT_PAD_COUNTS, UI_CAT_PAD_COUNTS_ONE,   // %d, %d: the mods here, those on (ui_plural.h)
    // Notes for a mod's author (runtime/mod_catalog_notes.h): menu text
    UI_CAT_NOTE_JSON_EMPTY,
    UI_CAT_NOTE_JSON_TOP,
    UI_CAT_NOTE_JSON_COMMA,          // %s: } or ]
    UI_CAT_NOTE_JSON_LAST_COMMA,     // %s: } or ]
    UI_CAT_NOTE_JSON_KEY,
    UI_CAT_NOTE_JSON_COLON,          // %s: the key
    UI_CAT_NOTE_JSON_VALUE,
    UI_CAT_NOTE_JSON_QUOTE,
    UI_CAT_NOTE_JSON_CONTROL,
    UI_CAT_NOTE_JSON_ESCAPE,         // %s: as written
    UI_CAT_NOTE_JSON_NUMBER,         // %s: as written
    UI_CAT_NOTE_JSON_COMMENT,
    UI_CAT_NOTE_JSON_OPEN,           // %s: { or [
    UI_CAT_NOTE_JSON_AFTER,
    UI_CAT_NOTE_JSON_DEEP,           // %s: a number
    UI_CAT_NOTE_FILE_BIG,            // %s: a size, 1 MB
    UI_CAT_NOTE_FILE_NUL,
    UI_CAT_NOTE_FILE_BOM,            // in mod.ini, which is refused
    UI_CAT_NOTE_FILE_BOM_JSON,       // in mod.json, which is read
    UI_CAT_NOTE_FILE_UTF8,
    UI_CAT_NOTE_UNKNOWN,             // %s: a key
    UI_CAT_NOTE_MISSPELLED,          // %s: a key, %s: the likely one
    UI_CAT_NOTE_IN_CARD,             // %s: a key
    UI_CAT_NOTE_NOT_IN_CARD,         // %s: a key
    UI_CAT_NOTE_TWICE,               // %s: a key
    UI_CAT_NOTE_MISSING,             // %s: a key
    UI_CAT_NOTE_TYPE,                // %s: one of the eight below
    UI_CAT_NOTE_KIND_TEXT,
    UI_CAT_NOTE_KIND_WHOLE,
    UI_CAT_NOTE_KIND_BOOL,
    UI_CAT_NOTE_KIND_LIST,
    UI_CAT_NOTE_KIND_OBJECT,
    UI_CAT_NOTE_KIND_TEXT_LIST,
    UI_CAT_NOTE_KIND_TEXT_OBJECT,
    UI_CAT_NOTE_KIND_OPTION,
    UI_CAT_NOTE_LONG,                // %s: a number
    UI_CAT_NOTE_EMPTY_TEXT,
    UI_CAT_NOTE_MANY,                // %s: a number
    UI_CAT_NOTE_FEW,                 // %s: a number
    UI_CAT_NOTE_RANGE,               // %s, %s: the lowest and highest
    UI_CAT_NOTE_WORD,                // %s: as written
    UI_CAT_NOTE_WORD_LIST,           // %s: as written, %s: the words
    UI_CAT_NOTE_WORD_LIKELY,         // %s: as written, %s: the likely one
    UI_CAT_NOTE_ID,                  // %s: as written
    UI_CAT_NOTE_NAME,                // %s: as written
    UI_CAT_NOTE_TAG,                 // %s: as written
    UI_CAT_NOTE_LINK,
    UI_CAT_NOTE_PICTURE,             // %s: as written
    UI_CAT_NOTE_WEBP,                // %s: the file
    UI_CAT_NOTE_VERSION,             // %s: as written
    UI_CAT_NOTE_FORM,                // %s: as written, %s: the form
    UI_CAT_NOTE_NUMBERED,            // %s: a key
    UI_CAT_NOTE_SETTINGS,            // %s: why, English
    UI_CAT_NOTE_FOLDER_ID,           // %s: the id, %s: the folder
    UI_CAT_NOTE_SCRIPT_NAME,         // %s: as written
    UI_CAT_NOTE_SCRIPT_MISSING,      // %s: the file
    UI_CAT_NOTE_SCRIPT_BIG,          // %s: the file, %s: a size
    UI_CAT_NOTE_SCRIPT_COMPILED,     // %s: the file
    UI_CAT_NOTE_INI_LINE,
    UI_CAT_NOTE_DOES_NONE,           // what the game does because of it
    UI_CAT_NOTE_DOES_CUT,
    UI_CAT_NOTE_DOES_DEFAULT,
    UI_CAT_NOTE_DOES_VALUE,
    UI_CAT_NOTE_DOES_ENTRY,
    UI_CAT_NOTE_DOES_PAGE,
    UI_CAT_NOTE_DOES_RULES,
    UI_CAT_NOTE_DOES_STATE,
    UI_CAT_NOTE_DOES_SCRIPT,
    UI_CAT_NOTE_DOES_FILE,
    UI_CAT_NOTE_DOES_MOD,
    UI_CAT_CHECK_WAS,                   // %s: why, English
    UI_CAT_CHECK_RULES,                 // %s: why, English
    UI_CAT_CHECK_REQUIRES,              // %s: names
    UI_CAT_CHECK_OTHER_ID,              // %s: the id, %s: the folder
    UI_CAT_CHECK_SCRIPT_LINK,           // %s: a folder or file
    UI_CAT_CHECK_WASM_REQUIRES,
    UI_CAT_CHECK_WASM_API,
    UI_CAT_CHECK_WASM_FILE,             // %s: why, English
    UI_CAT_CHECK_DRAW_NAME,             // %s: as written
    UI_CAT_CHECK_DRAW_REQUIRES,
    UI_CAT_CHECK_MENU,                  // %s: why, English
    UI_CAT_CHECK_DOES_ALL_BUT_SCRIPT,   // as UI_CAT_NOTE_DOES_FILE, of a mod whose script runs all the same
    UI_TEXT_COUNT
} UiTextId;

// UTF-8 text for id in the language of ov_language(); English when the catalog has no row for that language.
const char *ui_text(UiTextId id);
// The same for an explicit catalog language ("en", "ja", "fr", "de", "it", "es", "nl", "pt", "zh-Hans",
// "zh-Hant", "ko"); an empty entry gives the English text.
const char *ui_text_in(const char *lang, UiTextId id);
// 1 when the row of lang has its own text for id (no fallback to English), for the probe.
int ui_text_defined(const char *lang, UiTextId id);
// The catalog language for a Switch language code ("en-GB" -> "en", "zh-CN" -> "zh-Hans", ...).
const char *ui_text_lang(const char *switch_code);

// Resolve the same system font for language detection, the menu and the spoils panel.
int menu_font_path(const char *lang, char *out, size_t cap, int *face);

// Menu text follows XCX_MENU_LANG live, or the system UI locale when unset.
const char *menu_text(UiTextId id);
// menu language in effect, for the probe.
const char *menu_lang(void);

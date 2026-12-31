// Text the host shows the player (runtime/ui_text.c): one catalog, keyed by stable ids. The software keyboard reads it
// in the game's language (ui_text); the menu and the performance overlay read it in the menu language (menu_text).
#pragma once
#include <stddef.h>
#include <stdint.h>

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
    UI_MENU_ONLINE_OFF, UI_MENU_ONLINE_SIMULATED, UI_MENU_ONLINE_COOP, UI_MENU_ONLINE_COOP_ALPHA, UI_MENU_ONLINE_HYBRID, UI_MENU_ONLINE_SOON, UI_MENU_ONLINE_ALPHA, UI_MENU_ONLINE_PENDING, UI_MENU_ONLINE_RESTART,
    UI_MENU_SIM_ACTIVITY, UI_MENU_SIM_ACTIVITY_DESC, UI_MENU_SIM_ACTIVITY_QUIET, UI_MENU_SIM_ACTIVITY_STEADY,
    UI_MENU_SIM_ACTIVITY_LIVELY, UI_MENU_SIM_ACTIVITY_OFF, UI_MENU_SIM_COOP_NOTE,
    UI_MENU_COOP_PLAYERS, UI_MENU_COOP_PLAYERS_DESC, UI_MENU_COOP_PLAYERS_NOTE,
    UI_MENU_COOP_NETWORK, UI_MENU_COOP_NETWORK_DESC, UI_MENU_COOP_PORT, UI_MENU_COOP_PORT_DESC, UI_MENU_COOP_PORT_ANY,
    UI_MENU_COOP_PORT_PROMPT, UI_MENU_COOP_PORT_BAD, UI_MENU_COOP_ADDRESS, UI_MENU_COOP_ADDRESS_DESC,
    UI_MENU_COOP_ADDRESS_WHEN, UI_MENU_COOP_ADDRESS_SET, UI_MENU_COOP_ADDRESS_NONE, UI_MENU_COOP_ADDRESS_PROMPT,
    UI_MENU_COOP_ADDRESS_BAD,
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
    UI_MENU_COLOR_CONTRAST, UI_MENU_COLOR_CONTRAST_DESC, UI_MENU_COLOR_SATURATION, UI_MENU_COLOR_SATURATION_DESC,
    UI_MENU_COLOR_HDR,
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
    UI_MENU_TARGET_LINES,
    UI_MENU_MOVED, UI_MENU_MOVED_DESC,   // where the row of a feature that is a mod now was

    // Sound
    UI_MENU_VOLUME, UI_MENU_VOLUME_DESC,
    UI_MENU_SPEAKER_SETUP, UI_MENU_SPEAKER_SETUP_DESC, UI_MENU_SPEAKER_STEREO, UI_MENU_SPEAKER_51,

    // Controls
    UI_MENU_MOTION, UI_MENU_MOTION_DESC,
    UI_MENU_GYRO_CALIBRATION, UI_MENU_GYRO_CALIBRATION_DESC,
    UI_MENU_GYRO_CALIBRATE, UI_MENU_GYRO_CALIBRATE_DESC,
    UI_MENU_GYRO_CALIBRATE_WAIT, UI_MENU_GYRO_CALIBRATED, UI_MENU_GYRO_CALIBRATE_FAILED, UI_MENU_GYRO_CALIBRATE_MOVED,
    UI_MENU_GYRO_AUTO_BIAS, UI_MENU_GYRO_AUTO_BIAS_DESC,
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
    UI_MODS_LOADING, UI_MODS_INSTALL,
    UI_MODS_UPDATE, UI_MODS_REMOVE, UI_MODS_STATE_LUA_LIMIT,
    UI_MODS_NEEDS, UI_MODS_NEEDS_BAD, UI_MODS_NUMBERED,
    UI_MODS_NOT_APPLIED, UI_MODS_WRONG_VERSION, UI_MODS_VERSIONS_BAD, UI_MODS_VARIANTS_BAD, UI_MODS_OVER, UI_MODS_BUILDING, UI_MODS_MAKING, UI_MODS_AGAIN, UI_MODS_READY, UI_MODS_ROOM, UI_MODS_UNBUILT, UI_MODS_NOTICE_ONE, UI_MODS_NOTICE_MANY,
    UI_MODS_NOTICE_MOVED,
    UI_MODS_STATE_PARTS,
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
    // The restart bar (ui/catalog_restart.cpp)
    UI_CAT_RESTART_BAR_ONE, UI_CAT_RESTART_BAR,   // "%d changes apply at the next start"
    UI_CAT_RESTART_MORE,        // after the names: ", and %d more"
    UI_CAT_RESTART_ASK, UI_CAT_RESTART_ASK_WHY,   // the question with a save loaded
    UI_CAT_RESTART_AFTER_SAVE, UI_CAT_RESTART_WITHOUT,   // its choices (and Cancel)
    UI_CAT_RESTART_WAITING, UI_CAT_RESTART_DONT,   // the bar while it waits for a save, and its button
    UI_CAT_RESTART_STARTING,    // the bar once it started
    UI_CAT_SAFE_TITLE,   // the box's heading
    UI_CAT_SAFE_MORE,      // "%s and %d more": the names shown, then how many more
    UI_CAT_SAFE_OK,
    UI_CAT_RESCUE_TITLE,
    UI_CAT_RESCUE_NONE,      // asked for in the menu, on the command line or on the controller
    UI_CAT_RESCUE_BY_KEY,    // left Shift was held
    UI_CAT_RESCUE_KEPT,
    UI_CAT_RESCUE_PLAY,      // the two answers
    UI_CAT_RESCUE_WITH,
    UI_CAT_RESCUE_FAILED,    // the game could not start again
    UI_CAT_RESCUE_LINE,      // over the catalog's tabs and F1 > Mods while such a start lasts
    UI_CAT_RESCUE_ON_NEXT,   // the head over the mods that are on, in place of "On now"
    UI_CAT_RESCUE_WITHOUT,   // the last row of F1 > Mods in a start with mods
    UI_CAT_RESCUE_WAITING,   // the restart bar while that restart waits for a save
    UI_CAT_RESCUE_UNSAVED,   // a notice in the corner: a save was refused, as the saves could not be copied first
    UI_CAT_RESCUE_SAFE_CHANGED,   // the safe start's box: what happened
    UI_CAT_RESCUE_SAFE_GOOD,   // and what it did; then a row for each kind of change, its mods at the right
    UI_CAT_RESCUE_SAFE_OFF,
    UI_CAT_RESCUE_SAFE_UPDATED,   // mods whose files changed since: the old ones are gone
    UI_CAT_RESCUE_SAFE_ON,
    UI_CAT_RESCUE_SAFE_SETTINGS,
    UI_CAT_RESCUE_SAFE_ORDER,
    UI_CAT_RESCUE_SAFE_CHEATS,
    UI_CAT_RESCUE_SAFE_AS_WAS,   // at the right of the load order
    UI_CAT_RESCUE_SAFE_AS_WERE,   // and of the cheats
    UI_CAT_RESCUE_SAFE_KEEP,   // the two answers
    UI_CAT_RESCUE_SAFE_UNDO,
    UI_CAT_RESCUE_SAFE_UNDONE,   // after the second
    UI_CAT_RESCUE_SAFE_UNDONE_PARTLY,   // the same, when a file had changed meanwhile and was left as it is
    UI_CAT_RESCUE_SAFE_BARE,   // a start without mods crashed as well
    UI_CAT_RESCUE_SAFE_BARE_LOADING,   // the same, while a save was loading
    UI_CAT_RESCUE_SAFE_BARE_REPORT,   // the line under both
    UI_CAT_RESCUE_SAFE_BY_CRASHES,   // in place of RESCUE_NONE: the start is without mods by itself
    UI_CAT_RESCUE_BACK,        // the row over "Restart without mods" in F1 > Mods, and the heading of what it says
    UI_CAT_RESCUE_BACK_SAME,   // pressed: nothing differs
    UI_CAT_RESCUE_BACK_NONE,   // pressed: no good setup is known
    UI_CAT_RESCUE_SAFE_ASKED,  // the safe start's box in the start after it, in place of SAFE_CHANGED and SAFE_GOOD
    UI_CAT_RESCUE_SAFE_ASKED_WHAT,
    UI_CAT_QUEUE_SAFE_BACK,       // the safe start's box: the mods that went back
    UI_CAT_HUNG_TITLE,   // the question after a start that hung, before any mod starts
    UI_CAT_HUNG_WHAT,
    UI_CAT_HUNG_WHY,
    UI_CAT_HUNG_USUAL,   // the two answers
    UI_CAT_HUNG_WITHOUT,
    // Why a mod of the library can't be installed here: beside a grayed Install
    UI_CAT_LIBRARY_UNMET,       // %s: the capability this game lacks or has off (docs/mod-state.md)
    UI_CAT_LIBRARY_NEWER,
    // A mod's settings page (docs/mod-settings.md)
    UI_MODS_SETTINGS_NEXT_START, UI_MODS_SETTINGS_CHANGED, UI_MODS_SETTINGS_REFUSED,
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
    UI_MODS_TURN_OFF,
    UI_MODS_MERGING,
    UI_MODS_MERGES_START,
    UI_MODS_UNDO, UI_MODS_UNDO_DESC, UI_MODS_RESTART,
    UI_MODS_RESTART_CONFIRM, UI_MODS_RESTART_NO, UI_MODS_RESTART_FAILED, UI_MODS_LIST_WRITE_FAILED, UI_MODS_AUTHOR_MODE,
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
    UI_COOP_PORT_BUSY,        // the port of a room cannot be listened on; %u is the port
    UI_COOP_KEPT_OUT, UI_COOP_KEPT_OUT_TOAST,   // the squad screen's answer while a mod that isn't for co-op runs: its window and its toast
    UI_MENU_UI_FIT, UI_MENU_UI_FIT_DESC, UI_MENU_UI_FIT_FULL, UI_MENU_UI_FIT_21_9, UI_MENU_UI_FIT_16_9,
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
    UI_UPD_GROUP, UI_UPD_CHECK, UI_UPD_CHECK_DESC, UI_UPD_DAILY, UI_UPD_LAUNCHER_NOTE, UI_UPD_TESTS, UI_UPD_TESTS_DESC,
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
    UI_UPD_CARD_GONE, UI_UPD_CARD_GONE_LINE, UI_UPD_CARD_GONE_PRESS,      // and when a downloaded release was withdrawn
    UI_UPD_WITHDRAWN,                                                     // the windows' line for it: its version
    // The character creator's Modify row and the rows of its window (runtime/creator_modify.c): drawn by the game, so in
    // the game's language (ui_text), every game language. Short: a row of the list holds about 20 Latin letters.
    UI_CREATOR_MODIFY, UI_CREATOR_SIZE, UI_CREATOR_SIDE, UI_CREATOR_UP, UI_CREATOR_FORWARD, UI_CREATOR_TILT, UI_CREATOR_RESET,
    // What's new (runtime/ui/update_ui.cpp upd_ui_whats_new): menu text, the window and the Game tab's row
    UI_WN_TITLE,              // "What's new in %s": the window's title tab
    UI_WN_NAME,               // "What's new": the button that opens it, and where F1's B leads after its Try it, Open or Credits
    UI_WN_TRY,                // a highlight's button and the footer hint: opens F1 on its setting's row, or on split screen's button
    UI_WN_OPEN,               // the same for one that names a window: opens the Mod Catalog or a mod's page
    UI_WN_THANKS,             // "Thanks to the people who made %s": over the release's contributors
    UI_WN_FEATURES,           // "New features": the tab with the highlights, their number after it
    UI_WN_MODS,               // "New mods": the tab with the mods that came with the release, their number after it
    UI_WN_EVERY,              // "Every change": the tab with all changes by area, or the heading over them when there are no tabs
    UI_WN_EARLIER,            // "Earlier releases": beside the key that shows their notes
    UI_WN_SKIPPED,            // "Releases you skipped: %s": their versions
    UI_WN_ROW, UI_WN_ROW_DESC,
    UI_SAVE_NEEDS_MOD,        // a row of the game's Save and Load screens: the mod its save needs (%s); English only, as the row's
                              // typeface has no Chinese characters
    // Saves that need a mod (runtime/mod_catalog_saves.h, runtime/ui/saves_ask.h): menu text
    UI_CAT_SN_THIS_ONE,        // %d saves need the mod of the page or the confirm: 1 of them
    UI_CAT_SN_THIS,            // %d many
    UI_CAT_SN_THESE_ONE,       // the same when several mods go off
    UI_CAT_SN_THESE,           // many
    UI_CAT_SN_EVERY,           // mod.json "saves_need" without a text of its own: which = every
    UI_CAT_SN_NEW,             // which = new
    UI_CAT_SN_MARKED,          // which = marked
    UI_CAT_SN_MORE,            // the confirm, over the names of mods whose sentence has no room
    UI_CAT_SN_REMOVE_ONE,   // the page's Remove question: 1 save needs the mod
    UI_CAT_SN_REMOVE,
    UI_CAT_SN_FORGET,          // why Forget this save's data is greyed
    UI_CAT_SN_BAD,             // a note for the mod's author: %s what the reader said (English)
    // the question before such a save loads (ui/saves_ask.h); %s: the mod
    UI_CAT_SN_ASK_OFF,         // one mod, off
    UI_CAT_SN_ASK_WAITS,       // on, waiting for the next start
    UI_CAT_SN_ASK_IDLE,        // on, and still not running
    UI_CAT_SN_ASK_GONE,        // not installed
    UI_CAT_SN_ASK_MANY,        // several mods: a line for each follows
    UI_CAT_SN_EACH_OFF,
    UI_CAT_SN_EACH_WAITS,
    UI_CAT_SN_EACH_IDLE,
    UI_CAT_SN_EACH_GONE,
    UI_CAT_SN_WITHOUT_ONE,     // what can go wrong without the mod
    UI_CAT_SN_WITHOUT,         // without the mods
    UI_CAT_SN_RESTARTS,        // what follows turning on
    UI_CAT_SN_UNSAVED,         // asked in the world, from the main menu's Load
    UI_CAT_SN_TURN_ON,         // the choices: one mod off
    UI_CAT_SN_TURN_ON_ALL,     // several off
    UI_CAT_SN_ANYWAY,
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
    UI_CAT_LIBRARY_TWEAKS_NAME,   // Fhav6X's Tweaks: the folded card
    UI_CAT_LIBRARY_TWEAKS_TAG,
    UI_CAT_LIBRARY_TWEAKS_P1,
    UI_CAT_LIBRARY_TWEAKS_P2,
    UI_CAT_LIBRARY_TWEAKS_P3,
    UI_CAT_BUNDLE_OLD_DATA,    // a part we no longer offer (mod_catalog_withdrawn.h), off: why its switch is greyed
    UI_CAT_BUNDLE_OLD_DATA_ON, // the same part still on: the attention reason (turning it off is allowed)
    UI_CAT_BUNDLE_TALK_SPOTS,    // another such part (the Tweaks' Earlier missions), off
    UI_CAT_BUNDLE_TALK_SPOTS_ON, // the same, still on
    UI_CAT_BUNDLE_PART_ALL,         // Fhav6X's Tweaks part "all" in the menu language (mod_catalog_part_names.h); no English: the library's name
    UI_CAT_BUNDLE_PART_PROBE,       // Fhav6X's Tweaks part "probe" in the menu language (mod_catalog_part_names.h); no English: the library's name
    UI_CAT_BUNDLE_PART_TREASURE,    // Fhav6X's Tweaks part "treasure-sensor" in the menu language (mod_catalog_part_names.h); no English: the library's name
    UI_CAT_BUNDLE_PART_TIMEATTACK,  // Fhav6X's Tweaks part "timeattack" in the menu language (mod_catalog_part_names.h); no English: the library's name
    UI_CAT_BUNDLE_PART_APPENDAGES,  // Fhav6X's Tweaks part "appendages" in the menu language (mod_catalog_part_names.h); no English: the library's name
    UI_CAT_BUNDLE_PART_MULTIGUNS,   // Fhav6X's Tweaks part "multiguns" in the menu language (mod_catalog_part_names.h); no English: the library's name
    UI_CAT_BUNDLE_PART_MISSIONS,    // Fhav6X's Tweaks part "missions" in the menu language (mod_catalog_part_names.h); no English: the library's name
    UI_CAT_LIBRARY_GROUP_TAG,     // a folded entry's tagline (%d: parts)
    UI_CAT_LIBRARY_GROUP_TAG_ONE, // ... when one part is here
    UI_CAT_LIBRARY_INCLUDES,      // an entry in parts that isn't installed: its parts' names (%s: the names, ", " between)
    UI_CAT_LIBRARY_FAILED,   // a job that failed (%s: the library's reason, English)
    UI_CAT_LIBRARY_OFFLINE,   // the library could not be read
    UI_CAT_P_COOP_NEVER,       // Compatibility: "coop": "never"
    UI_CAT_P_COOP_NEVER_LIVE,  // the same of a mod that switches while the game runs
    UI_CAT_KEPT_OUT,           // F1 > Game: why Co-op, Hybrid or Add a player can't be picked: such a mod runs (mod_catalog_running.h)
    UI_CAT_JOB_UPDATE,            // the page's bar, an update to be had: %s its version, the installed one
    UI_CAT_JOB_UPDATE_ONLY,       // the same when the installed copy names no version
    UI_CAT_JOB_WAITS_UPDATE,      // updated while it runs: %s the version that came
    UI_CAT_JOB_WAITS_UPDATE_PLAIN,
    UI_CAT_JOB_WAITS_SETTING,     // a setting read at start was changed
    UI_CAT_JOB_UPDATED,           // updated while it is off: %s the version that came
    UI_CAT_JOB_UPDATING,          // before the first bytes of an update
    UI_CAT_JOB_REMOVING,
    UI_CAT_JOB_NEED_PLAIN,        // a need that is not installed, after its name
    UI_CAT_JOB_NEED_LIBRARY,      // the library has it
    UI_CAT_JOB_NEED_SITE,         // %s: the site
    UI_CAT_JOB_NEED_UNMET,
    UI_CAT_JOB_NEED_VERSION,      // %s: the library's version, outside the range asked for
    UI_CAT_JOB_NEED_NOWHERE,
    UI_CAT_JOB_NEED_OFFLINE,
    UI_CAT_JOB_NEED_TOO_NEW,      // the library's list is of a later format
    UI_CAT_JOB_GET_FROM,          // a mod from another site: %s the site
    UI_CAT_JOB_GET_PAGE,          // the same without a known site
    UI_CAT_JOB_OTHER_SITE,
    UI_CAT_JOB_OPEN_PAGE,         // the button
    UI_CAT_JOB_OPENED,            // after it, over the address
    UI_CAT_JOB_NOT_OPENED,
    UI_CAT_JOB_WHY_OFFLINE,       // why an install, update or removal failed (mod_catalog_job.h CatWhy)
    UI_CAT_JOB_WHY_CHECKSUM,
    UI_CAT_JOB_WHY_SPACE,
    UI_CAT_JOB_WHY_IN_USE,
    UI_CAT_JOB_WHY_NEEDS_GAME,
    UI_CAT_JOB_WHY_NOT_LISTED,
    UI_CAT_JOB_WHY_KEPT_YOURS,
    UI_CAT_JOB_WHY_SAME_ID,
    UI_CAT_JOB_WHY_BAD_FILE,
    UI_CAT_JOB_WHY_LIST_TOO_NEW,  // the library's list, not a mod
    UI_CAT_JOB_CANT_INSTALL,      // a failure with no reason of its own; the library's message follows (IN_ENGLISH)
    UI_CAT_JOB_CANT_UPDATE,
    UI_CAT_JOB_CANT_REMOVE,
    UI_CAT_JOB_IN_ENGLISH,        // %s: the library's message, English
    UI_CAT_JOB_NEEDS_IT_ONE,      // the Remove question: %s the one mod that needs it
    UI_CAT_JOB_NEEDS_IT,          // %s: more than one, "A, B (off) and 2 more"
    UI_CAT_JOB_NEEDS_OFF,         // after a name there: the mod is off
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
    UI_CAT_REFUSED,           // %s: the mod, %s: one of the five below
    UI_CAT_LEFT_OFF,          // %s: a mod a refused change turned off and could not turn on again; UI_CAT_REFUSED follows
    UI_CAT_GRID_UPDATE, UI_CAT_GRID_UPDATE_TO,   // the tag on a card with an update; with its version (%s)
    UI_CAT_GRID_UPDATING, UI_CAT_GRID_REMOVING,   // a card's tag while the library works on it, no size known
    UI_CAT_GRID_BUSY,           // the note when the library works on another mod (%s: its name)
    UI_CAT_GRID_BUSY_READING,   // ... and when it reads its list
    UI_CAT_GRID_GET_FROM,       // a mod from another site: "Get it from %s" (Nexus Mods, GameBanana, github.com)
    UI_CAT_GRID_GET_ELSEWHERE,  // ... when the library gives no address
    UI_CAT_GRID_OTHER_SITE,     // ... the sentence in its box
    UI_CAT_GRID_OPEN_FAILED,    // ... when no browser could be started
    UI_CAT_GRID_OPEN_PAGE,      // ... its button
    UI_CAT_GET_COPIED,
    UI_CAT_GET_COPY_FAILED,
    UI_CAT_GET_THEN,            // ... what to do with the file once it is downloaded
    UI_CAT_GET_COPY,   // a mod from another site: the button, and how it went
    UI_CAT_GRID_CHIP_UPDATES,   // the filter chip of the mods with an update
    UI_CAT_CHIP_AVAILABLE,   // the chip of mods in the library that are not installed
    UI_CAT_GRID_READING,        // ... while its list is read
    UI_CAT_GRID_OFFLINE,        // the line over the cards while the library can't be reached
    UI_CAT_GRID_TOO_NEW,        // ... when its list has a later format than this build reads (no Retry)
    UI_CAT_GRID_RETRY,          // the button beside it, and the footer's X on a card whose install failed
    UI_CAT_INSTALL,   // an Available card's badge and the footer's X word on it
    UI_CAT_P_INSTALLING,   // mod page layout: the action bar while it downloads (%d: percent)
    UI_CAT_P_INSTALLING_WAIT,   // mod page layout: the action bar while it installs, no size known
    UI_CAT_P_UPDATING,   // mod page layout: the action bar while an update downloads (%d: percent)
    UI_CAT_P_REMOVED_HAND,   // over the cards once it is gone (%s: its name)
    UI_CAT_FILE_PAGE_NEWER,   // the page's bar
    UI_CAT_HEALTH_OK,
    UI_CAT_HOLD_REMOVE,         // Remove's button and hint on a pad: Y is held
    UI_CAT_JOB_HINT_RESTART,      // the footer's word for Restart now: short, so Back still fits at 1280x800
    UI_CAT_LIBRARY_HINT_INSTALL,   // the footer's X on an Available page
    UI_CAT_LIBRARY_UPDATED,   // after an update
    UI_CAT_PN_ITS_PAGE,       // mod page, beside the byline: opens the page of a mod that is not ours in the browser
    UI_CAT_PN_SITE_PAGE,      // ... on a site known by name (%s: GameBanana, Nexus Mods, GitHub)
    UI_CAT_PN_DOWNLOADED,     // mod page, Versions: the pill on a version that is here but not used
    UI_CAT_PN_BEFORE,         // mod page, Versions: the version before, when it has no number
    UI_CAT_P_FROM,   // mod page layout: the action bar: where it installs from (%s: Nexus Mods, GameBanana)
    UI_CAT_P_FROM_LIBRARY,   // mod page layout: the action bar: it installs from the mod library itself
    UI_CAT_P_NEEDS_FIRST,   // mod page layout: the action bar: a mod it needs that is not installed (%s)
    UI_CAT_P_REMOVE_ASK,   // mod page layout: the action bar's remove question (%s: the mod)
    UI_CAT_P_REMOVE_HAND,   // mod page layout: under the remove question: a mod added by hand
    UI_CAT_P_REMOVE_LIB,   // mod page layout: under the remove question: a library mod
    UI_CAT_P_SIZE,   // mod page layout: the action bar: the download's size (%.1f)
    UI_CAT_QUEUE_COMING,   // after a need's name: the queue brings it
    UI_CAT_TAB_CATALOG,
    UI_CAT_TAB_LOAD_ORDER,
    UI_CAT_LOAD_ORDER_NONE,
    UI_CAT_HINT_TABS,
    UI_CAT_PAD_ATTENTION,
    UI_CAT_PAD_ATTENTION_ONE,
    UI_CAT_PAD_ON,
    UI_CAT_PAD_NONE_ON,
    UI_CAT_PAD_ALL_ON,
    UI_CAT_PAGE_ALWAYS_ON,
    UI_CAT_REFUSED_WHY, UI_CAT_ORDER_WHY_LUA_LIMIT, UI_CAT_QUEUE_WHY_FILES, UI_CAT_WHY_COOP_ROOM, UI_CAT_JOB_WHY_CANT_WRITE, UI_CAT_JOB_WHY_SCRIPT,
    UI_CAT_FNOTE_ARCHIVE,         // %s: a file's name
    UI_CAT_FNOTE_HEAD,            // the box's head
    UI_CAT_FNOTE_LEFT_OUT,        // %d: the most mods the catalog lists, %d: those it doesn't
    UI_CAT_FNOTE_LINE,            // over the cards, %d: how many of these lines the box has
    UI_CAT_FNOTE_MORE,            // %d: lines the box has no room for
    UI_CAT_FNOTE_MOVED,           // %s: the mod's id
    UI_CAT_FNOTE_NAME,            // %s: a folder's name, here and below
    UI_CAT_FNOTE_NOT_MOVED,       // %s: "error 5"
    UI_CAT_FNOTE_NO_MOD,
    UI_CAT_FNOTE_OTHER_GAME,      // %s: its title ID
    UI_CAT_FNOTE_SCRIPTS_LIMIT,   // %s: the most, %s: mods
    UI_CAT_FNOTE_TWO_ROMFS,
    UI_CAT_FOLDER_FAILED,      // under the path and UI_CAT_FOLDER_OPEN
    UI_CAT_FOLDER_GAME_MODE,   // the same place, on a Steam Deck in Game Mode
    UI_CAT_FOLDER_HINT,        // under UI_CAT_FOLDER_LOOK, until it is pressed
    UI_CAT_FOLDER_LOOK,
    UI_CAT_FOLDER_LOOKED,
    UI_CAT_FOLDER_LOOKING,
    UI_CAT_FOLDER_OPEN,
    UI_CAT_LIBRARY_FOLDER_HEAD,   // F1 > Mods: lines about folders put in mods/ by hand, and the library's last message
    UI_CAT_ORDER_ALIKE,   // mod, file, same, of, mods
    UI_CAT_ORDER_BOTTOM,   // the same
    UI_CAT_ORDER_CELLS,   // mod, file, cells
    UI_CAT_ORDER_COPY,   // file, mod
    UI_CAT_ORDER_FAIL_GAME,   // file, reason
    UI_CAT_ORDER_FAIL_MOD,   // file, mod, the merge's English reason
    UI_CAT_ORDER_FILE_DATA,   // what a merged file holds
    UI_CAT_ORDER_FILE_MAP,
    UI_CAT_ORDER_FILE_PLACED,
    UI_CAT_ORDER_FILE_TEXT,
    UI_CAT_ORDER_HEAD,   // which mod wins
    UI_CAT_ORDER_IDS,   // the numbers
    UI_CAT_ORDER_LEFT,   // mod, file, the merge's English words
    UI_CAT_ORDER_MERGED,   // file, mods; the counts follow, ", " between
    UI_CAT_ORDER_MERGED_ONE,   // file
    UI_CAT_ORDER_MERGES,   // over the lines
    UI_CAT_ORDER_MORE,   // file, lines
    UI_CAT_ORDER_MORE_HEAD,   // %d lines
    UI_CAT_ORDER_NEXT,   // merged ahead
    UI_CAT_ORDER_NEXT_NONE,   // nothing to merge
    UI_CAT_ORDER_NONE,
    UI_CAT_ORDER_NOTE,   // the same
    UI_CAT_ORDER_NOTHING,   // mod, file, mods
    UI_CAT_ORDER_NO_CLASH,
    UI_CAT_ORDER_ONE,   // file, mod
    UI_CAT_ORDER_OWN_HINT,   // a row's note
    UI_CAT_ORDER_OWN_NONE,
    UI_CAT_ORDER_REPORT,   // first in it
    UI_CAT_ORDER_STALE,   // the list changed
    UI_CAT_ORDER_TAG_ALIKE,   // same, of
    UI_CAT_ORDER_TAG_CELLS,
    UI_CAT_ORDER_TAG_LEFT,
    UI_CAT_ORDER_TAG_NOTES,
    UI_CAT_ORDER_TAG_NOTHING,   // a row's note
    UI_CAT_ORDER_TOP,   // the buttons on the row under the mouse
    UI_CAT_ORDER_WHOLE,   // file, mod
    UI_CAT_ORDER_WINS,   // over the rows
    UI_CAT_ORDER_WON,
    UI_CAT_ORDER_CARRY,   // a mod is held
    UI_CAT_ORDER_ENDS,   // the same, LT / RT
    UI_CAT_ORDER_PUT_DOWN,   // the same, A
    UI_CAT_ORDER_PUT_BACK,   // the same, B
    UI_CAT_ORDER_PICK_UP,   // Load order's hints: a row
    UI_CAT_ORDER_TO_ENDS,   // the same, LT / RT
    UI_CAT_ORDER_NOTES,   // the same, on to its note; and on the note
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
    UI_CAT_NOTE_DOES_SAVES,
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
    UI_CAT_CHECK_DRAW_NONE,
    UI_CAT_CHECK_MENU,                  // %s: why, English
    UI_CAT_CHECK_DOES_ALL_BUT_SCRIPT,   // as UI_CAT_NOTE_DOES_FILE, of a mod whose script runs all the same
    // two mods that set the same values (mod_catalog_attention.c); TABLE: a data table in a player's words
    UI_CAT_LEFT_OUT, UI_CAT_CLASH_FYI_SAME, UI_CAT_CLASH_FYI_SAME_MORE, UI_CAT_CLASH_FYI_ALL,
    UI_CAT_CLASH_FYI_ALL_ABOVE, UI_CAT_CLASH_LOSES, UI_CAT_CLASH_WINS, UI_CAT_CLASH_MANY, UI_CAT_CLASH_ITEM,
    UI_CAT_QUEUE_CHECKING, UI_CAT_QUEUE_CHECK_LATER,
    UI_CAT_QUEUE_ASK,   // the question; %s: the mod
    UI_CAT_QUEUE_NEEDS_ONE,
    UI_CAT_QUEUE_NEEDS,
    UI_CAT_QUEUE_IN_ALL,   // after it; %s: a number
    UI_CAT_QUEUE_MB,   // a mod's download; %s: a number
    UI_CAT_QUEUE_NEEDED,   // %s: the size, as _MB
    UI_CAT_QUEUE_NEEDED_PLAIN,   // ... not known
    UI_CAT_QUEUE_UPDATED,
    UI_CAT_QUEUE_UPDATED_PLAIN,
    UI_CAT_QUEUE_TURNS_ON,
    UI_CAT_QUEUE_AND_MORE,   // rows left out
    UI_CAT_QUEUE_MORE_NOW,
    UI_CAT_QUEUE_YES_ON,
    UI_CAT_QUEUE_YES,
    UI_CAT_QUEUE_CANT,
    UI_CAT_QUEUE_CANT_VERSION,   // version, who, the range in words
    UI_CAT_QUEUE_CANT_CLASH,   // version, who, version
    UI_CAT_QUEUE_KEEPS_OLD,   // why an update can't be had: who, the version that is here
    UI_CAT_QUEUE_CANT_TOGETHER,
    UI_CAT_QUEUE_CANT_MANY,
    UI_CAT_QUEUE_GONE,   // the mod, the one that stops it, why
    UI_CAT_QUEUE_LEFT_OFF,   // the mod, why
    UI_CAT_QUEUE_WHY_MORE,
    UI_CAT_QUEUE_FULL,
    UI_CAT_QUEUE_STRIP,
    UI_CAT_QUEUE_STRIP_WAITS,
    UI_CAT_QUEUE_STRIP_PLACED,
    UI_CAT_QUEUE_BYTES,   // numbers
    UI_CAT_QUEUE_WAITING,   // a card's tag, its page's bar
    UI_CAT_QUEUE_FAIL_FETCH,
    UI_CAT_QUEUE_FAIL_PLACE,
    UI_CAT_QUEUE_NOTHING,
    UI_CAT_QUEUE_READY_ONE,
    UI_CAT_QUEUE_READY,
    UI_CAT_QUEUE_READY_SOME,
    UI_CAT_QUEUE_NEWS_READING,   // the Updates list, from here
    UI_CAT_QUEUE_NEWS_OFFLINE,
    UI_CAT_QUEUE_NEWS_NONE,
    UI_CAT_QUEUE_UPD_ONE,
    UI_CAT_QUEUE_UPD,
    UI_CAT_QUEUE_UPD_NO,
    UI_CAT_QUEUE_UPD_ALL,
    UI_CAT_QUEUE_UPD_THIS,
    UI_CAT_QUEUE_UPD_DONE,
    UI_CAT_QUEUE_UPD_BY_HAND,
    UI_CAT_QUEUE_UPD_WENT_BACK,   // the player or the safe start went back from the version this update brings
    UI_CAT_QUEUE_ASK_UPDATE,
    UI_CAT_QUEUE_CANT_UPDATE,
    UI_CAT_QUEUE_TRY,
    UI_CAT_QUEUE_BACK_PLAIN,      // the button on the version before
    UI_CAT_QUEUE_STAY,            // the button while another version waits for the next start: %s the one that runs
    UI_CAT_QUEUE_STAY_PLAIN,
    UI_CAT_QUEUE_WAITS_BACK,      // %s the version before
    UI_CAT_QUEUE_WAITS_BACK_PLAIN,
    UI_CAT_QUEUE_DAMAGED,         // after "That didn't work: ": the new or the kept version that waited for this start
    UI_CAT_QUEUE_TOUCHED,         // the same three ways: the installed copy was changed by hand or by XCX Setup
    UI_CAT_QUEUE_WITH,            // another mod of the same group was left out
    UI_CAT_QUEUE_LOST,            // the file that says what waits was damaged
    UI_CAT_SETS_RUNS_SCRIPT,      // at a mod in a list of what is installed or turned on
    // the Collections tab (ui/catalog_collections_tab.cpp), from here
    UI_CAT_TAB_COLLECTIONS,
    UI_CAT_SETS_TURN_ON, UI_CAT_SETS_ON_OF, UI_CAT_SETS_BY, UI_CAT_SETS_SHIPPED, UI_CAT_SETS_NO_COLLECTIONS,
    UI_CAT_SETS_TURN_ON_ASK, UI_CAT_SETS_NOTHING, UI_CAT_SETS_NEXT_START, UI_CAT_SETS_CANT, UI_CAT_SETS_ALL_OFF_NOTE,
    // the catalog's own two
    UI_CAT_SHELF_CORE_NAME, UI_CAT_SHELF_CORE_PITCH, UI_CAT_SHELF_CLASSIC_NAME, UI_CAT_SHELF_CLASSIC_PITCH,
    UI_CAT_SHELF_CLASSIC_BY,
    // headings of the box that asks, and what is wrong with a mod in it
    UI_CAT_PLAN_DIFF_ON, UI_CAT_PLAN_DIFF_OFF, UI_CAT_PLAN_DIFF_NEXT_LOAD, UI_CAT_PLAN_DIFF_VERSION,
    UI_CAT_PLAN_HAS_VERSION, UI_CAT_PLAN_CONFLICTS, UI_CAT_SETUP_NOT_INSTALLED_ID,
    // The Profiles tab (ui/catalog_profiles_tab.cpp, mod_catalog_profiles.c)
    UI_CAT_TAB_PROFILES,
    // ... the lists of changes
    UI_CAT_PLAN_DIFF_BLOCKED, UI_CAT_PLAN_DIFF_SETTINGS,
    UI_CAT_ORDER_DIFF_LATER,   // a script mod that has not started
    UI_CAT_PLAN_DIFF_ORDER, UI_CAT_PLAN_NOT_INSTALLED,
    UI_CAT_ORDER_DEFAULT,   // the value a mod's page gives
    // ... the tab
    UI_CAT_SETS_MODS,
    UI_CAT_SETS_ON_IN,   // the profile, how many mods
    UI_CAT_SETS_NONE_ON, UI_CAT_SETS_NO_PROFILES, UI_CAT_SETS_CHANGES, UI_CAT_SETS_SAME, UI_CAT_SETUP_NOTHING,
    UI_CAT_SETUP_CANT_BLOCKED,   // the mod
    UI_CAT_SETS_SET_CODE,   // a short code of the setup now
    UI_CAT_SETS_SELECT, UI_CAT_SETS_APPLY, UI_CAT_SETS_SAVE_AS, UI_CAT_ORDER_RENAME, UI_CAT_SETS_DELETE, UI_CAT_SETS_ALL_OFF,
    // ... its boxes
    UI_CAT_SETS_APPLY_ASK, UI_CAT_SETS_APPLY_NOTE,
    UI_CAT_SETUP_APPLY_KEPT,   // the name it is kept under
    UI_CAT_SETS_ORDER_NEXT, UI_CAT_SETS_ALL_OFF_ASK, UI_CAT_SETS_ALL_OFF_NAME,
    UI_CAT_SETS_NO_BEFORE,   // the setup now can't be saved, before another is applied
    UI_CAT_SETS_NO_BEFORE_YES, UI_CAT_SETS_DELETE_ASK, UI_CAT_SETS_NAME_PROMPT,
    UI_CAT_ORDER_REPLACE_ASK,   // saving under a name in use
    UI_CAT_ORDER_REPLACE_NOTE, UI_CAT_ORDER_REPLACE, UI_CAT_ORDER_OTHER_NAME,
    // ... what it did
    UI_CAT_SETS_APPLIED, UI_CAT_SETS_APPLY_PARTLY, UI_CAT_SETS_APPLY_PARTLY_ONE, UI_CAT_SETS_APPLY_FAILED,
    UI_CAT_SETS_NOT_KEPT,   // after an apply that went well otherwise
    UI_CAT_SETS_ENDED,   // %d: installs of the setup before that hadn't come yet
    UI_CAT_SETUP_LEFT_OUT,   // after "Applied ...", as the next three: the mods
    UI_CAT_ORDER_LATER,
    UI_CAT_ORDER_OFF_KEPT,   // mods that are off now
    UI_CAT_ORDER_KEPT, UI_CAT_SETS_SAVED, UI_CAT_SETS_SAVE_FAILED, UI_CAT_SETS_FULL, UI_CAT_ORDER_RENAMED, UI_CAT_ORDER_RENAME_FAILED, UI_CAT_ORDER_NAME_USED,
    // ... the setup kept before an apply
    UI_CAT_SETUP_BEFORE, UI_CAT_SETUP_BEFORE_NOTE,
    UI_CAT_ORDER_BACK,   // the setup kept when the kept one is applied
    UI_CAT_ORDER_BACK_NOTE,
    // how it went: the first line, then the second with those that apply and what stands between them
    UI_CAT_COLL_TURNED, UI_CAT_COLL_NOTHING, UI_CAT_COLL_ALREADY, UI_CAT_COLL_MISSING, UI_CAT_COLL_OTHER,
    UI_CAT_COLL_CANNOT, UI_CAT_COLL_BETWEEN,
    // turning one off; WHY_*: why a mod stays on; NO_NOTE: every mod of it is on, but not through it; PARTS: %s a folded card, whose parts are not kept
    UI_CAT_COLL_OFF_ASK, UI_CAT_COLL_OFF_NONE, UI_CAT_COLL_STAYS, UI_CAT_COLL_WHY_BEFORE, UI_CAT_COLL_WHY_ALSO,
    UI_CAT_COLL_WHY_NEEDED, UI_CAT_COLL_NO_NOTE, UI_CAT_COLL_PARTS,
    // the two lines after it
    UI_CAT_COLL_TURNED_OFF, UI_CAT_COLL_NOTHING_OFF, UI_CAT_COLL_STILL_ON, UI_CAT_COLL_CANNOT_OFF,
    // heading for what comes from the library, and the answer that leaves those out
    UI_CAT_QUEUE_COLL_GETS, UI_CAT_QUEUE_COLL_HERE,
    // after a mod's name: why it can't be installed with the others; VERSION: the library's, the range in words
    UI_CAT_QUEUE_NO_NOWHERE, UI_CAT_QUEUE_NO_OFFLINE, UI_CAT_QUEUE_NO_TOO_NEW, UI_CAT_QUEUE_NO_READING,
    UI_CAT_QUEUE_NO_VERSION, UI_CAT_QUEUE_NO_SITE, UI_CAT_QUEUE_NO_UNMET, UI_CAT_QUEUE_NO_OFF,
    UI_CAT_CLASH_ACK, UI_CAT_CLASH_ACKED, UI_CAT_CLASH_UNDO, UI_CAT_CLASH_TABLE, UI_CAT_TABLE_SQUAD_MISSIONS,
    UI_CAT_TABLE_SQUAD_TIME, UI_CAT_TABLE_SQUAD_LEVELS, UI_CAT_TABLE_SQUAD_REWARDS, UI_CAT_TABLE_SQUAD_CREDITS,
    UI_CAT_TABLE_SQUAD_EXP, UI_CAT_TABLE_SQUAD_ITEMS, UI_CAT_TABLE_SQUAD_TASKS, UI_CAT_TABLE_SQUAD_PROGRESS,
    UI_CAT_TABLE_ARTS, UI_CAT_TABLE_SKELL_ARTS, UI_CAT_TABLE_ARTS_LEARN, UI_CAT_TABLE_EFFECTS, UI_CAT_TABLE_AFFIXES,
    UI_CAT_TABLE_GOLD_BOXES, UI_CAT_TABLE_DROPS, UI_CAT_TABLE_MISSION_REWARDS, UI_CAT_TABLE_CONDITIONS,
    UI_CAT_TABLE_PROBES, UI_CAT_TABLE_PROBE_PRICES, UI_CAT_TABLE_WEAPONS, UI_CAT_TABLE_WEAPON_DAMAGE,
    UI_CAT_TABLE_ARMOR, UI_CAT_TABLE_ENEMIES, UI_CAT_TABLE_SKELLS, UI_CAT_TABLE_CLASS_GROWTH,
    UI_CAT_TABLE_ONLINE_MISSIONS, UI_CAT_TABLE_BLUEPRINTS, UI_CAT_TABLE_WEAPON_SHOP, UI_CAT_TABLE_SEGMENTS,
    UI_CAT_TABLE_BATTLE_MUSIC, UI_CAT_TABLE_MENUS, UI_CAT_TABLE_TEXTS,
    // a Lua mod's settings on its page (mod_catalog_lua.c)
    UI_CAT_PAGE_NO_SETTINGS, UI_CAT_JOB_LUA_OFF, UI_CAT_JOB_LUA_OFF_NOW, UI_CAT_LUA_NEXT_START, UI_CAT_LUA_STARTING,
    UI_CAT_LUA_STOPPED, UI_CAT_LUA_BLOCKED,
    UI_CAT_LUA_ACTIONS, UI_CAT_LUA_ACTIONS_NOTE, UI_CAT_LUA_RETRY, UI_CAT_LUA_APPLYING, UI_CAT_LUA_PENDING_WORK,
    // the Settings tab of a mod's page: why its rows are greyed, "Forget this save's data", the tab with its count (%d),
    // and the line of a mod in the Cheats category (PARTS: %s the names of its parts that are)
    UI_CAT_PAGE_GREY_OFF, UI_CAT_PAGE_GREY_ELSEWHERE, UI_CAT_PAGE_FORGET, UI_CAT_PAGE_FORGET_NONE,
    UI_CAT_PAGE_FORGET_ASK, UI_CAT_PAGE_FORGET_BODY, UI_CAT_PAGE_FORGET_YES, UI_CAT_PAGE_FORGOT, UI_CAT_PAGE_FORGOT_ONE,
    UI_CAT_OFF_LINE, UI_CAT_P_TAB_SETTINGS, UI_CAT_P_TAB_SETTINGS_NONE, UI_CAT_P_CASUAL, UI_CAT_P_CASUAL_PARTS,
    UI_CAT_SETUP_MORE,         // "%s and %d more": the names, and how many more
    UI_CAT_LANG_LINE,   // %s: one of the languages below, as it reads in this sentence
    UI_CAT_LANG_EN,
    UI_CAT_LANG_JA,
    UI_CAT_LANG_FR,
    UI_CAT_LANG_ES,
    UI_CAT_LANG_DE,
    UI_CAT_LANG_IT,
    UI_CAT_LANG_ZH_HANS,
    UI_CAT_LANG_ZH_HANT,
    UI_CAT_LANG_KO,
    UI_CAT_BADGE_BUILTIN,
    UI_CAT_BADGE_SAVE_SAFE,    // CatRow.saves_safe
    UI_CAT_BADGE_LIBRARY,
    UI_CAT_PAGE_WHAT_IT_DOES,
    UI_CAT_PAGE_ADDS,
    UI_CAT_PAGE_ADDS_FEATURE,
    UI_CAT_PAGE_ADDS_FEATURE_TEXT,
    UI_CAT_PAGE_ADDS_SETTINGS, UI_CAT_PAGE_ADDS_SETTINGS_TEXT, UI_CAT_PAGE_ADDS_SETTINGS_ONE,
    UI_CAT_PAGE_ADDS_TUTORIAL,
    UI_CAT_PAGE_ADDS_TUTORIAL_TEXT,
    UI_CAT_PAGE_ADDS_SCRIPT,
    UI_CAT_PAGE_ADDS_SCRIPT_TEXT,
    UI_CAT_PAGE_ADDS_FILES,
    UI_CAT_PAGE_ADDS_FILES_TEXT,
    UI_CAT_PAGE_ADDS_FILES_RANK,
    UI_CAT_PAGE_ADDS_PARTS,
    UI_CAT_PAGE_ADDS_PARTS_TEXT,
    UI_CAT_PAGE_ADDS_LIBRARY_TEXT,
    UI_CAT_PAGE_CLASH_OFF,
    UI_CAT_PAGE_DEP_ON,
    UI_CAT_PAGE_DEP_OFF,
    UI_CAT_PAGE_DEP_VERSION,
    UI_CAT_PAGE_DEP_CLASH,
    UI_CAT_PAGE_COMPAT,
    UI_CAT_PAGE_HEALTH_OK,
    UI_CAT_PAGE_HEALTH_NOTE,
    UI_CAT_PAGE_COOP_BOTH,
    UI_CAT_PAGE_COOP_LOCAL,
    UI_CAT_PAGE_APPLIES_LIVE,
    UI_CAT_PAGE_APPLIES_AREA,
    UI_CAT_PAGE_APPLIES_LOAD,
    UI_CAT_PAGE_APPLIES_RESTART,
    UI_CAT_PAGE_LINKS,
    UI_CAT_PAGE_LINK_DOCS,
    UI_CAT_PAGE_LINK_SOURCE,
    UI_CAT_PAGE_LINK_SUPPORT,
    UI_CAT_PAGE_TUT_UNREADABLE,     // its viewer (ui/catalog_tutorial.cpp)
    UI_CAT_PAGE_TUT_NO_PICTURE,
    UI_CAT_PAGE_TUT_PAGE_OF,        // %d the page, %d of how many
    UI_CAT_PAGE_TUT_HINT_PAGES,
    UI_CAT_PAGE_VERSION,
    UI_CAT_PAGE_SHOW_ME, UI_CAT_PAGE_HINT_CHANGE, UI_CAT_P_HINT_CHOOSE,   // the Settings tab's button and its footer
    UI_CAT_PAGE_HINT_ON_OFF,
    UI_CAT_PAGE_HINT_SHOW_ME,
    UI_CAT_PAGE_ADDS_PARTS_ONE,
    UI_CAT_LIBRARY_BADGE_SOURCE,   // the page's badge: where it came from (%s: a source name)
    UI_CAT_LIBRARY_HOMEPAGE,   // its page (%s: a URL)
    UI_CAT_MEDIA_VIDEO,   // the mod page: the card's video link, shown as text (%s: the link)
    UI_CAT_P_TAB_OVERVIEW,   // mod page layout: the first of the page's tabs (LT / RT)
    UI_CAT_P_TAB_CHANGELOG,   // mod page layout: the Versions tab
    UI_CAT_P_TAB_CREDITS,   // mod page layout: the Credits tab
    UI_CAT_P_NOT_INSTALLED,   // mod page layout: the action bar of an Available mod
    UI_CAT_P_OFF_LINE,   // mod page layout: the action bar of an Off mod, after the X cap
    UI_CAT_P_ON_SAVE,   // mod page layout: the action bar: its progress is kept per save
    UI_CAT_P_AT_ONCE,   // mod page layout: the action bar: when a change takes effect
    UI_CAT_P_AT_AREA,   // mod page layout: the action bar: when a change takes effect
    UI_CAT_P_AT_LOAD,   // mod page layout: the action bar: when a change takes effect
    UI_CAT_P_AT_START,   // mod page layout: the action bar: when a change takes effect
    UI_CAT_P_BUILTIN_LINE,   // mod page layout: the action bar of a built-in mod or our feature
    UI_CAT_P_MAKING,   // on its card and in the action bar: on, and the game still makes its library or files
    UI_CAT_P_MAKING_LINE,   // mod page layout: the action bar: the line under it
    UI_CAT_P_ON_NEXT_START,   // mod page layout: the action bar: turned on, waits for the next start
    UI_CAT_P_OFF_NEXT_START,   // mod page layout: the action bar: turned off, waits for the next start
    UI_CAT_P_ON_NEXT_LOAD,   // mod page layout: the action bar: turned on, waits for a save to load
    UI_CAT_P_OFF_NEXT_LOAD,   // mod page layout: the action bar: turned off, waits for a save to load
    UI_CAT_P_UNDO,   // mod page layout: the action bar of a waiting change, after the X cap
    UI_CAT_P_SEE_COMPAT,   // mod page layout: the action bar of a mod that can't turn on
    UI_CAT_P_CANT_ON,   // mod page layout: the action bar of a mod that can't turn on, with no reason given
    UI_CAT_P_PERFORMANCE,   // mod page layout: the right pane's heading
    UI_CAT_P_DECK,   // mod page layout: Performance: a Steam Deck measurement (%s: the card's words)
    UI_CAT_P_NEEDS,   // mod page layout: Compatibility: a mod it needs (%s: name, version and state)
    UI_CAT_P_CLASHES,   // mod page layout: Compatibility: a mod it clashes with (%s)
    UI_CAT_P_PIC_OF,   // mod page layout: the gallery: which picture (%d of %d)
    UI_CAT_P_PIC_OF_CAP,   // mod page layout: the gallery: which picture and its caption
    UI_CAT_P_VIDEO,   // mod page layout: the badge on the video's thumbnail
    UI_CAT_P_VIDEO_LINE,   // mod page layout: the gallery: the video link (%s)
    UI_CAT_P_DOC_CUT,   // mod page layout: Overview / Changelog: the file is longer than the page shows
    UI_CAT_P_CALLOUT_TIP,   // mod page layout: Overview: a README's > [!TIP] / [!NOTE] / [!WARNING] label
    UI_CAT_P_CALLOUT_NOTE,   // mod page layout: Overview: a README's > [!TIP] / [!NOTE] / [!WARNING] label
    UI_CAT_P_CALLOUT_WARNING,   // mod page layout: Overview: a README's > [!TIP] / [!NOTE] / [!WARNING] label
    UI_CAT_P_WHY_KICKER,   // mod page layout: Overview: the small label over the signer of a README's "why" card (drawn upper case)
    UI_CAT_P_WORKS_MISSING,    // mod page layout: Overview: a works-with partner that is not installed (its state chip)
    UI_CAT_P_WORKS_OPTIONAL,   // mod page layout: Overview: the line under a works-with partner: never needed
    UI_CAT_P_NO_CHANGELOG,   // mod page layout: Versions: a mod with no CHANGELOG.md
    UI_CAT_P_CHANGELOG_AVAIL,   // mod page layout: Versions: a mod not installed yet
    UI_CAT_P_ACTIVE_PILL,   // mod page layout: Versions: the pill on the version that is used
    UI_CAT_P_MADE_BY,   // mod page layout: Credits: the authors
    UI_CAT_P_NO_AUTHOR,   // mod page layout: Credits: a mod that names nobody at all
    UI_CAT_P_CREDIT_TESTERS,   // mod page layout: Credits: a mod.json credits group
    UI_CAT_P_CREDIT_INSPIRATION,   // mod page layout: Credits: a mod.json credits group
    UI_CAT_P_CREDIT_THANKS,   // mod page layout: Credits: a mod.json credits group
    UI_CAT_P_CREDIT_TRANSLATION,   // mod page layout: Credits: a mod.json credits group
    UI_CAT_P_CREDIT_ART,   // mod page layout: Credits: a mod.json credits group
    UI_CAT_P_CREDIT_CODE,   // mod page layout: Credits: a mod.json credits group
    UI_CAT_P_HINT_TABS,   // mod page layout: footer
    UI_CAT_P_HINT_SCROLL,   // mod page layout: footer
    UI_CAT_P_HINT_FULL,   // mod page layout: footer: a gallery picture full screen
    UI_CAT_P_HINT_OPEN,   // mod page layout: footer: open a linked mod's page
    UI_CAT_P_HINT_CLOSE,   // mod page layout: footer: close the full-screen picture
    UI_CAT_P_HINT_SECTIONS,   // mod page layout: footer: jump between a README's sections
    UI_CAT_P_AUTHOR_MODS,     // mod page: the byline's count of the author's mods in the catalog (%d; many)
    UI_CAT_P_AUTHOR_MODS_ONE, // ... the one form
    UI_CAT_P_HINT_MORE_BY,    // mod page: footer: the grid with only this author's mods (%s the author)
    UI_CAT_PN_WHOLE,          // mod page of a mod in parts: the bar's state (%s: On, Off, ...), as its switch is every part's
    UI_CAT_PN_HINT_WHOLE,     // ... footer: X away from a part's row
    UI_CAT_PN_WHOLE_LINE,     // ... under it, while X is the part's the cursor is on
    UI_CAT_PN_HINT_PART,      // ... footer: X on a part's row
    UI_CAT_FILE_PARTS,   // heading of an entry's parts
    UI_CAT_LIBRARY_PART_IN_ALL,   // a part greyed because a part holding it is on (%s: that part)
    UI_CAT_LIBRARY_EVERY_PART,   // what On turns on when no part holds the others
    UI_CAT_LIBRARY_GROUP_MOD_DESC,   // above a folded page's parts (%s: what On turns on)
    UI_CAT_PARTS_REMOVE,   // heading
    UI_CAT_PARTS_REMOVE_DESC,
    UI_CAT_PARTS_REMOVE_LAST,
    UI_CAT_PARTS_KEEPS,   // in the question
    UI_CAT_MEDIA_AUTHOR,  // the mod page, a hand-installed mod: a picture past a limit (%s: the file, %s: why, English)
    UI_CAT_MEDIA_HINT_PICTURES,   // the mod page's footer: its pictures
    UI_CAT_COOP_PAGE,    // the mod page: no co-op declaration (still treated as needing both players)
    UI_CAT_NOTE_AT_LINE,             // %s: mod.json, %d
    UI_CAT_NOTE_TIMES,               // %s: a note, %d
    UI_CAT_JOB_AUTHOR,            // over the notes about a hand-installed mod's files (mod_catalog_notes.h)
    UI_CAT_JOB_AUTHOR_SHOW,       // the row that opens the others: %d how many
    UI_CAT_JOB_AUTHOR_FEWER,      // the same row, open
    UI_CAT_JOB_AUTHOR_MORE,       // under them all: %d that found no room
    UI_CAT_LIBRARY_BADGE_LIBRARY,   // the same on the mod's page
    UI_CAT_BACK_HEAD,   // a mod's page, Versions: over the versions that are on this PC
    UI_CAT_BACK_LINE,   // under it
    UI_CAT_FILE_INSTALLED,   // beside the mod's name
    UI_CAT_QUEUE_SAME_FILE,       // %s: installed from a file while the same file is in the queue
    UI_CAT_FILE_PARTS_HERE,   // beside it: how many are here, of how many
    UI_CAT_FILE_FOUND,   // a part, and the page's bar
    UI_CAT_FILE_FOUND_MODS,   // ... in the mods folder
    UI_CAT_FILE_NOT,   // a part
    UI_CAT_FILE_HELD,   // a part another one that is here holds; %s: that part
    UI_CAT_FILE_OLD,   // a part, installed
    UI_CAT_FILE_NEWER,   // a part, installed: its newer file was found
    UI_CAT_FILE_INSTALL_N,   // the button; %d: 2 or more
    UI_CAT_FILE_REST_ONE,   // one part is still on the page
    UI_CAT_FILE_REST,   // %d of them
    UI_CAT_FILE_OTHER,   // a file with the right name and other content; %s: its name
    UI_CAT_FILE_OTHER_MODS,   // ... in the mods folder
    UI_CAT_FILE_OTHER_WHY,   // the line under it
    UI_CAT_FILE_GONE,   // Install, and the file isn't there any more
    UI_CAT_FILE_WHY_DAMAGED,   // why a file can't be installed, from here
    UI_CAT_FILE_WHY_OPEN,
    UI_CAT_FILE_WHY_KIND,
    UI_CAT_FILE_WHY_TWICE,
    UI_CAT_FILE_WHY_LOCKED,
    UI_CAT_FILE_WHY_VOLUME,
    UI_CAT_FILE_WHY_METHOD,
    UI_CAT_FILE_WHY_MEMORY,   // a 7z or RAR packed with a very large dictionary
    UI_CAT_FILE_WHY_BIG_FILE,   // a zip with a compressed file of about 1 GB or more
    UI_CAT_FILE_WHY_UNSAFE,
    UI_CAT_FILE_WHY_LARGE,
    UI_CAT_FILE_WHY_CHANGED,
    UI_CAT_FILE_WHY_READER,
    UI_CAT_FILE_WHY_INNER,
    UI_CAT_FILE_WHY_SEVERAL,
    UI_CAT_FILE_WHY_OTHER_GAME,
    UI_CAT_FILE_WHY_NO_FILES,
    UI_CAT_FILE_WHY_NO_GAME,
    UI_CAT_FILE_WHY_SCRIPT,
    UI_CAT_FILE_WHY_LISTED,
    UI_CAT_FILE_FROM_FILE,   // the button in the catalog's footer line, and its box
    UI_CAT_FILE_LIST_HINT,   // under the list
    UI_CAT_FILE_LOOKING,   // before the first look is done
    UI_CAT_FILE_NONE,   // an empty list
    UI_CAT_FILE_NONE_THEN,   // under it
    UI_CAT_FILE_IN_DOWNLOADS,   // where a file is
    UI_CAT_FILE_IN_MODS,
    UI_CAT_FILE_TODAY,   // a file's date
    UI_CAT_FILE_ROW_STRANGER,   // what a file of the list is, from here
    UI_CAT_FILE_ROW_LISTED,
    UI_CAT_FILE_ROW_HERE,
    UI_CAT_FILE_ROW_NO_ARCHIVE,
    UI_CAT_FILE_ROW_BAD,   // its reading failed
    UI_CAT_FILE_ROW_READING,
    UI_CAT_FILE_CHOOSE,   // button hint
    UI_CAT_FILE_LOOK,   // button hint
    UI_CAT_FILE_UNCHECKED,   // the one warning about a file the library doesn't know
    UI_CAT_FILE_FILES,   // what goes in, from here
    UI_CAT_FILE_COUNT,   // beside it; %s: their size
    UI_CAT_FILE_CHEATS,
    UI_CAT_FILE_OWN,   // its page, pictures, settings
    UI_CAT_FILE_LEFT,   // what isn't installed
    UI_CAT_FILE_NOTHING,
    UI_CAT_FILE_MATCHES_NOTHING,   // one of them
    UI_CAT_FILE_REPLACES,   // the mod is here already
    UI_CAT_FILE_BESIDE,   // %s: an installed mod of the same name that is another one
    UI_CAT_FILE_STAYS,
    UI_CAT_FILE_VERSIONS,   // above the folders of an archive
    UI_CAT_FILE_SHOW,   // button
    UI_CAT_FILE_CANT,   // %s: the file
    UI_CAT_FILE_UPDATE_ASK,   // %s: an installed mod the file may be another version of
    UI_CAT_FILE_UPDATE_WHICH,   // the same with several; %s: the file
    UI_CAT_FILE_UPDATE_CHOOSE,   // above their names
    UI_CAT_FILE_THIS,   // beside the file's
    UI_CAT_FILE_OLDER,
    UI_CAT_FILE_SEPARATE,   // button
    UI_CAT_OLDVER_KEPT,   // a mod's data tables; %d: rows, 20 or more
    UI_CAT_OLDVER_OLD,   // the same, and some can't be kept (UI_CAT_OLDVER_LOST follows)
    UI_CAT_OLDVER_FEW,   // %d: rows, 2 or more: too few to say why
    UI_CAT_OLDVER_ONE,   // one row
    UI_CAT_OLDVER_PARTS,   // whole tables or columns
    UI_CAT_OLDVER_LOST,
    UI_CAT_OLDVER_LOOKING,   // in their place while the tables are looked at
    UI_CAT_OLDVER_LIBRARY,   // %s: a mod's name and version
    UI_CAT_OLDVER_DOWNLOADS,   // %s: a file's name
    UI_CAT_PARTS_INTRO,   // %s: the site
    UI_CAT_PARTS_GET,   // heading
    UI_CAT_PARTS_FILE,   // a file's name, its size
    UI_CAT_PARTS_FILE_SIZE,   // a file without a name
    UI_CAT_PARTS_KB,   // a file below 1 MB
    UI_CAT_PARTS_OPENS,
    UI_CAT_PARTS_OPENS_AT,   // a page on another site than the mod's: its host
    UI_CAT_PARTS_WHERE,
    UI_CAT_STRIP_PLACE,         // over a mod's page, beside its name: its place in the list ("4 of 23")
    UI_CAT_HINT_OPEN,
    // Game tab's Stats window (runtime/playtime.c). HM takes hours (%llu) and minutes (%02u).
    UI_MENU_STATS, UI_MENU_PLAY_TIME, UI_MENU_PLAY_TIME_DESC, UI_MENU_PLAY_TIME_HM,
    UI_MENU_PLAY_TIME_SESSION, UI_MENU_PLAY_TIME_TOTAL,
    UI_MENU_PLAY_TIME_SINCE,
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
// The caller owns the bytes. NULL means there is no usable face.
#ifdef __cplusplus
extern "C" {
#endif
uint8_t *menu_font_read(const char *lang, char *path, size_t cap, uint64_t *size, int *face);
#ifdef __cplusplus
}
#endif

// Menu text follows XCX_MENU_LANG live, or the system UI locale when unset.
const char *menu_text(UiTextId id);
// menu language in effect, for the probe.
const char *menu_lang(void);

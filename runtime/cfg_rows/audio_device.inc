// The Sound tab's output device row (runtime/ui/menu.cpp row_audio_device): the playback device by the name SDL
// reports. Read at start (output_open, runtime/audio_mixer.c); a chosen device that is not connected plays on the
// system default. Rows: runtime/cfg_rows/README.md.
CFG_ROW("AUDIO_DEVICE", "audio", "", NULL, RESTART)   // unset, empty or "default": the system default device
CFG_CREDIT("AUDIO_DEVICE", NULL, "ShannoonRuaaa", "TotK Recomp")

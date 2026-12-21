#pragma once
// Keep identifiers, presets and calibration files distinct even if a scene
// is imported from OBS with its original filter UUIDs.
#ifdef NT_FREECSHOT
#define NT_HOST_LABEL "프릭샷 플러스"
#define NT_UI_VERSION "V6 FreecShot Preview 1"
#define NT_STORAGE "NoisyTypeFreecShot"
inline constexpr char ntFilterId[]="noisytype_freecshot_filter";
#else
#define NT_HOST_LABEL "OBS"
#define NT_UI_VERSION "V6 Beta 3"
#define NT_STORAGE "NoisyTyping"
inline constexpr char ntFilterId[]="noisytyping_filter";
#endif

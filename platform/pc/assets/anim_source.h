#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Point original asset readers at the installed game; nothing is copied or
// converted on disk.
void pc_anim_set_root(const char* path);

#ifdef __cplusplus
}
#endif

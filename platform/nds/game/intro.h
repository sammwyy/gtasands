#pragma once

namespace intro {

// DS-only DVID video (paletted frames + interleaved PCM16) with GX and
// libnds audio. Returns false if the file is missing.
// Any button skips. Restores 3D video mode before returning.
bool play(const char* path);

}

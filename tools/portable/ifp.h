#ifndef GTASADS_IFP_H
#define GTASADS_IFP_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    uint32_t keep_every;
    uint32_t max_frames;
    uint8_t drop_translation;
    const char *const *remove;
    size_t remove_count;
    const char *const *rigid_clips;
    size_t rigid_count;
} ifp_options;

typedef struct ifp_package ifp_package;
typedef struct {
	const char *name;
	int32_t bone;
	int translated;
	size_t frames;
} ifp_sequence_info;

// Parse original ANP3/ANPK data without writing a target-specific file.
// The PC runtime uses this view to build its in-memory animation tracks.
ifp_package *ifp_parse(const uint8_t *source, size_t size);
void ifp_release(ifp_package *package);
const char *ifp_block_name(const ifp_package *package);
size_t ifp_animation_count(const ifp_package *package);
const char *ifp_animation_name(const ifp_package *package, size_t animation);
size_t ifp_sequence_count(const ifp_package *package, size_t animation);
int ifp_sequence_view(const ifp_package *package, size_t animation,
                      size_t sequence, ifp_sequence_info *out);
int32_t ifp_frame_value(const ifp_package *package, size_t animation,
                        size_t sequence, size_t frame, unsigned component);

int ifp_convert(const uint8_t *source, size_t size, const ifp_options *options,
                uint8_t **output, size_t *length, uint32_t *keys_in, uint32_t *keys_out);

#ifdef __cplusplus
}
#endif

#endif

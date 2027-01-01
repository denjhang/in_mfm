#ifndef GD_MFM_H
#define GD_MFM_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct MFM MFM;
enum { MFM_RATE=44100, MFM_FRAMES=128, MFM_CHANNELS=2 };
/* The input can be released immediately after open. */
MFM *mfm_open(const void *bytes, size_t size, const char **error);
uint32_t mfm_total_frames(const MFM *m);
/* Each call writes 128 interleaved stereo frames. Optional mix receives
   signed 32-bit values before quantization. Returns 128, 0 at EOF, or -1. */
int mfm_render(MFM *m, int16_t pcm[256], int32_t *mix);
const char *mfm_error(const MFM *m);
void mfm_close(MFM *m);
#ifdef __cplusplus
}
#endif
#endif

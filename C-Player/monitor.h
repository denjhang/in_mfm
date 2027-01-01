#ifndef MFM_VOICE_MONITOR_H
#define MFM_VOICE_MONITOR_H
#include "mfm.h"

#ifdef MFM_MONITOR
/* One entry per physical synth slot (0..63) or clip player (64..67).
   Channel, instrument, wave and region indices start at zero. Key is the
   incoming MIDI key before percussion remapping. Bend is in 1/64 semitones.
   Missing identifiers are 0xff or 0xffff. Inspect flags before use.

   Flags: 1 active, 2 releasing, 4 percussion, 8 custom instrument,
   16 stereo sample, 32 two-bit ADPCM. Levels are absolute dry peaks in
   bus units before the final x64, independently saturated to 65535.
   Cursor and length count decoded output frames at MFM_RATE, and rate is
   the original sample rate in Hz. All three are zero for synth slots. */
typedef struct {
    uint8_t ch,key,bank,program,velocity,pan,volume,flags;
    uint16_t patch,region,wave,level_l,level_r;
    int16_t bend;
    uint32_t cursor,length,rate;
} MFMVoice;
/* channel[] is the current control state after this block's events, even
   during rests. It has no active bit or note. A voice can still sound the
   previous program. Clip volume and pan are reported in voice[64..67]. */
typedef struct {
    MFMVoice voice[68], channel[16];
    uint32_t wt_started; /* Channels with an actual synth voice up to this block. */
} MFMFrame;
typedef struct { uint64_t wt; uint32_t pcm, channels, rows; } MFMMask;

#ifdef __cplusplus
extern "C" {
#endif
/* Copy the last completed 128 frames on the same thread as mfm_render.
   A sample ending within this block is still present at cursor == length. */
void mfm_snapshot(const MFM *m,MFMFrame *frame);
/* Call on the render thread before the next block. Set bit i to mute
   zero-based WT slot i, PCM slot i, or all voices on logical channel i.
   The rows field uses mfm_monitor_rows() numbering and can mute WT
   and ADPCM separately even when they share the same source channel.
   Masks are combined by OR. Voice state and meters remain pre-mute. */
void mfm_set_mask(MFM *m,MFMMask mask);
/* Source types actually scheduled, including delayed starts. */
enum { MFM_SOURCE_WT=1, MFM_SOURCE_CLIP=2 };
unsigned mfm_monitor_sources(const MFM *m);
/* Whole-song logical layout. Bits 0..15 are WT note-on channels.
   Bits 16..19 are playable ADPCM trigger channels 0..3, independent
   of physical slot assignment, overlap and the current playback time. */
unsigned mfm_monitor_rows(const MFM *m);
/* Estimate the whole score's dry peak with the current mute mask, starting
   from the initial controls. 1.0 is full scale, 0 means silence or no
   estimate. Does not render, advance playback, or bound the actual peak. */
double mfm_score_peak(const MFM *m);
#ifdef __cplusplus
}
#endif
#endif
#endif

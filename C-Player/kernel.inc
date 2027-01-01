/* Standalone version of the verified GD inner loop. */
typedef unsigned int U32;
typedef int I32;
typedef int64_t I64;
typedef short I16;

#ifdef MFM_LISTENING
/* Keep six more fractional bits on the plugin bus. 2^24 is full scale.
   The guard leaves 30 dB of headroom and permits sums of four delays. */
static I32 guard_bus(I64 v) {
    const int limit=(1<<29)-1;
    return v>limit?limit:v< -limit?-limit:(I32)v;
}
#endif

typedef struct Voice {
    I32 base, phase, end, loop, step, gain, ramp;
    I32 low, band, cutoff, damping, mode, left, right;
#ifdef MFM_MONITOR
    uint16_t peak_l,peak_r;
    uint8_t muted;
#endif
} Voice;

#ifdef MFM_MONITOR
static void monitor_peak(uint16_t *peak,I64 sample) {
    I64 magnitude=sample<0?-sample:sample;
    if (magnitude>*peak) *peak=(uint16_t)(magnitude>65535?65535:magnitude);
}
#endif

/* The target uses signed right shifts and low-bit narrowing for these fixed widths.
   Perform the phase additions in unsigned arithmetic for explicit wraparound. */
static int gd_block(Voice *voices, int count, const signed char *waveform,
                                 int size, int shift, I32 *output) {
    I64 sums[256] = {0};
    if (count < 0 || count > 64 || size < 2 || shift > 0 || shift < -32) return 1;
    for (int i = 0; i < count; ++i) {
        Voice v = voices[i];
#ifdef MFM_MONITOR
        v.peak_l=v.peak_r=0;
#endif
        if (v.base < 0 || v.base > 65535 || v.mode < 0 || v.mode > 3) return 2;
        for (int j = 0; j < 256; j += 2) {
            I32 addr = v.base * 4 + (v.phase >> 16);
            if (addr < 0 || addr >= size - 1) return 3;
            I32 frac = (v.phase >> 7) & 511;
            I32 raw = waveform[addr] * 4 + (((waveform[addr + 1] - waveform[addr]) * frac) >> 7);
            v.phase = (I32)((U32)v.phase + (U32)v.step);
            I32 diff = (I32)((U32)v.phase - (U32)v.end);
            if (diff >= 0) v.phase = (I32)((U32)v.loop + (U32)diff);
            v.low = (I16)(v.low + (((I64)v.band * v.cutoff) >> 14));
            I32 high = (I16)(raw - (((I64)v.band * v.damping) >> 14) - v.low);
            v.band = (I16)(v.band + (((I64)high * v.cutoff) >> 14));
            I32 filtered = v.mode == 0 ? raw : v.mode == 1 ? v.low : v.mode == 2 ? high : v.band;
            v.gain = (I32)(((U32)v.gain + (U32)v.ramp) & 0x7fffffU);
#ifdef MFM_LISTENING
            /* Combine gain and pan before quantization. The old 16-bit
               bus could reverse polarity before the limiter saw a peak. */
            I64 value = (I64)filtered * v.gain;
#ifdef MFM_MONITOR
            monitor_peak(&v.peak_l,(value*v.left)>>(25-shift));
            monitor_peak(&v.peak_r,(value*v.right)>>(25-shift));
            if (v.muted) continue;
#endif
            sums[j] += value * v.left;
            sums[j+1] += value * v.right;
#else
            I32 value = (I32)(((I64)filtered * (v.gain >> 7)) >> 12);
#ifdef MFM_MONITOR
            monitor_peak(&v.peak_l,((I32)((I64)value*v.left)>>1)>>(5-shift));
            monitor_peak(&v.peak_r,((I32)((I64)value*v.right)>>1)>>(5-shift));
            if (v.muted) continue;
#endif
            sums[j] += (I32)((I64)value * v.left) >> 1;
            sums[j+1] += (I32)((I64)value * v.right) >> 1;
#endif
        }
        voices[i] = v;
    }
#ifdef MFM_LISTENING
    /* 7 gain + 12 level + 1 pan + 5 mixer - 6 retained bits. */
    for (int j = 0; j < 256; ++j) output[j] = guard_bus(sums[j] >> (19 - shift));
#else
    for (int j = 0; j < 256; ++j) output[j] = (I16)(sums[j] >> (5 - shift));
#endif
    return 0;
}

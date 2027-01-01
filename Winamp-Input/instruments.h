#ifndef MFM_INSTRUMENTS_H
#define MFM_INSTRUMENTS_H
#include "monitor.h"

/* Fit the 15-character monitor field. Names describe GM selections, not
   acoustic identification. The current channel has no key during rests. */
static const char *instrument_k(const MFMVoice *v) {
    static const char gm[128][16]={
        /* 0 */   "GRAND PIANO", "BRIGHT PIANO", "ELEC GRAND", "HONKY TONK",
                  "E.PIANO 1", "E.PIANO 2", "HARPSICHORD", "CLAVINET",
        /* 8 */   "CELESTA", "GLOCKENSPIEL", "MUSIC BOX", "VIBRAPHONE",
                  "MARIMBA", "XYLOPHONE", "TUBULAR BELLS", "DULCIMER",
        /* 16 */  "DRAWBAR ORGAN", "PERC ORGAN", "ROCK ORGAN", "CHURCH ORGAN",
                  "REED ORGAN", "ACCORDION", "HARMONICA", "TANGO ACCORDION",
        /* 24 */  "NYLON GUITAR", "STEEL GUITAR", "JAZZ GUITAR", "CLEAN GUITAR",
                  "MUTED GUITAR", "OVERDRIVE GTR", "DISTORTION GTR", "GTR HARMONICS",
        /* 32 */  "ACOUSTIC BASS", "FINGER BASS", "PICK BASS", "FRETLESS BASS",
                  "SLAP BASS 1", "SLAP BASS 2", "SYNTH BASS 1", "SYNTH BASS 2",
        /* 40 */  "VIOLIN", "VIOLA", "CELLO", "CONTRABASS",
                  "TREMOLO STR", "PIZZICATO STR", "HARP", "TIMPANI",
        /* 48 */  "STRINGS 1", "STRINGS 2", "SYNTH STR 1", "SYNTH STR 2",
                  "CHOIR AAHS", "VOICE OOHS", "SYNTH VOICE", "ORCHESTRA HIT",
        /* 56 */  "TRUMPET", "TROMBONE", "TUBA", "MUTED TRUMPET",
                  "FRENCH HORN", "BRASS SECTION", "SYNTH BRASS 1", "SYNTH BRASS 2",
        /* 64 */  "SOPRANO SAX", "ALTO SAX", "TENOR SAX", "BARITONE SAX",
                  "OBOE", "ENGLISH HORN", "BASSOON", "CLARINET",
        /* 72 */  "PICCOLO", "FLUTE", "RECORDER", "PAN FLUTE",
                  "BLOWN BOTTLE", "SHAKUHACHI", "WHISTLE", "OCARINA",
        /* 80 */  "SQUARE LEAD", "SAW LEAD", "CALLIOPE LEAD", "CHIFF LEAD",
                  "CHARANG LEAD", "VOICE LEAD", "FIFTHS LEAD", "BASS AND LEAD",
        /* 88 */  "NEW AGE PAD", "WARM PAD", "POLYSYNTH PAD", "CHOIR PAD",
                  "BOWED PAD", "METALLIC PAD", "HALO PAD", "SWEEP PAD",
        /* 96 */  "RAIN", "SOUNDTRACK", "CRYSTAL", "ATMOSPHERE",
                  "BRIGHTNESS", "GOBLINS", "ECHOES", "SCI-FI",
        /* 104 */ "SITAR", "BANJO", "SHAMISEN", "KOTO",
                  "KALIMBA", "BAG PIPE", "FIDDLE", "SHANAI",
        /* 112 */ "TINKLE BELL", "AGOGO", "STEEL DRUMS", "WOODBLOCK",
                  "TAIKO DRUM", "MELODIC TOM", "SYNTH DRUM", "REVERSE CYMBAL",
        /* 120 */ "GTR FRET NOISE", "BREATH NOISE", "SEASHORE", "BIRD TWEET",
                  "TELEPHONE", "HELICOPTER", "APPLAUSE", "GUNSHOT"
    };
    static const char percussion[47][16]={
        /* 35 */ "ACOUSTIC KICK", "KICK", "SIDE STICK", "ACOUSTIC SNARE",
                 "HAND CLAP", "ELECTRIC SNARE", "LOW FLOOR TOM", "CLOSED HI-HAT",
        /* 43 */ "HIGH FLOOR TOM", "PEDAL HI-HAT", "LOW TOM", "OPEN HI-HAT",
                 "LOW MID TOM", "HIGH MID TOM", "CRASH CYMBAL 1", "HIGH TOM",
        /* 51 */ "RIDE CYMBAL 1", "CHINESE CYMBAL", "RIDE BELL", "TAMBOURINE",
                 "SPLASH CYMBAL", "COWBELL", "CRASH CYMBAL 2", "VIBRASLAP",
        /* 59 */ "RIDE CYMBAL 2", "HIGH BONGO", "LOW BONGO", "MUTE HIGH CONGA",
                 "OPEN HIGH CONGA", "LOW CONGA", "HIGH TIMBALE", "LOW TIMBALE",
        /* 67 */ "HIGH AGOGO", "LOW AGOGO", "CABASA", "MARACAS",
                 "SHORT WHISTLE", "LONG WHISTLE", "SHORT GUIRO", "LONG GUIRO",
        /* 75 */ "CLAVES", "HIGH WOOD BLOCK", "LOW WOOD BLOCK", "MUTE CUICA",
                 "OPEN CUICA", "MUTE TRIANGLE", "OPEN TRIANGLE"
    };
    static const char custom[8][16]={
        "UCS 0", "UCS 1", "UCS 2", "UCS 3", "UCS 4", "UCS 5", "UCS 6", "UCS 7"
    };
    static const char extended[6][16]={
        "BANK 125 P0", "BANK 125 P1", "BANK 125 P2",
        "BANK 125 P3", "BANK 125 P4", "BANK 125 P5"
    };
    /* A percussion key may resolve to a file-defined UCS patch. */
    if (v->patch>=228 && v->patch<=235) return custom[v->patch-228];
    if (v->program>=128) return "---";
    switch (v->bank) {
    case 121: return gm[v->program];
    case 120:
        if ((v->flags&1) && v->key>=35 && v->key<=81) return percussion[v->key-35];
        return "DRUM KIT";
    case 20:  return "BANK 20 KIT";
    case 17:  return v->program<8 ? custom[v->program] : "FALLBACK";
    case 125: return v->program<6 ? extended[v->program] : "FALLBACK";
    default:  return "UNKNOWN";
    }
}
#endif

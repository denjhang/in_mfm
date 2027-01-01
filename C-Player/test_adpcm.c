#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
typedef int16_t I16;
static int clamp(int x,int lo,int hi) { return x<lo?lo:x>hi?hi:x; }
#include "adpcm.inc"
int main(void) {
    /* Complete synthetic byte ramp. Hash 16-bit samples in decode order. */
    for (int bits=2;bits<=4;bits+=2) {
        uint32_t expected=bits==2?0xbe436e0du:0x9988ba0du;
        uint32_t hash=2166136261u;
        Predictor s;
        reset_predictor(&s);
        for (int i=0;i<256;i++) for (int j=0;j<8;j+=bits)
            hash=(hash^(uint16_t)linear(&s,(i>>j)&((1<<bits)-1),bits))*16777619u;
        if (hash!=expected) return 1;
    }
    puts("ADPCM OK: 1024 two-bit and 512 four-bit samples");
    return 0;
}

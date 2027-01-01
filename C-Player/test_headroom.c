/* Build this translation unit alone with /DMFM_LISTENING. */
#include "mfm.c"
#include <stdio.h>

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr,"line %d: %s\n",__LINE__,#expr); return 1; } } while (0)

static int exercise(int sign) {
    const signed char sample[2]={(signed char)(sign*96),0};
    Voice v[24]={0};
    I32 out[256];
    for (int i=0;i<24;i++) {
        v[i].gain=1<<21;
        v[i].left=v[i].right=8192;
    }
    /* Each voice contributes 384 * 2^21 * 8192 / 2^26 = 98304.
       The sum in the former bus units is +/-36864, past either rail. */
    const int full=sign*24*98304;
    CHECK(!gd_block(v,24,sample,2,-7,out));
    for (int i=0;i<256;i++) CHECK(out[i]==full);

    Reverb r={0};
    set_room(&r,1);
    for (int i=0;i<room[1].end[7];i++) r.delay[i]=full;
    process_room(&r,out);
    CHECK(r.delay[0]==full+(I64)full*room[1].feedback[0]/32768);
    CHECK(out[0]==((I64)room[1].dry*full>>14));
    /* At frame four the first half-rate return is aligned with the dry bus. */
    CHECK(out[8]==((I64)(room[1].dry+room[1].wet)*full>>14));

    /* A gain below one legacy gain step must still produce +/-3. */
    v[0].gain=64;
    CHECK(!gd_block(v,1,sample,2,-7,out));
    for (int i=0;i<256;i++) CHECK(out[i]==sign*3);
    return 0;
}

int main(void) {
    if (exercise(1) || exercise(-1)) return 1;
    puts("Listening bus, room and fractional gain passed");
    return 0;
}

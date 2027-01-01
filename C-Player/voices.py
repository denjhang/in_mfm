"""Original, deterministic additive voices and synthesized percussion.

No sound files, presets, or third-party tables are used.  Byte layouts are
the interface to this project's C synthesizer.  All program numbers are
zero-based.  Run this module directly for an in-memory consistency check.
"""
from math import exp, log2, sin, tau
from struct import pack


# Each row describes a family of eight voices. Values are relative partial
# strengths, attack, decay and release time constants in ms, and sustain.
_FAMILIES = (
    # Pianos, mallets, organs, guitars
    ((1,.53,.31,.21,.14,.08,.05), 1,172,49,48),
    ((1,.08,.19,.025,.3,.04,.12), 1,114,81,23),
    ((1,.73,.12,.40,.04,.12), 6,53,34,117),
    ((1,.64,.42,.16,.07,.14,.04), 1,133,37,37),
    # Basses, bowed strings, ensembles, brass
    ((1,.57,.23,.19,.12), 2,96,26,82),
    ((1,.73,.48,.29,.28,.16,.11,.11,.09,.05), 18,95,65,108),
    ((1,.48,.47,.24,.18,.12,.11,.10,.06), 30,106,97,115),
    ((1,.89,.64,.46,.32,.23,.09,.04), 8,50,51,95),
    # Reeds, pipes, leads, pads
    ((1,.15,.61,.13,.29,.05,.16,.03,.08), 6,48,32,108),
    ((1,.23,.11,.05,.02), 7,94,44,111),
    ((1,.45,.4,.22,.20,.16,.13,.12,.1,.06,.05), 2,62,39,101),
    ((1,.37,.23,.21,.08,.06,.04), 44,124,137,114),
    # Evolving synths, plucked strings, percussion, effects
    ((1,.11,.27,.1,.24,.03,.15,.02,.09), 20,163,109,78),
    ((1,.71,.39,.19,.21,.17,.13,.11,.09), 1,118,46,42),
    ((1,.2,.34,.30,.1,.11,.04), 1,78,58,12),
    ((1,.12,.32,.08,.21,.07,.09,.17), 4,79,53,58),
)


def _time(ms):
    # The envelope updates every 128 frames, at 44.1 kHz.
    return min(127, max(0, round(16*log2(ms*44.1/32))))


def _tone(program, top=False):
    """Crossfade the bright attack into a periodic, alias-reduced sustain."""
    family, variant = divmod(program, 8)
    spectrum = _FAMILIES[family][0]
    cycles = 1 if top else 4
    bright = (variant-3.5)/7
    harmonics = []
    for h, weight in enumerate(spectrum, 1):
        if top and h > 4:
            break
        if h > 1:
            # Different virtual excitation points and phase offsets.
            weight *= .88 + .42*sin(h*(1.07+.23*variant))
            weight *= h**(.46*bright)
            if family == 10:
                if variant == 0:
                    weight = 0 if h%2 == 0 else 1/h
                elif variant == 1:
                    weight = 1/h
            elif family == 9 and variant == 7:
                weight *= .08
            elif family == 8 and variant == 7 and h%2 == 0:
                weight *= .07
        phase = 0 if h == 1 else .72*sin(.73*variant + h*.83 + family)
        harmonics.append((h, weight, phase))
    signal = []
    for i in range(cycles*128):
        a = tau*(i % 128)/128
        strike = 0 if top else max(0, 1-i/384)**2
        value = 0
        for h, weight, phase in harmonics:
            softness = (.085 if top else .019) * (h-1)**1.5
            value += weight * (exp(-softness) + .22*strike*(h-1)) * sin(h*a+phase)
        signal.append(value)
    return signal


def _drum(key, size, rate):
    """A short one-shot with a falling resonator, noise, or metal partials."""
    seed = 74781 + key*951
    sound = []
    last = smooth = 0.
    for n in range(size):
        t = n/rate
        seed = (1664525*seed + 1013904223) & 0xffffffff
        noise = seed/2147483648-1
        smooth += .31*(noise-smooth)
        hiss = noise-last
        last = noise
        if key in (35,36):
            hz = 48 + 9*(key-35)
            x = sin(tau*(hz*t + 2.1*(1-exp(-110*t)))) * exp(-16*t)
            x += .25*noise*exp(-510*t)
        elif key in (38,39,40):
            # Stagger three short bursts for a hand clap.
            rattle = exp(-31*t)
            if key == 39 and t < .028:
                rattle = exp(-270*(t % .009))
            x = (.81*noise+.29*hiss)*rattle
            if key != 39:
                x += .8*sin(tau*((185+22*(key-38))*t+.32*(1-exp(-120*t))))*exp(-46*t)
        elif key in (42,44,46,49,51,52,53,55,57,59,69,70,80,81):
            speed = 83 if key in (42,44,69,70,80) else 18
            ring = sum(sin(tau*f*t*(1+(key%7)*.023)) for f in (1537,2193,2871,3167,3931))
            x = ((.30 if key in (53,80,81) else .105)*ring+.52*hiss)*exp(-t*speed)
        elif key in (41,43,45,47,48,50,60,61,62,63,64,65,66):
            hz = 90*2**((key-41)/13)
            phase = tau*(hz*t+.43*(1-exp(-83*t)))
            x = (sin(phase)+.28*sin(1.59*phase))*exp(-20*t)+.2*noise*exp(-140*t)
        else:
            hz = (940 if key == 37 else 321+((key*227) % 953))
            x = (sin(tau*hz*t)+.61*sin(tau*hz*1.53*t))*exp(-(30+key%6*9)*t)
            x += (.38*noise+smooth)*exp(-168*t)
        # The one-shot joins a zero loop. Also avoid a discontinuity at onset.
        sound.append(x*min(1,n/6)*min(1,(size-n)/120))
    return sound


def make_voices():
    waves = bytearray(256*12)
    regions = bytearray(640*32)
    patches = bytearray(256*6)
    drums = bytearray(192)
    samples = []
    next_region = 0

    def wave(index, values, loop, speed):
        assert 0 <= index < 192 and len(samples)%4 == 0
        end = len(values)
        assert 0 <= loop < end < 32768
        # Middle A increments by rate/512 in Q16.16 samples per frame.
        rate = round(speed*512*65536/44100)
        desc = pack('<HHHHI', len(samples)//4, loop, end, 0, rate)
        waves[12*index:12*index+12] = desc
        scale = 118 / max(map(abs, values))
        pcm = [round(s*scale) for s in values]
        samples.extend(pcm)
        samples.extend([pcm[loop],0,0,0])

    def region(index, high, env, volume, *, fine=0, fixed=False):
        nonlocal next_region
        assert next_region < 576
        att, dec, rel, hold = env
        r = bytearray(32)
        r[0:5] = bytes([high,index,69,fine & 255,5 if fixed else 0])
        r[5] = 48
        r[13:17] = r[21:25] = bytes([128]*4)
        r[17] = 64
        r[25:31] = bytes([_time(att),_time(dec),_time(rel),128 if fixed else 0,hold,volume])
        regions[32*next_region:32*next_region+32] = r
        next_region += 1
        return next_region-1

    def patch(number, first, second=4095, low=0):
        patches[number*6:number*6+6] = pack('<BBHH',low,0,first,second)

    for n in range(256):
        patch(n,4095)
    for family in range(16):
        wave(128+family,_tone(family*8+2,True),0,128*440)
    wave(144,[sin(tau*i/128) for i in range(128)],0,128*440)

    melody = []
    for p in range(128):
        f,v = divmod(p,8)
        wave(p,_tone(p),384,128*440)
        att,dec,rel,hold = _FAMILIES[f][1:]
        env = att*(.72+.08*v),dec*(1.22-.064*v),rel*(.8+.065*v),hold
        if p in (45,46,47):
            env = (1,121,40,27)
        layer = 4095
        if p in (3,4,5,6,7,10,11,14,15,24,25,26,32,33,34,45,46,47):
            # A bright short second layer follows the hammer or pick.
            layer = region(11,84|128,(1,21,12,0),64,fine=5)
        elif f in (5,6,11,12) or p in (16,17,18,19,62,63,89):
            layer = region(128+f,100|128,env,69,fine=(-6 if v%2 else 5))
        vol = 103 if layer == 4095 else 97
        start = region(p,81,env,vol)
        region(128+f,100,env,vol-4)
        region(144,255,env,vol-9)
        patch(p,start,layer)
        melody.append((start,layer))

    # GM percussion keys 35..81. A lower playback rate extends bass drums.
    drum_start = next_region
    for d in range(47):
        key = d+35
        rate = 6800 if key in (35,36,41,43,45,47,48,50) else 11760
        data = _drum(key,1280,rate)
        wave(145+d,data+[0]*32,1280,rate)
        rid = region(145+d,255,(1,149,38,0),110,fixed=True)
        patch(128+d,rid,low=69)
        drums[d] = 64 if key in (35,36,38,39,40) else 64+round(11*sin(key*2.1))
        if key in (42,44,46):
            drums[64+2*d] = 1
    for d in range(47,64):
        drums[d] = 64
    # Bank 20 maps its 32 note keys to patches 175..206. These patches
    # do receive release events, so use independently gated hit envelopes.
    for i in range(32):
        patch(175+i,drum_start+i,low=69)
    for i,d in enumerate((0,1,*range(3,16))):
        patch(207+i,drum_start+d,low=69)
        drums[48+i] = drums[d]
        drums[64+2*(48+i)] = drums[64+2*d]
    for i,p in enumerate((0,11,25,48,73,89)):
        patch(222+i,*melody[p])
    for i in range(8):
        patch(228+i,576+i)
    patch(255,*melody[0])

    assert len(samples) <= 131072
    samples.extend([0]*(139264-len(samples)))
    return dict(wave_info=list(waves),regions=list(regions),patches=list(patches),
                samples=samples,drums=list(drums))

if __name__ == '__main__':
    from struct import unpack_from
    data = make_voices()
    assert len(data['wave_info']) == 3072 and len(data['regions']) == 20480
    assert len(data['patches']) == 1536 and len(data['drums']) == 192
    assert len(data['samples']) == 139264 and not any(data['samples'][131072:])
    wave_data = bytes(data['wave_info'])
    timbres = set()
    for n in range(192):
        base, loop, end, _, rate = unpack_from('<HHHHI', wave_data, n*12)
        assert loop < end and base*4+end < 131072
        assert data['samples'][base*4+end] == data['samples'][base*4+loop]
        if n < 128:
            timbres.add(tuple(data['samples'][base*4:base*4+end]))
            assert abs((rate//512)*44100/65536/(end-loop)-440) < .01
    assert len(timbres) == 128
    for n in range(236):
        _, _, first, second = unpack_from('<BBHH', bytes(data['patches']), n*6)
        assert first < 576 if n < 228 else first == 576+n-228
        assert second == 4095 or second < 576
    print('128 melodic voices, 47 percussion hits, 8 reserved custom programs')

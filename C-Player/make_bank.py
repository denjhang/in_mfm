"""Generate the compiled-in instrument set and DSP tables. No media inputs."""
import math
from pathlib import Path
import sys

from voices import make_voices


def curves():
    # All timing is in blocks of 128 frames at 44.1 kHz.
    def tau(x):
        return 0.25 * 2 ** (x / 16)

    def sinc(x):
        return math.sin(math.pi * x) / (math.pi * x) if x else 1.0

    def kernel(i):
        # Eight-tap Lanczos window, 512 fractional phases. The input
        # history has six fractional bits removed; the sum shifts by 8.
        x = i / 512
        return 16384 * sinc(x) * sinc(x / 4)

    def tab(size, f):
        return [min(32767, max(-32768, round(f(i)))) for i in range(size)]

    return {
        'levels': tab(128, lambda i: 32767 * (i / 127) ** 2),
        'stereo_pan': tab(129, lambda i: 32767 * math.sin(i * math.pi / 256)),
        'pitch_ratio': tab(768, lambda i: 16384 * 2 ** (i / 768)),
        'env_scale': tab(256, lambda i: 8192 * 2 ** ((i - 128) / 96)),
        'env_rate': tab(256, lambda i: -32767 * math.expm1(-1 / tau(i))),
        'attack_time': tab(256, lambda i: int(tau(i))),
        'lfo_rate': tab(128, lambda i: (2 + i / 12) * 65536 * 128 / 44100),
        'vibrato_up': tab(128, lambda i: 8192 * (2 ** (i / 1524) - 1)),
        'vibrato_down': tab(128, lambda i: 8192 * (1 - 2 ** (-i / 1524))),
        'depth': tab(256, lambda i: 8192 * min(i / 127, 1)),
        'cutoff': tab(16 * 97, lambda i: 640 + 11500 * (i % 97 / 96) ** 2),
        'damping': tab(16 * 97, lambda i: 15800 - 700 * (i // 97)),
        'ad_gain': tab(128, lambda i: 32767 * (i / 127) ** 2),
        'ad_pan': tab(128, lambda i: 32767 * math.sin(i * math.pi / 254)),
        'ad_filter': tab(2049, kernel),
    }


def emit(path):
    voices = make_voices()
    lengths = {'samples': 139264, 'patches': 1536, 'regions': 20480,
               'drums': 192, 'wave_info': 3072}
    if voices.keys() != lengths.keys():
        raise ValueError('incomplete instrument bank')
    banks = {}
    for key, length in lengths.items():
        data = list(voices[key])
        low, high = (-128, 127) if key == 'samples' else (0, 255)
        if len(data) != length or min(data) < low or max(data) > high:
            raise ValueError(f'{key}: invalid table size or range')
        banks[key] = ('int8_t' if low < 0 else 'uint8_t', data)
    banks.update({key: ('int16_t', table) for key, table in curves().items()})
    with path.open('w', encoding='ascii', newline='\n') as out:
        for key, (ctype, values) in banks.items():
            print('static const %s %s[%d] = {' % (ctype, key, len(values)), file=out)
            for i in range(0, len(values), 32):
                print(','.join(map(str, values[i:i + 32])) + ',', file=out)
            print('};', file=out)


if __name__ == '__main__':
    emit(Path(sys.argv[1]))

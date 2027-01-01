#!/usr/bin/env python3
"""A test picture as SSTV sound (24 kHz, mono, 16 bits), for sstv_emu.mjs. sstv_wav.py OUT.wav robot36|pd120 [LINES]
Color bars over a gray ramp, with a white frame. LINES: only so many lines of it, as a signal that is lost."""
import array, math, sys, wave
RATE = 24000
ph, t, done, out = 0.0, 0.0, 0, array.array('h')
def tone(f, ms):
    """f: Hz, or a list of Hz spread over the time"""
    global ph, t, done
    t += ms * RATE / 1000
    n = round(t) - done
    for i in range(n):
        ph += 2 * math.pi * (f[i * len(f) // n] if isinstance(f, list) else f) / RATE
        out.append(int(24000 * math.sin(ph)))
    done += n
lum = lambda v: 1500 + 800 * v / 255
BARS = [(255, 255, 255), (255, 255, 0), (0, 255, 255), (0, 255, 0), (255, 0, 255), (255, 0, 0), (0, 0, 255), (40, 40, 40)]
def rgb(x, y, w, h):
    if x < w / 40 or x >= w - w / 40 or y < h / 40 or y >= h - h / 40: return (255, 255, 255)
    return BARS[x * 8 // w] if y < h * 2 / 3 else (x * 255 // w,) * 3
def ycc(x, y, w, h):
    r, g, b = rgb(x, y, w, h)
    Y = .299 * r + .587 * g + .114 * b
    return Y, min(255, max(0, 128 + .713 * (r - Y))), min(255, max(0, 128 + .564 * (b - Y)))
def main():
    mode, most = sys.argv[2], int(sys.argv[3]) if len(sys.argv) > 3 else 9999
    out.extend([0] * (RATE // 2)); global done, t; done = t = len(out)
    vis = {'robot36': 8, 'pd120': 95}[mode]
    tone(1900, 300); tone(1200, 10); tone(1900, 300); tone(1200, 30)
    bits = [vis >> i & 1 for i in range(7)]
    for b in bits + [sum(bits) & 1]: tone(1100 if b else 1300, 30)
    tone(1200, 30)
    if mode == 'robot36':
        for y in range(min(240, most)):
            l = [ycc(x, y, 320, 240) for x in range(320)]
            tone(1200, 9); tone(1500, 3); tone([lum(p[0]) for p in l], 88)
            tone(2300 if y & 1 else 1500, 4.5); tone(1900, 1.5)
            tone([lum(p[2 if y & 1 else 1]) for p in l[::2]], 44)
    else:
        for y in range(0, min(496, most), 2):
            a, b = ([ycc(x, y + k, 640, 496) for x in range(640)] for k in (0, 1))
            tone(1200, 20); tone(1500, 2.08)
            tone([lum(p[0]) for p in a], 121.6)
            tone([lum((p[1] + q[1]) / 2) for p, q in zip(a, b)], 121.6); tone([lum((p[2] + q[2]) / 2) for p, q in zip(a, b)], 121.6)
            tone([lum(p[0]) for p in b], 121.6)
    with wave.open(sys.argv[1], 'wb') as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(RATE); w.writeframes(out.tobytes())
main()

"""Seeded 2D Perlin noise (improved gradient noise), fractal sums and warping."""

import math
import random


def _fade(t):
    return t * t * t * (t * (t * 6 - 15) + 10)


_GRADS = [(1, 1), (-1, 1), (1, -1), (-1, -1), (1, 0), (-1, 0), (0, 1), (0, -1)]


class Perlin:
    def __init__(self, seed):
        rng = random.Random(seed)
        p = list(range(256))
        rng.shuffle(p)
        self.p = p * 2

    def noise(self, x, y):
        """Value in about [-1, 1]; smooth, zero at the integer lattice."""
        xi, yi = math.floor(x), math.floor(y)
        xf, yf = x - xi, y - yi
        xi &= 255
        yi &= 255
        p = self.p

        def grad(h, dx, dy):
            g = _GRADS[h & 7]
            return g[0] * dx + g[1] * dy

        aa, ab = p[p[xi] + yi], p[p[xi] + yi + 1]
        ba, bb = p[p[xi + 1] + yi], p[p[xi + 1] + yi + 1]
        u, v = _fade(xf), _fade(yf)
        x1 = grad(aa, xf, yf) + u * (grad(ba, xf - 1, yf) - grad(aa, xf, yf))
        x2 = grad(ab, xf, yf - 1) + u * (grad(bb, xf - 1, yf - 1) - grad(ab, xf, yf - 1))
        return (x1 + v * (x2 - x1)) * 1.4142

    def fbm(self, x, y, octaves=4, lacunarity=2.0, gain=0.5):
        """Fractal sum, normalised to about [-1, 1]."""
        total, amp, freq, norm = 0.0, 1.0, 1.0, 0.0
        for _ in range(octaves):
            total += amp * self.noise(x * freq, y * freq)
            norm += amp
            amp *= gain
            freq *= lacunarity
        return total / norm

    def warped(self, x, y, strength=1.5, octaves=3):
        """fBm of a point pushed about by another noise: twisted, organic shapes."""
        wx = self.fbm(x + 17.3, y - 9.1, 2)
        wy = self.fbm(x - 5.7, y + 23.9, 2)
        return self.fbm(x + strength * wx, y + strength * wy, octaves)

"""Independent double precision colorimetry for regression tests only."""
import numpy as np


def lab(rgb, matrix, white):
    """CIE Lab from linear RGB, with XYZ and reference white on the same scale."""
    xyz = np.asarray(rgb, dtype=np.float64) @ np.asarray(matrix).reshape(3, 3).T
    t = xyz / white
    d = 6 / 29
    x, y, z = np.moveaxis(np.where(t > d**3, np.cbrt(t), t / (3*d*d) + 4/29), -1, 0)
    return np.stack((116*y - 16, 500*(x-y), 200*(y-z)), axis=-1)


def delta_e00(first, second):
    """CIEDE2000, unit parametric factors, arrays ending in (L*, a*, b*)."""
    l1, a1, b1 = np.moveaxis(np.asarray(first, dtype=np.float64), -1, 0)
    l2, a2, b2 = np.moveaxis(np.asarray(second, dtype=np.float64), -1, 0)

    def chroma_ratio(c):
        return np.sqrt(c**7 / (c**7 + 25**7))

    def cos(angle):
        return np.cos(np.deg2rad(angle))

    def polar(a, b, gain):
        return np.hypot(a*gain, b), np.rad2deg(np.arctan2(b, a*gain)) % 360

    gain = 1 + .5 * (1 - chroma_ratio((np.hypot(a1, b1) + np.hypot(a2, b2)) / 2))
    c1, h1 = polar(a1, b1, gain)
    c2, h2 = polar(a2, b2, gain)
    achromatic = c1*c2 == 0
    diff = h2 - h1
    wrap = np.abs(diff) > 180
    dh = np.where(achromatic, 0, np.where(wrap, diff - 360*np.sign(diff), diff))
    h = np.where(achromatic, h1 + h2, (h1 + h2) / 2 + np.where(wrap, np.where(h1+h2 < 360, 180, -180), 0))
    c = (c1+c2) / 2
    lightness = ((l1+l2)/2 - 50)**2
    t = 1 - .17*cos(h-30) + .24*cos(2*h) + .32*cos(3*h+6) - .20*cos(4*h-63)
    dl = (l2-l1) / (1 + .015*lightness/np.sqrt(20 + lightness))
    dc = (c2-c1) / (1 + .045*c)
    d_h = 2 * np.sqrt(c1*c2) * np.sin(np.deg2rad(dh/2)) / (1 + .015*c*t)
    rt = -2 * chroma_ratio(c) * np.sin(np.deg2rad(60*np.exp(-((h-275)/25)**2)))
    return np.sqrt(dl*dl + dc*dc + d_h*d_h + rt*dc*d_h)


# Reference pairs exercise the blue rotation term and achromatic handling.
np.testing.assert_allclose(delta_e00([[50, 2.6772, -79.7751], [50, 0, 0]],
                                    [[50, 0, -82.7485], [50, -1, 2]]),
                           [2.0425, 2.3669], atol=5e-5)

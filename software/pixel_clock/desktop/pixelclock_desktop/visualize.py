"""Streaming 32-band analyser and 32 x 8 palette renderer."""
import numpy as np

from .audio import RATE
from .matrix import MATRIX_BUDGET, PC_INKS

SIZE = 2048
WINDOW = np.hanning(SIZE)
# At low frequencies several logarithmic edges round to the same FFT bin.
# Keep at least one unique bin per band, then resume logarithmic spacing.
EDGES = np.maximum(np.arange(2, 35),
                   np.rint(np.geomspace(40, 18000, 33)*SIZE/RATE).astype(int))
PALETTES = {"classic": (4, 4, 4, 3, 3, 2, 2, 1),
            "aurora": (6, 6, 5, 5, 7, 7, 7, 8)}
MIN_COST = np.array([sum(minimum) for _, minimum in PC_INKS])


class Analyzer:
    def __init__(self):
        self.window = np.zeros((SIZE, 2))
        self.levels = np.zeros(32)
        self.peaks = np.zeros(32)
        self.reference = 0.08
        self.energy = self.bass = 0.

    def feed(self, block):
        samples = np.asarray(block, dtype=float)[-SIZE:]
        if not len(samples):
            return
        if samples.ndim == 1:
            samples = samples[:, None]
        n = len(samples)
        self.window[:-n] = self.window[n:]
        self.window[-n:] = np.nan_to_num(samples[:, :2], posinf=0, neginf=0)

    def analyze(self, dt, sensitivity):
        # Use stereo power to avoid cancellation of out-of-phase L/R signals.
        samples = self.window - self.window.mean(axis=0)
        rms = float(np.sqrt(np.mean(samples**2)))
        if rms < 0.0001:  # gate before AGC, including muted-endpoint leakage
            self.levels.fill(0)
            self.peaks.fill(0)
            self.energy = self.bass = 0.
            self.reference = 0.08
            return False
        fft = np.fft.rfft(samples * WINDOW[:, None], axis=0)
        power = (np.abs(fft[:EDGES[-1]])**2).mean(axis=1)
        bands = np.sqrt(np.add.reduceat(power, EDGES[:-1])) * (4 / SIZE)
        self.reference = max(0.012, bands.max(), self.reference*np.exp(-dt/1.2))
        gain = sensitivity / 100
        target = np.clip((1 + np.log10(np.maximum(bands/self.reference, 1e-5))/2.2)
                         * gain, 0, 1)
        self.levels = np.maximum(target, self.levels - dt*1.9)
        self.peaks = np.maximum(self.levels, self.peaks - dt*0.85)
        self.energy = max(self.energy - dt*1.8, min(1., np.sqrt(rms*5)*gain))
        self.bass = max(self.levels[:5])
        return True

    def pixels(self, style, palette):
        colors = PALETTES[palette]
        frame = np.zeros((8, 32), dtype=np.uint8)
        if style == "pulse":
            radius = round(16*self.energy)
            height = 1 + round(3*self.bass)
            for i in range(radius):
                frame[4-height:4+height, [15-i, 16+i]] = colors[i//2]
        else:
            levels, peaks = self.levels, self.peaks
            if style == "mirror":
                def mirror(values):
                    half = values.reshape(16, 2).max(axis=1)
                    return np.r_[half[::-1], half]
                levels, peaks = mirror(levels), mirror(peaks)
            for x in range(32):
                height = round(8*levels[x])
                for y in range(height):
                    frame[7-y, x] = colors[y]
                peak = round(8*peaks[x])
                if peak > height:
                    frame[8-peak, x] = colors[peak-1]
        # Dense two-channel inks may exceed 384 even at minimum brightness.
        # Fall back to a single-channel ramp, preserving symmetry and geometry.
        inks = frame.ravel()
        if MIN_COST[inks].sum() > MATRIX_BUDGET:
            simpler = {2: 1, 3: 4, 5: 4, 7: 6, 8: 1}
            for ink in (8, 2, 5, 3, 7):
                inks[inks == ink] = simpler[ink]
                if MIN_COST[inks].sum() <= MATRIX_BUDGET:
                    break
        return inks.tolist()

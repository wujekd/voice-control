import numpy as np
from pathlib import Path
import soundfile as sf
from scipy.fft import rfft

N = 8192
hz = np.fft.rfftfreq(N, 1 / 48000)


def power(name):
    path = Path(name + ".npy")
    if path.exists() and path.stat().st_mtime > Path(name + ".wav").stat().st_mtime:
        return np.load(path)
    w = np.hanning(N).astype("f")
    s = np.zeros(len(hz))
    for block in sf.blocks(
        name + ".wav", blocksize=128 * N, overlap=N // 2, dtype="float32"
    ):
        mono = block.mean(axis=1)
        frames = np.lib.stride_tricks.sliding_window_view(mono, N)[:: N // 2]
        s += (abs(rfft(frames * w)) ** 2).sum(axis=0, dtype=float)
    np.save(path, s)
    return s


def levels(s):
    def db(a, b):
        return 10 * np.log10(1e-20 + s[(hz >= a) & (hz < b)].sum())

    return np.array(
        [
            db(a, b)
            for a, b in [
                (60, 120),
                (120, 200),
                (200, 350),
                (350, 500),
                (500, 800),
                (80, 350),
                (800, 3500),
                (350, 800),
                (5000, 14000),
            ]
        ]
    )


def shelf(fc, db=3, q=0.7071):
    A = 10 ** (db / 40)
    x = np.tan(np.pi * hz / 48000) / np.tan(np.pi * fc / 48000)
    return (
        A
        * A
        * ((A - x * x) ** 2 + A * (x / q) ** 2)
        / ((1 - A * x * x) ** 2 + A * (x / q) ** 2)
    )


def candidates(k):
    f, c, n, b = map(float, Path(k + ".old.txt").read_text().splitlines()[0].split())
    ps = np.fromfile(k + ".pitch", sep=" ")
    s = power(k + ".old.0.chain")
    ref = power(k + "-ref")
    print(k, np.round([f, c, *np.percentile(ps, [10, 75, 90]), b], 2), flush=True)
    for name, fc, q in [
        ("old", 180, 0.7071),
        ("conservative", 1.15 * f, 0.7071),
        ("selected", 1.2 * f, 0.7071),
        ("ratio", 1.45 * f, 0.7071),
        ("wide", 1.7 * f, 0.7071),
        ("harmonic", np.sqrt(2) * f, 0.7071),
        ("upper", 1.4 * np.percentile(ps, 75), 0.7071),
        ("hybrid", 1.5 * f * np.clip(1 + (10 - b) * 0.015, 0.9, 1.1), 0.7071),
        ("steep", 1.4 * f, 0.8),
        ("middle", 1.55 * f, 0.7071),
    ]:
        fc = np.clip(fc, 180, 410)
        a = levels(s * shelf(fc, q=q)) - levels(s)
        r = levels(s * shelf(fc, 1.5, q)) - levels(ref)
        yield [
            k,
            name,
            fc,
            a[5] - a[6],
            a[7] - a[6],
            r[7] - r[6],
            10 * np.log10(np.interp(f, hz, shelf(fc, q=q))),
        ]


if __name__ == "__main__":
    import pandas as pd

    t = pd.DataFrame(
        [
            row
            for k in Path("../pairs/train").read_text().split()
            for row in candidates(k)
        ],
        columns="id type fc body mud refMud f0".split(),
    )
    t.to_csv("review/screen.csv", index=False)
    print(t.pivot(index="id", columns="type", values="body").round(2))
    print(
        t.groupby("type")
        .agg(
            {
                "body": ["mean", "std"],
                "mud": ["mean", "max"],
                "refMud": ["min", "max"],
                "f0": ["mean", "std"],
            }
        )
        .round(3)
    )

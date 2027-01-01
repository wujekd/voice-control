from metrics import levels, power, sf, np, Path
from scipy.signal import lfilter
import pandas as pd
import base64, json, io, filecmp, shutil
from concurrent.futures import ThreadPoolExecutor

out = Path("review")
out.mkdir(exist_ok=True)
keys = Path("keys").read_text().split()
groups = {
    k: g for g in ("train", "valid") for k in Path("../pairs/" + g).read_text().split()
}


def clip(name):
    with sf.SoundFile(name + ".wav") as file:
        if len(file) > 25 * 48000:
            file.seek(7 * 48000)
        x = file.read(14 * 48000)
    # Use stereo BS.1770 K weighting and two-stage integrated gating on the excerpt.
    y = lfilter([1, -2, 1], [1, -1.99004745483398, 0.99007225036621], x, axis=0)
    y = lfilter(
        [1.53512485958697, -2.69169618940638, 1.19839281085285],
        [1, -1.69065929318241, 0.73248077421585],
        y,
        axis=0,
    )
    z = (
        np.add.reduceat((y * y).sum(axis=1), np.arange(0, len(y), 4800))[
            : len(y) // 4800
        ]
        / 4800
    )
    z = np.convolve(z, np.ones(4) / 4, "valid")
    z = z[z > 10 ** ((-70 + 0.691) / 10)]
    lu = -0.691 + 10 * np.log10(z[z > z.mean() / 10].mean())
    return x, lu, 20 * np.log10(abs(x).max())


def review(k):
    data = {}
    curves = {}
    ref = k + "-ref"
    names = {"dry": k}
    if k in groups:
        names["ref"] = ref
    for m in ["old", "new"]:
        for t in [-100, -50, 0, 50, 100]:
            stem = f"{k}.{m}.{t}"
            if t != 0 or m == "old":
                names[m + str(t)] = stem + ".chain"
            curves[m + str(t)] = [
                list(
                    map(
                        float, Path(stem + ".curve").read_text().splitlines()[0].split()
                    )
                ),
                np.loadtxt(stem + ".curve", skiprows=1)[:, 1:].round(4).tolist(),
            ]
    clips = {a: clip(v) for a, v in names.items()}
    target = min(-21, min(lu - pk - 1 for x, lu, pk in clips.values()))
    for a, (x, lu, pk) in clips.items():
        buf = io.BytesIO()
        sf.write(
            buf, x * 10 ** ((target - lu) / 20), 48000, format="WAV", subtype="PCM_16"
        )
        data[a] = base64.b64encode(buf.getvalue()).decode()
    (out / (k + ".js")).write_text(
        "loadTake(" + json.dumps([k, data, curves, round(target, 2)]) + ")"
    )
    f, c, n, b = map(float, Path(k + ".old.txt").read_text().splitlines()[0].split())
    ps = np.fromfile(k + ".pitch", sep=" ")
    assert abs(np.median(ps) - f) < 0.01 and len(ps) == n
    return [
        k,
        round(f, 1),
        round(c * 100),
        groups.get(k, "extra"),
        *np.percentile(ps, [10, 90]).round().tolist(),
    ]


def metrics(k):
    rows = []
    for m in ["old", "new", "wide"]:
        lines = Path(k + "." + m + ".txt").read_text().splitlines()
        f, c, n, b = map(float, lines[0].split())
        p = np.percentile(np.fromfile(k + ".pitch", sep=" "), [10, 25, 75, 90])
        for line in lines[1:]:
            name, lu, pk = line.split()
            if "." not in name:
                continue
            _, _, t, mode = name.split(".")
            if t == "0" and m == "new":
                assert filecmp.cmp(
                    name + ".wav",
                    name.replace(".new.", ".old.") + ".wav",
                    shallow=False,
                )
            curve = list(
                map(
                    float,
                    Path(f"{k}.{m}.{t}.curve").read_text().splitlines()[0].split(),
                )
            )
            x = levels(power(name))
            r = levels(power(k + "-ref")) if k in groups else np.full_like(x, np.nan)
            rows.append(
                [
                    k,
                    groups.get(k, "extra"),
                    m,
                    mode,
                    int(t),
                    f,
                    c,
                    n,
                    *p,
                    *curve,
                    float(lu),
                    float(pk),
                    *x[:5],
                    x[5] - x[6],
                    x[7] - x[6],
                    x[8] - x[6],
                    x[5] - x[6] - r[5] + r[6],
                    x[7] - x[6] - r[7] + r[6],
                ]
            )
    return rows


if __name__ == "__main__":
    shutil.copyfile(Path(__file__).with_name("index.html"), out / "index.html")
    with ThreadPoolExecutor(4) as pool:
        info = sorted(pool.map(review, keys), key=lambda x: -x[1])
        (out / "takes.js").write_text("const takes=" + json.dumps(info))
        rows = sum(pool.map(metrics, keys), [])
    cols = "LUFS peak b60 b120 b200 b350 b500 body mid air".split()
    df = pd.DataFrame(
        rows,
        columns="key group method mode tone f0 voicedFraction frames p10 p25 p75 p90 shelf F0gain H2gain H3gain".split()
        + cols
        + ["bodyVsRef", "midVsRef"],
    )
    for col in cols:
        df["delta_" + col] = df[col] - df.groupby(["key", "method", "mode"])[
            col
        ].transform("first")
    df.drop(columns=cols[2:7]).to_csv(
        out / "measurements.csv", index=False, float_format="%.5f"
    )
    print(
        df.query("mode=='chain' and tone==-100 and method=='new'")
        .sort_values("f0", ascending=False)[
            ["key", "f0", "shelf", "delta_body", "delta_mid"]
        ]
        .round(2)
        .to_string(index=False)
    )

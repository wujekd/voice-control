from pathlib import Path
import subprocess as sp, concurrent.futures as cf

b = Path("..")
pairs = b / "pairs"
audio = b / "test-audio"
model = next(
    (b / "rc/voice-control-app_artefacts/Release").glob(
        "*/Contents/Resources/models/*gz"
    )
)
items = {}
for key in (pairs / "all").read_text().split():
    items[key] = pairs / "source" / (key + "_clean.wav")
    items[key + "-ref"] = pairs / "source" / (key + "_produced.wav")
for p in (audio / "DAPS").glob("*.wav"):
    items[p.stem] = p
for p in (audio / "Voice references").glob("*.wav"):
    items[p.stem.split(" - ")[1].replace(" ", "_")] = p
for p in (b / "eqreview").glob("*.wav"):
    if "-den" not in p.stem:
        items[p.stem] = p
items["ASMR_full"] = next(audio.glob("Is*.wav"))


def prepare(k):
    sp.run(
        [
            "ffmpeg",
            "-loglevel",
            "error",
            "-y",
            "-i",
            str(items[k]),
            "-ar",
            "48000",
            "-ac",
            "2",
            "-c:a",
            "pcm_f32le",
            k + ".wav",
        ],
        check=True,
    )
    if not k.endswith("-ref"):
        sp.run(["./denoise", model, k], check=True)
        print(k, flush=True)


Path("keys").write_text("\n".join(k for k in items if not k.endswith("-ref")) + "\n")
with cf.ThreadPoolExecutor(5) as pool:
    list(
        pool.map(
            prepare,
            ["ASMR_full"]
            + sorted(
                set(items) - {"ASMR_full"}, key=lambda k: -items[k].stat().st_size
            ),
        )
    )

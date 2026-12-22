import hashlib
import shutil
import struct
import subprocess
import wave
from pathlib import Path

from .constants import OUT_DIR


def load_wav_44100_mono_i16(wav_path: Path):
    if not wav_path.exists():
        return []
    with wave.open(str(wav_path), "rb") as wf:
        nch = wf.getnchannels()
        sw = wf.getsampwidth()
        sr = wf.getframerate()
        raw = wf.readframes(wf.getnframes())
    samples = []
    step = nch * sw
    for i in range(0, len(raw) - step + 1, step):
        acc = 0.0
        for c in range(nch):
            off = i + c * sw
            if sw == 1:
                v = (raw[off] - 128) * 256
            elif sw == 2:
                v = struct.unpack_from("<h", raw, off)[0]
            elif sw == 3:
                val = raw[off] | (raw[off + 1] << 8) | (raw[off + 2] << 16)
                if val & 0x800000:
                    val -= 0x1000000
                v = val >> 8
            else:
                v = struct.unpack_from("<i", raw, off)[0] >> 16
            acc += v
        samples.append(acc / nch)
    if not samples or sr <= 0:
        return []
    out_len = max(1, int(round(len(samples) * 44100.0 / sr)))
    out = []
    for j in range(out_len):
        pos = j * sr / 44100.0
        idx = int(pos)
        frac = pos - idx
        s0 = samples[min(idx, len(samples) - 1)]
        s1 = samples[min(idx + 1, len(samples) - 1)]
        val = int(round(s0 + (s1 - s0) * frac))
        out.append(max(-32768, min(32767, val)))
    return out


def decode_audio_44100_mono_i16(audio_path: Path, trim_silence: bool = False):
    if not audio_path.exists():
        return []
    if audio_path.suffix.lower() == ".wav":
        samples = load_wav_44100_mono_i16(audio_path)
    else:
        cache_dir = OUT_DIR / ".sfx_cache"
        cache_dir.mkdir(parents=True, exist_ok=True)
        st = audio_path.stat()
        key = hashlib.md5(f"{audio_path}:{st.st_size}:{st.st_mtime_ns}".encode()).hexdigest()[:16]
        raw_cache = cache_dir / f"{audio_path.stem}_{key}.s16"
        if not raw_cache.exists():
            ff = shutil.which("ffmpeg")
            if not ff:
                print(f"  [WARN] ffmpeg not found; skipping {audio_path.name}")
                return []
            subprocess.run(
                [ff, "-v", "error", "-y", "-i", str(audio_path), "-ac", "1", "-ar", "44100", "-f", "s16le", str(raw_cache)],
                check=True,
            )
        data = raw_cache.read_bytes()
        samples = list(struct.unpack(f"<{len(data) // 2}h", data))

    if trim_silence and samples:
        lo, hi = 0, len(samples)
        while lo < hi and abs(samples[lo]) < 64:
            lo += 1
        while hi > lo and abs(samples[hi - 1]) < 64:
            hi -= 1
        if hi - lo >= 256:
            samples = samples[lo:hi]
    return samples
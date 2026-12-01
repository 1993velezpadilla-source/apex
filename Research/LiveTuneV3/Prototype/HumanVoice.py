"""Research QA on licensed Vocadito recordings; no private voice recordings."""
import array
import bisect
import csv
import hashlib
import io
import math
import pathlib
import statistics
import subprocess
import sys
import wave
import zipfile

archive_path = pathlib.Path(sys.argv[1])
out = pathlib.Path(sys.argv[2])
exe = str(pathlib.Path(sys.argv[3]).resolve())
mode = sys.argv[4] if len(sys.argv)>4 else 'development'
assert mode in ('development','holdout','fresh')
out.mkdir(parents=True, exist_ok=True)
assert sys.byteorder == "little"
with archive_path.open("rb") as f:
    assert hashlib.file_digest(f, "md5").hexdigest() == "dea40fd18f14d899643c4ba221b33a46"

def labels(raw):
    result = []
    for row in csv.reader(io.StringIO(raw.decode("utf-8-sig", errors="replace"))):
        try:
            t, hz = map(float, row[:2])
        except (ValueError, TypeError):
            continue
        if math.isfinite(t) and math.isfinite(hz) and t >= 0:
            result.append((t, hz))
    return sorted(result)

def decode(raw):
    with wave.open(io.BytesIO(raw), "rb") as w:
        rate, ch, width = w.getframerate(), w.getnchannels(), w.getsampwidth()
        if not (8000 <= rate <= 96000 and ch in (1, 2) and width in (2, 3, 4)):
            raise ValueError("unsupported PCM")
        data = w.readframes(min(w.getnframes(), rate * 15))
    stride = ch * width
    scale = 2 ** (width * 8 - 1)
    mono = array.array("f", (sum(int.from_bytes(data[i+j*width:i+(j+1)*width], "little", signed=True)
                                 for j in range(ch))/(ch*scale) for i in range(0,len(data),stride)))
    return rate, mono

def wav(path, rate, values):
    pcm = array.array("h", (round(max(-1., min(1.,v))*32767) for v in values))
    with wave.open(str(path), "wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(rate); w.writeframes(pcm.tobytes())

def evaluate(rows, reference, key, stable_only=False):
    times = [t for t,_ in reference]
    correct = voiced = false_voiced = missed = octave = unvoiced = 0
    errors = []
    for row in rows:
        t, f = float(row["time"]), float(row[key])
        if t < .05: continue
        k = bisect.bisect_left(times, t)
        candidates = [i for i in (k-1,k) if 0 <= i < len(times)]
        if not candidates: continue
        k = min(candidates, key=lambda i:abs(times[i]-t))
        if abs(times[k]-t) > .02: continue
        target = reference[k][1]
        if stable_only:
            lo, hi = bisect.bisect_left(times, t-.03), bisect.bisect_right(times, t+.03)
            if lo>=hi or times[lo]>t-.02 or times[hi-1]<t+.02: continue
            neighbors = [f for _,f in reference[lo:hi]]
            if target<=0:
                if any(f>0 for f in neighbors): continue
            elif any(f<=0 or abs(1200*math.log2(f/target))>50 for f in neighbors): continue
        if target <= 0:
            unvoiced += 1; false_voiced += int(f>0); continue
        if not 55 <= target <= 1000: continue
        voiced += 1
        if f <= 0: missed += 1; continue
        err = abs(1200*math.log2(f/target))
        errors.append(err); correct += int(err<=50); octave += int(abs(err-1200)<=50)
    return dict(reference_voiced=voiced, correct_50c=correct, missed=missed,
                octave_errors=octave, reference_unvoiced=unvoiced, false_voiced=false_voiced,
                median_cents=round(statistics.median(errors),3) if errors else None)

import json
report = {"source":"https://zenodo.org/records/5578807",
          "authors":"Rachel M. Bittner, Katherine Pasalo, Juan Jose Bosch, Gabriel Meseguer-Brocal, David Rubinstein",
          "license":"CC BY 4.0 https://creativecommons.org/licenses/by/4.0/",
          "archive_md5":"dea40fd18f14d899643c4ba221b33a46",
          "method":"First 15 seconds; mono PCM; causal 10 ms estimate observations compared to closest annotation within 20 ms, no retrospective shift. Descriptive only, not output pitch or perceptual certification. Stable subset excludes reference changes exceeding 50 cents or voiced/unvoiced changes within +/-30 ms; no fitted alignment.",
          "split":mode,"takes":[]}
with zipfile.ZipFile(archive_path) as z:
    names = z.namelist()
    annotations = {pathlib.PurePosixPath(n).stem.removesuffix("_f0"):n for n in names
                   if n.startswith("Annotations/F0/") and n.endswith("_f0.csv")}
    candidates = []
    for n in names:
        if not n.startswith("Audio/") or not n.lower().endswith(".wav"): continue
        base = pathlib.PurePosixPath(n).stem
        if base not in annotations: continue
        ref = labels(z.read(annotations[base]))
        voiced = [f for t,f in ref if t<15 and 55<=f<=1000]
        if len(voiced)<150: continue
        candidates.append((statistics.median(voiced),base,n,ref))
    candidates.sort(key=lambda x:(x[0],x[1]))
    assert len(candidates)>=3
    chosen = [candidates[0],candidates[-1]]
    pinned = next((c for c in candidates if c[1]=="vocadito_24"),candidates[len(candidates)//2])
    if pinned[1] not in {c[1] for c in chosen}: chosen.append(pinned)
    if mode in ('holdout','fresh'):
        excluded={c[1] for c in chosen}
        remaining=[c for c in candidates if c[1] not in excluded]
        assert len(remaining)>=6
        chosen=[remaining[round(i*(len(remaining)-1)/5)] for i in range(6)]
        assert len({c[1] for c in chosen})==6
        assert not excluded.intersection(c[1] for c in chosen)
        if mode == 'fresh':
            excluded.update(c[1] for c in chosen)
            remaining=[c for c in candidates if c[1] not in excluded]
            assert len(remaining)>=6
            chosen=[remaining[round(i*(len(remaining)-1)/5)] for i in range(6)]
            assert len({c[1] for c in chosen})==6
            assert not excluded.intersection(c[1] for c in chosen)
    for median,base,name,ref in chosen:
        rate,x = decode(z.read(name))
        prefix = out/base
        raw = prefix.with_suffix(".f32")
        raw.write_bytes(x.tobytes())
        wav(str(prefix)+"_dry.wav",rate,x)
        subprocess.run([exe,str(raw),str(rate),str(prefix)],check=True)
        with open(str(prefix)+"_pitch.csv") as f: rows=list(csv.DictReader(f))
        take = {"take":base,"rate":rate,"seconds":len(x)/rate,"median_reference_f0":median,
                "standard":evaluate(rows,ref,"standard"),"candidate":evaluate(rows,ref,"experimental")}
        profiles=("standard","short_raw","short_filtered","experimental","conservative","strict_voicing","long_filtered","recent_voicing","recent_10ms","raw_10ms")
        take["ablation"]={key:evaluate(rows,ref,key) for key in profiles}
        take["stable_ablation"]={key:evaluate(rows,ref,key,True) for key in profiles}
        assert take["standard"]["reference_voiced"]>0
        for suffix in ("standard","candidate","candidate_formant","recent10","recent10_formant"):
            p = pathlib.Path(str(prefix)+"_"+suffix+".f32")
            y = array.array("f"); y.frombytes(p.read_bytes())
            assert len(y)==len(x) and all(math.isfinite(v) for v in y)
            take[suffix+"_peak"]=max(abs(v) for v in y)
            if suffix.endswith("formant"): assert take[suffix+"_peak"] <= .980001
            take[suffix+"_rms"]=math.sqrt(sum(float(v)*v for v in y)/len(y))
            assert take[suffix+"_rms"]>1e-7
            wav(str(prefix)+"_"+suffix+".wav",rate,y)
            p.unlink()
        raw.unlink()
        report["takes"].append(take)
        print(json.dumps(take))
(out/"VOCADITO_REPORT.json").write_text(json.dumps(report,indent=2)+"\n")

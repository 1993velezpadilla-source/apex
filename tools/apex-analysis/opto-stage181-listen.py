"""Build private, randomized, level-matched listening trials from public source audio.
No source recordings or rendered audio are published by CI."""
import argparse, hashlib, io, json, pathlib, secrets, subprocess, tempfile, urllib.request, zipfile
import numpy as np
import soundfile as sf

URL = "https://medias.audiofanzine.com/files/flac-article-470885.zip"
SHA = "a49ef2eda7d1587027a64b6136004df90261abf0bbeab007124780adfbbe19c7"
CASES = [
    ("vocal06","01_voix_dry.flac","06_voix_silver.flac",-3,25,8),
    ("vocal10","01_voix_dry.flac","10_voix_r37_silver.flac",-6,30,10),
    ("vocal15","01_voix_dry.flac","15_voix_10_silver.flac",0,50,22),
    ("mix31","26_mix_dry.flac","31_mix_silver.flac",-3,25,6),
]
def rms(x):
    return float(np.sqrt(np.mean(x*x)))
def main():
    p=argparse.ArgumentParser()
    p.add_argument("--archive",type=pathlib.Path)
    p.add_argument("--exe",type=pathlib.Path,default=pathlib.Path(__file__).resolve().parent/"opto-audition.exe")
    p.add_argument("--out",type=pathlib.Path,default=pathlib.Path("private-audition"))
    p.add_argument("--metrics",type=pathlib.Path,default=pathlib.Path("stage181-metrics.json"))
    a=p.parse_args()
    a.out.mkdir(parents=True,exist_ok=False)
    rng=secrets.SystemRandom()
    key={}; metrics=[]
    with tempfile.TemporaryDirectory() as tmp:
        root=pathlib.Path(tmp)
        archive=a.archive
        if archive is None:
            archive=root/"reference.zip"
            with urllib.request.urlopen(URL,timeout=180) as response, archive.open("wb") as dest:
                while chunk:=response.read(1024*1024): dest.write(chunk)
        assert hashlib.sha256(archive.read_bytes()).hexdigest()==SHA,"Reference hash mismatch"
        with zipfile.ZipFile(archive) as z:
            for name,dry,wet,trim,pr,gain in CASES:
                x,fs=sf.read(io.BytesIO(z.read(dry)),always_2d=True)
                target,ft=sf.read(io.BytesIO(z.read(wet)),always_2d=True)
                assert ft==fs and target.shape==x.shape and np.isfinite(target).all()
                sf.write(root/"dry.wav",x*10**(trim/20),fs,subtype="FLOAT")
                subprocess.run([str(a.exe.resolve()),str(root/"dry.wav"),str(root/name),str(pr),str(gain)],check=True)
                before,fb=sf.read(root/name/"full.wav",always_2d=True)
                after,fa=sf.read(root/name/"integrated.wav",always_2d=True)
                assert fa==fb==fs and before.shape==after.shape==target.shape
                # Hold out the first quarter used for prior scalar calibration.
                for i in range(1,4):
                    sl=slice(i*len(x)//4,(i+1)*len(x)//4)
                    raw={"Silver":target[sl],"Stage157":before[sl],"Stage180":after[sl]}
                    levels={k:rms(v) for k,v in raw.items()}
                    assert min(levels.values())>1e-8
                    matched={k:v*(levels["Silver"]/levels[k]) for k,v in raw.items()}
                    # Identical short edge fades and one shared headroom factor.
                    fade=min(round(.01*fs),len(target[sl])//2)
                    window=np.ones(len(target[sl]))
                    window[:fade]=np.linspace(0,1,fade)
                    window[-fade:]=np.linspace(1,0,fade)
                    matched={k:v*window[:,None] for k,v in matched.items()}
                    common=min(1.,.89/max(float(np.max(np.abs(v))) for v in matched.values()))
                    trial=f"{name}-{i}"
                    d=a.out/trial;d.mkdir()
                    labels=list(matched);rng.shuffle(labels)
                    key[trial]={}
                    check=[]
                    for letter,k in zip("ABC",labels):
                        file=d/f"{letter}.wav"
                        sf.write(file,matched[k]*common,fs,subtype="PCM_24")
                        reread,rate=sf.read(file,always_2d=True)
                        assert rate==fs and reread.shape==matched[k].shape and np.isfinite(reread).all()
                        assert np.max(np.abs(reread))<=.891
                        check.append(rms(reread))
                        key[trial][letter]=k
                    spread=20*np.log10(max(check)/min(check))
                    assert spread<.1, f"{trial}: level spread {spread}"
                    metrics.append(dict(trial=trial,seconds=len(window)/fs,level_spread_db=float(spread),raw_rms_dbfs={k:20*np.log10(v) for k,v in levels.items()},shared_headroom_db=20*np.log10(common)))
    assert len(key)==12 and sum(len(v) for v in key.values())==36
    (a.out/"ANSWER_KEY_KEEP_CLOSED.json").write_text(json.dumps(key,indent=2))
    (a.out/"scores.csv").write_text("trial,closest_pair,preferred,brightness_notes,texture_notes\n"+"".join(f"{t},,,,\n" for t in key))
    a.metrics.write_text(json.dumps(dict(trials=metrics,files=36,max_level_spread_db=max(m["level_spread_db"] for m in metrics)),indent=2))
    print("PASS 12 randomized trials, 36 PCM24 files; max RMS spread",max(m["level_spread_db"] for m in metrics))
if __name__=="__main__":main()

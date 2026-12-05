"""Prepare reproducible CC0 real audio fixtures. No plugin execution.
Run on Windows with numpy==2.3.5 scipy==1.16.3 soundfile==0.13.1.
Usage: python prepare_precision_real_audio.py OUTPUT_DIR
Source bytes are verified against Wikimedia Commons' published SHA-1 and size.
Both engines must consume the same prepared float WAV PCM hash.
"""
import argparse
import hashlib
import io
import json
import math
import urllib.request
import urllib.error
import time
from email.utils import parsedate_to_datetime
from datetime import datetime, timezone
from pathlib import Path
import numpy as np
import soundfile as sf
from scipy.signal import resample_poly

RATE=48000
SOURCES=[
    ("vocal","https://upload.wikimedia.org/wikipedia/commons/a/a8/Tuvan_Internationale_Vocal%2C_Self_Recorded.wav",
     "435268f909dfaae03c84a34c50dea24f2393dc96",8902734,"Cactus Ronin",
     "https://commons.wikimedia.org/wiki/File:Tuvan_Internationale_Vocal,_Self_Recorded.wav",12.0),
    ("djembe","https://upload.wikimedia.org/wikipedia/commons/d/de/Ceramic_Djembe.wav",
     "f4742b9a732408ac953de6e51a6a148709a768c8",4204692,"RutgerMuller",
     "https://commons.wikimedia.org/wiki/File:Ceramic_Djembe.wav",12.0),
    ("bongo","https://upload.wikimedia.org/wikipedia/commons/7/7a/Bongo_sound.wav",
     "67403341d6fbdbe279ba21bf6a5c5a4a3bc0b48b",426254,"MarleneAyni",
     "https://commons.wikimedia.org/wiki/File:Bongo_sound.wav",12.0),
]
def pcm_hash(x):
    return hashlib.sha256(np.ascontiguousarray(x,dtype="<f4").tobytes()).hexdigest()
def fetch_source(out,name,url,sha1,size):
    # Cache original CC0 source bytes, never a commercial plugin. Every cache hit
    # must match the original published length and SHA-1.
    cache=out.parent/"precision-source-cache"
    cache.mkdir(parents=True,exist_ok=True)
    path=cache/(sha1+".wav")
    def valid(data):
        return len(data)==size and hashlib.sha1(data).hexdigest()==sha1
    if path.exists():
        data=path.read_bytes()
        if valid(data): return data
        path.unlink()
    req=urllib.request.Request(url,headers={"User-Agent":"APEX-PrecisionC-Research/1.0 (https://github.com/1993velezpadilla-source/apex)"})
    for attempt in range(3):
        try:
            print("FETCH_CC0",name,"attempt",attempt+1,flush=True)
            with urllib.request.urlopen(req,timeout=60) as response:
                data=response.read(size+1)
            if not valid(data): raise ValueError("Source integrity failed: "+name)
            path.write_bytes(data)
            return data
        except urllib.error.HTTPError as e:
            if e.code not in (429,502,503,504) or attempt==2: raise
            delay=30*(attempt+1)
            header=e.headers.get("Retry-After")
            if header:
                try: retry=float(header)
                except ValueError:
                    retry=(parsedate_to_datetime(header)-datetime.now(timezone.utc)).total_seconds()
                delay=max(delay,retry)
            # Do not ignore long rate-limit intervals or change hosts to evade them.
            if delay>120: raise
            print("SOURCE_RETRY",name,e.code,"seconds",delay,flush=True)
            time.sleep(delay)
        except urllib.error.URLError:
            if attempt==2: raise
            time.sleep(30*(attempt+1))
    raise RuntimeError("Source fetch exhausted: "+name)

def prepare(out):
    out.mkdir(parents=True,exist_ok=True)
    manifest=[]
    for name,url,sha1,size,author,page,max_seconds in SOURCES:
        data=fetch_source(out,name,url,sha1,size)
        x,rate=sf.read(io.BytesIO(data),dtype="float64",always_2d=True)
        original_frames,channels=x.shape
        if channels not in (1,2) or not np.isfinite(x).all():
            raise ValueError("Unsupported input "+name)
        x=x[:min(len(x),int(rate*max_seconds))]
        if rate!=RATE:
            g=math.gcd(rate,RATE)
            x=resample_poly(x,RATE//g,rate//g,axis=0)
        if channels==1: x=np.repeat(x,2,axis=1)
        peak=float(np.max(np.abs(x)))
        if peak<1e-5: raise ValueError("Silent source "+name)
        # Peak normalization only; no compression, limiting or noise gate.
        x=x*(10**(-3/20)/peak)
        # One second of silence before and after each recording, for reset/tail.
        x=np.pad(x,((RATE,RATE),(0,0))).astype("<f4")
        target=out/(name+".wav")
        sf.write(target,x,RATE,subtype="FLOAT")
        readback,r=sf.read(target,dtype="float32",always_2d=True)
        if r!=RATE or not np.array_equal(readback,x): raise ValueError("WAV write mismatch")
        manifest.append(dict(name=name,author=author,license="CC0-1.0",source_page=page,
            source_url=url,source_sha1=sha1,source_sha256=hashlib.sha256(data).hexdigest(),
            source_bytes=size,source_rate=rate,source_frames=original_frames,source_channels=channels,
            sample_rate=RATE,frames=len(x),channels=2,peak_dbfs=-3,pcm_sha256=pcm_hash(x),
            preparation="first up to 12 seconds; polyphase resample; duplicate mono; peak normalize; one second silent padding each end"))
    (out/"manifest.json").write_text(json.dumps(manifest,indent=2),encoding="utf-8")
    print("REAL_AUDIO_FIXTURES_PREPARED",len(manifest),flush=True)
if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("output",type=Path)
    prepare(p.parse_args().output)

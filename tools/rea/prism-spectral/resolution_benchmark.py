import json
import numpy as np
from itertools import product

# Independent numerical oracle for the existing sqrt-Hann, 75%-overlap STFT.
# This is not a benchmark of the native C++ engine or a reference measurement.
def run_case(n, fs):
    hop = n // 4
    w = np.sqrt(0.5 - 0.5 * np.cos(2*np.pi*np.arange(n)/n))
    rng = np.random.default_rng(2701)
    x = rng.uniform(-0.4, 0.4, n*12)
    padded = np.pad(x, (n, n))
    y = np.zeros_like(padded)
    for start in range(0, len(padded)-n+1, hop):
        seg = padded[start:start+n] * w
        y[start:start+n] += np.fft.irfft(np.fft.rfft(seg), n=n)*w*.5
    err = float(np.max(np.abs(y[n:n+len(x)]-x)))
    assert err < 1e-12
    # A fixed 100 Hz separation. Report leakage of a complex 1 kHz tone
    # into the exact analysis frequency 1100 Hz (not a nearest-bin sample).
    # Normalised window DTFT: independent of arbitrary fractional bin offsets.
    leakage = float(20*np.log10(max(abs(np.dot(w,np.exp(2j*np.pi*100*np.arange(n)/fs)))/w.sum(), 1e-15)))
    # Count radix-2 complex butterfly operations: two FFTs per channel per hop.
    butterflies = int(2*(n//2)*np.log2(n)*(fs/hop))
    return dict(fft=n,fs=fs,hop=hop,bins=n//2+1,bin_hz=fs/n,latency_ms=1000*n/fs,leakage_100hz_db=leakage,reconstruction_max=err,butterflies_per_second_per_channel=butterflies)
if __name__=='__main__':
    rows=[run_case(n,fs) for n,fs in product((1024,2048,4096),(44100,48000,96000,192000))]
    print(json.dumps(rows,indent=2,allow_nan=False))

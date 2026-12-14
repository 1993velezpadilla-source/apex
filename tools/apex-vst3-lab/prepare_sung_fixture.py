"""vocadito 1, Bittner et al., CC BY 4.0, doi:10.5281/zenodo.5578259."""
import sys
from math import gcd
import numpy as np
from scipy.io import wavfile
from scipy.signal import resample_poly

rate, data = wavfile.read(sys.argv[1])
samples = data.astype(float) / (2**(data.dtype.itemsize*8-1))
if samples.ndim == 2:
    samples = samples.mean(axis=1)
common = gcd(rate,48000)
samples = resample_poly(samples,48000//common,rate//common)
# Start before the sustained edited syllable at 2.276 s in the source.
samples[96000:240000].astype('<f4').tofile(sys.argv[2])

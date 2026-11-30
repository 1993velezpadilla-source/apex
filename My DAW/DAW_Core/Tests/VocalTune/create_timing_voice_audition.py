"""Reproducible licensed singing A/B, original sample rate, fixed singer #24.
Requires NumPy. No file here is an Antares/Celemony reference output.
"""
import argparse, hashlib, io, json, pathlib, subprocess, sys, wave, zipfile
import numpy as np

p=argparse.ArgumentParser()
p.add_argument('--archive',required=True)
p.add_argument('--renderer',required=True)
p.add_argument('--output',required=True)
a=p.parse_args()
archive=pathlib.Path(a.archive)
if hashlib.md5(archive.read_bytes()).hexdigest()!='dea40fd18f14d899643c4ba221b33a46':
    sys.exit('Unexpected dataset archive; refusing substitution')
out=pathlib.Path(a.output);out.mkdir(parents=True,exist_ok=True)
with zipfile.ZipFile(archive) as z:
    with wave.open(io.BytesIO(z.read('Audio/vocadito_24.wav')),'rb') as reader:
        assert reader.getsampwidth()==2 and reader.getnchannels()==1
        rate=reader.getframerate()
        pcm=np.frombuffer(reader.readframes(reader.getnframes()),dtype='<i2').astype(np.float32)/32768.
# Preserve the full licensed phrase, including leading/trailing silence.
raw=out/'source.f32';pcm.astype('<f4').tofile(raw)
prefix=out/'vocadito_24'
subprocess.run([a.renderer,str(raw),str(rate),str(prefix)],check=True)
report=json.loads((out/'vocadito_24_map.json').read_text())
metrics={}
report['archive_md5']='dea40fd18f14d899643c4ba221b33a46'
report['archive_entry']='Audio/vocadito_24.wav'
report['numpy_version']=np.__version__
for label,data in [('source',pcm)]+[(label,np.fromfile(str(prefix)+suffix,dtype='<f4')) for label,suffix in [('time','_time.f32'),('pitch_and_time','_pitch_and_time.f32')]]:
    if data.shape!=pcm.shape or not np.all(np.isfinite(data)):raise RuntimeError('Invalid rendered PCM')
    with wave.open(str(out/(label+'.wav')),'wb') as writer:
        writer.setnchannels(1);writer.setsampwidth(2);writer.setframerate(rate)
        writer.writeframes(np.rint(np.clip(data,-1.,32767/32768)*32768).astype('<i2').tobytes())
    metrics[label]={'clipped_samples_in_pcm16':int(np.count_nonzero((data < -1.) | (data > 32767/32768))),'peak':float(np.max(np.abs(data))),'rms':float(np.sqrt(np.mean(data.astype(float)**2))),'max_adjacent_step':float(np.max(np.abs(np.diff(data)))),'float_sha256':hashlib.sha256(data.astype('<f4').tobytes()).hexdigest()}
    if label!='source' and np.array_equal(data,pcm):raise RuntimeError('Timing did not change actual PCM')
report['descriptive_pcm_metrics']=metrics
report['limits']='No automatic perceptual, commercial-parity or glitch-free certification; listen to source/time/pitch_and_time at matched level. Timing edit shifts central span by 80 ms; pitch_and_time additionally raises detected notes by 2 semitones, with source-domain consonant protection.'
(out/'report.json').write_text(json.dumps(report,indent=2)+'\n')
(out/'ATTRIBUTION.txt').write_text('''vocadito: A dataset of solo vocals with f0, note, and lyric Annotations.
Rachel M. Bittner, Katherine Pasalo, Juan José Bosch,
Gabriel Meseguer-Brocal, David Rubinstein, 2021.
Official record: https://zenodo.org/records/5578807
License: Creative Commons Attribution 4.0 International (CC BY 4.0)
https://creativecommons.org/licenses/by/4.0/
Archive MD5: dea40fd18f14d899643c4ba221b33a46
Excerpt: Audio/vocadito_24.wav (full phrase, original sample rate).
source.wav is a PCM re-encoding; time.wav is APEX's 80-ms timing edit;
pitch_and_time.wav additionally raises detected notes by 2 semitones.
No endorsement by the singers/authors or Antares/Celemony is implied.
''')
# WAVs + metrics are the audition deliverable, raw float inputs are reproducible.
for f in out.glob('*.f32'):f.unlink()
print(json.dumps(report,indent=2))

"""One-run QA handoff. No checkout of the handoff commit or untrusted code."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from urllib.request import Request, urlopen
from urllib.parse import quote
import hashlib
import json
import os
import re
import sys
import time

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import padding, rsa
from cryptography.hazmat.primitives.ciphers.aead import AESGCM

os.umask(0o077)
root = Path(os.environ['RUNNER_TEMP']) / 'qa'
identity = root / 'local.pem'
context = os.environ['GITHUB_SHA'].encode()
repo = os.environ['GITHUB_REPOSITORY']


def demand(condition):
    if not condition:
        raise ValueError('Invalid transfer')


def prepare():
    root.mkdir(mode=0o700, exist_ok=True)
    key = rsa.generate_private_key(public_exponent=65537, key_size=3072)
    identity.write_bytes(key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                                           serialization.NoEncryption()))
    (root/'recipient.pem').write_bytes(key.public_key().public_bytes(
        serialization.Encoding.PEM, serialization.PublicFormat.SubjectPublicKeyInfo))


def fetch(path, limit):
    accept = 'application/vnd.github.raw+json' if path.startswith('git/blobs/') else 'application/vnd.github+json'
    request = Request('https://api.github.com/repos/'+repo+'/'+path, headers={
        'Accept': accept, 'Authorization': 'Bearer ' + os.environ['GH_TOKEN'],
        'User-Agent': 'APEX-session-QA'})
    for attempt in range(4):
        try:
            with urlopen(request, timeout=45) as stream:
                data = stream.read(limit+1)
            demand(len(data)<=limit)
            return data
        except OSError:
            if attempt==3:
                raise
            time.sleep(2**attempt)


def blob(digest):
    demand(re.fullmatch('[0-9a-f]{40}',digest))
    data = fetch('git/blobs/'+digest, 5200000)
    demand(hashlib.sha1(b'blob '+str(len(data)).encode()+b'\0'+data).hexdigest()==digest)
    return data


def handoff():
    # Read only a Git object ID from a fast-forward commit by the operator.
    endpoint = 'commits/'+quote(os.environ['GITHUB_REF_NAME'], safe='')
    for _ in range(90):
        state = json.loads(fetch(endpoint, 5000000))
        if state['sha'] != context.decode():
            demand(state['parents'][0]['sha']==context.decode())
            m = re.fullmatch(r'QA handoff ([0-9a-f]{40}) \[skip ci\]', state['commit']['message'].strip())
            demand(m is not None)
            return blob(m[1])
        time.sleep(8)
    raise TimeoutError('No handoff')


def receive():
    print('Awaiting the operator for this run',flush=True)
    record = handoff()
    private = serialization.load_pem_private_key(identity.read_bytes(),password=None)
    identity.unlink()
    wrap = private.decrypt(record[:384], padding.OAEP(mgf=padding.MGF1(hashes.SHA256()),
                           algorithm=hashes.SHA256(),label=context))
    del private
    payload = json.loads(AESGCM(wrap).decrypt(record[384:396],record[396:],context))
    demand(payload['run']==int(os.environ['GITHUB_RUN_ID']))
    demand(1<=len(payload['parts'])<=40)
    print('Handoff authenticated for this run',flush=True)
    with ThreadPoolExecutor(max_workers=3) as pool:
        sealed = b''.join(pool.map(blob,payload['parts']))
    demand(hashlib.sha256(sealed).hexdigest()==payload['digest'])
    file = AESGCM(bytes.fromhex(payload['key'])).decrypt(sealed[:12],sealed[12:],b'APEX private QA v1')
    demand(hashlib.sha256(file).hexdigest()==payload['expected'])
    (root/'input.apexzip').write_bytes(file)
    print('Package integrity verified',flush=True)


if __name__=='__main__':
    try:
        if sys.argv[1]=='prepare':
            prepare()
        elif sys.argv[1]=='receive':
            receive()
        else:
            sys.exit(2)
    except Exception as exc:
        print('Delivery stopped:', type(exc).__name__,flush=True)
        sys.exit(1)

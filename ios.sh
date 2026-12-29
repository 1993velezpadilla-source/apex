#!/bin/sh
# APEX Universal. Instalador para a-Shell mini, iOS y iPadOS 27+.
# Se guarda una copia del asistente en la carpeta privada de a-Shell.
# El bloque completo debe llegar antes de comenzar.
if [ "$TERM_PROGRAM" != "a-Shell" ] || [ ! -d "$HOME/Documents" ]; then
    echo 'Ejecuta esta línea en a-Shell mini en tu iPhone o iPad.'
else
    echo 'APEX · Preparando la instalación…'
    folder="$HOME/Documents/.apex-setup"
    if mkdir -p "$folder" && printf '%s\n' '"""APEX Universal para iPhone y iPad. Asistente de pruebas para a-Shell mini.

Solo se usa el flujo público de Xziel. El paquete para dispositivo puede
estar publicado antes de que terminen las pruebas del simulador.
Se requiere iOS/iPadOS 27+, Wi-Fi, WireGuard y una cuenta Apple.
La firma y el emparejamiento se hacen en el dispositivo mediante siboot.
El asistente de APEX no pide ni almacena contraseñas.
https://github.com/FrizzleM/siboot/tree/ab05266b37d5551d46a9788cd7eeb5709e04f45b/ashell
"""
import json
import http.client
import time
import urllib.error
from urllib.parse import urlsplit
import hashlib
import os
from pathlib import Path
import plistlib
import re
import ssl
import subprocess
import sys
import tempfile
import urllib.request
import zipfile

BUILD = '\''ab05266b37d5551d46a9788cd7eeb5709e04f45b'\''
DIGEST = '\''f97ad844127ab6dd308da7a3e2c1f8ca1e9d96fb9d55478a63b3ab32e53cdb48'\''
URL = '\''https://raw.githubusercontent.com/FrizzleM/siboot/'\'' + BUILD + '\''/ashell/bin/siboot.zip'\''
MAX_HELPER = 4 * 1024 * 1024


class Stop(Exception):
    pass


def digest(path):
    sha = hashlib.sha256()
    with path.open('\''rb'\'') as handle:
        for chunk in iter(lambda: handle.read(262144), b'\'''\''):
            sha.update(chunk)
    return sha.hexdigest()


def from_stream(source, target, expected, limit, show=False):
    """Escribe solo el archivo solicitado y solo si coincide por completo."""
    sha = hashlib.sha256()
    tmp = None
    total, percent = limit, 25
    try:
        with tempfile.NamedTemporaryFile(dir=str(target.parent), delete=False) as out:
            tmp = out.name
            for chunk in iter(lambda: source.read(262144), b'\'''\''):
                limit -= len(chunk)
                if limit < 0:
                    raise Stop('\''Descarga demasiado grande. Se detuvo el proceso.'\'')
                sha.update(chunk)
                out.write(chunk)
                if show and percent < 100 and 100 * (total-limit) >= total * percent:
                    print('\''  %d%%'\'' % percent, flush=True)
                    percent += 25
        if sha.hexdigest() != expected:
            raise Stop('\''El archivo no coincide con la versión prevista. No se usará.'\'')
        os.replace(tmp, target)
        tmp = None
    finally:
        if tmp:
            try:
                os.remove(tmp)
            except FileNotFoundError:
                pass



REPO = '\''1993velezpadilla-source/apex'\''
REPO_ID = 1399868804
OWNER_ID = 245638765
FLOW = 462503771
WORKFLOW = '\''.github/workflows/apex-ios-universal.yml'\''
API = '\''https://api.github.com/repos/'\'' + REPO + '\''/actions/'\''
PUBLIC = '\''https://nightly.link/'\'' + REPO + '\''/actions/'\''
MAX_SIZE = 300 * 1024 * 1024

def allowed(url):
    u = urlsplit(url)
    host = u.hostname or '\'''\''
    return (u.scheme == '\''https'\'' and not u.username and not u.password
            and u.port in (443, None) and
            (host in {'\''nightly.link'\'', '\''raw.githubusercontent.com'\'', '\''github.com'\'',
                      '\''objects.githubusercontent.com'\'', '\''release-assets.githubusercontent.com'\'',
                      '\''api.github.com'\''} or host.endswith('\''.blob.core.windows.net'\'')
             or host.endswith('\''.actions.githubusercontent.com'\'')))


class OnlyHTTPS(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        if not allowed(newurl):
            raise Stop('\''Redirección desconocida. Descarga cancelada.'\'')
        return super().redirect_request(req, fp, code, msg, headers, newurl)


def client():
    ctx = ssl.create_default_context()
    if not ctx.cert_store_stats().get('\''x509_ca'\''):
        try:
            import certifi
            ctx.load_verify_locations(certifi.where())
        except (ImportError, OSError):
            pass
    return urllib.request.build_opener(OnlyHTTPS(), urllib.request.HTTPSHandler(context=ctx))

def metadata(path):
    req = urllib.request.Request(API + path, headers={
        '\''Accept'\'': '\''application/vnd.github+json'\'',
        '\''User-Agent'\'': '\''APEX-iOS-installer'\'',
        '\''Cache-Control'\'': '\''no-cache'\''})
    try:
        with client().open(req, timeout=18) as stream:
            if urlsplit(stream.geturl()).hostname != '\''api.github.com'\'':
                raise Stop('\''Respuesta inesperada de GitHub.'\'')
            data = json.loads(stream.read(2_000_000))
            if not isinstance(data, dict):
                raise Stop('\''Respuesta de GitHub incompleta.'\'')
            return data
    except urllib.error.HTTPError as e:
        e.close()
        if e.code in (403, 429):
            raise Stop('\''GitHub limitó las consultas. Espera un rato y repite la línea.'\'')
        raise Stop('\''GitHub no respondió. Repite la línea en unos minutos.'\'')
    except (OSError, ValueError, http.client.HTTPException):
        raise Stop('\''No pude leer GitHub. Comprueba el Wi-Fi y repite la línea.'\'')


def candidate(r):
    return (r.get('\''workflow_id'\'') == FLOW and r.get('\''path'\'') == WORKFLOW
            and r.get('\''event'\'') == '\''push'\'' and (r.get('\''actor'\'') or {}).get('\''id'\'') == OWNER_ID
            and (r.get('\''repository'\'') or {}).get('\''id'\'') == REPO_ID
            and (r.get('\''head_repository'\'') or {}).get('\''id'\'') == REPO_ID
            and isinstance(r.get('\''id'\''), int) and isinstance(r.get('\''run_number'\''), int)
            and r['\''run_number'\''] >= 52 and re.fullmatch('\''[0-9a-f]{40}'\'', r.get('\''head_sha'\'', '\'''\'')))


def pair(r, files):
    prefix = '\''APEX-Magenta-Universal-%d'\'' % r['\''run_number'\'']
    found = {}
    for f in files:
        w = f.get('\''workflow_run'\'') or {}
        if (f.get('\''name'\'') not in (prefix + '\''-IPA'\'', prefix + '\''.ipa'\'')
            or w.get('\''id'\'') != r['\''id'\''] or w.get('\''head_sha'\'') != r['\''head_sha'\'']
            or w.get('\''head_repository_id'\'') != REPO_ID or w.get('\''repository_id'\'') != REPO_ID
            or f.get('\''expired'\'') is not False or not isinstance(f.get('\''id'\''), int)
            or not isinstance(f.get('\''size_in_bytes'\''), int) or not 0 < f['\''size_in_bytes'\''] <= MAX_SIZE
            or not re.fullmatch('\''sha256:[a-f0-9]{64}'\'', f.get('\''digest'\'') or '\'''\'')):
            continue
        if f['\''name'\''] in found:
            return None
        found[f['\''name'\'']] = f
    if len(found) == 2:
        return (r, found[prefix + '\''-IPA'\''], found[prefix + '\''.ipa'\''])


def latest():
    print('\''Buscando APEX en GitHub…'\'', flush=True)
    data = metadata('\''workflows/%d/runs?event=push&per_page=10'\'' % FLOW)
    runs = [r for r in data.get('\''workflow_runs'\'', []) if candidate(r)]
    for r in sorted(runs, key=lambda a: a['\''run_number'\''], reverse=True):
        files = metadata('\''runs/%d/artifacts?per_page=100'\'' % r['\''id'\'']).get('\''artifacts'\'', [])
        build = pair(r, files)
        if build:
            return build
    raise Stop('\''Aún no hay un IPA universal verificable. Vuelve a intentarlo más tarde.'\'')


def fetch(urls, dest, sha, limit, title):
    opener = client()
    last = None
    for i, url in enumerate(urls):
        if not allowed(url):
            raise Stop('\''Dirección no permitida.'\'')
        if i:
            print('\''Reintentando la descarga…'\'', flush=True)
        try:
            with opener.open(url, timeout=50) as stream:
                if stream.status != 200 or not allowed(stream.geturl()):
                    raise Stop('\''GitHub no devolvió el archivo solicitado.'\'')
                from_stream(stream, dest, sha, limit, show=title == "APEX")
            return
        except urllib.error.HTTPError as err:
            last = err.code
            err.close()
        except (OSError, http.client.HTTPException) as err:
            if getattr(err, '\''errno'\'', None) in (13, 28, 30):
                raise
            last = None
    if last in (404, 410) and title == '\''APEX'\'':
        raise Stop('\''GitHub ya no ofrece este IPA. Vuelve a intentarlo en unos minutos.'\'')
    raise Stop('\''Falló la descarga de '\'' + title + '\''. Revisa el Wi-Fi y repite el comando.'\'')


def helper(cache):
    path = cache / ('\''siboot-'\'' + DIGEST[:16] + '\''.zip'\'')
    if not (path.is_file() and path.stat().st_size <= MAX_HELPER and digest(path) == DIGEST):
        print('\''Descargando siboot 2.6.1…'\'', flush=True)
        fetch((URL, URL), path, DIGEST, MAX_HELPER, '\''siboot'\'')
    return path


def download_ipa(cache):
    r, outer, device = latest()
    n = r['\''run_number'\'']
    print('\''APEX #%d · %s'\'' % (n, r['\''head_branch'\'']), flush=True)
    if r.get('\''conclusion'\'') != '\''success'\'':
        print('\''Versión de prueba. El flujo completo aún no figura como aprobado.'\'', flush=True)
    filename = device['\''name'\'']
    target = cache / filename
    size = device['\''size_in_bytes'\'']
    expected = device['\''digest'\''][7:]
    if target.is_file() and target.stat().st_size == size and digest(target) == expected:
        print('\''IPA local verificado.'\'', flush=True)
    else:
        print('\''Descargando IPA de GitHub…'\'', flush=True)
        archive = cache / ('\''APEX-%d-download.zip'\'' % n)
        # nightly.link solo resuelve la descarga pública. Los dos SHA-256
        # llegan directamente desde GitHub y deben coincidir.
        urls = (PUBLIC + '\''artifacts/%d.zip'\'' % outer['\''id'\''],
                PUBLIC + '\''runs/%d/%s.zip'\'' % (r['\''id'\''], outer['\''name'\'']))
        fetch(urls, archive, outer['\''digest'\''][7:], outer['\''size_in_bytes'\''], '\''APEX'\'')
        try:
            with zipfile.ZipFile(archive) as z:
                files = [x for x in z.infolist() if x.filename == filename]
                if len(files) != 1 or files[0].file_size != size:
                    raise Stop('\''No coincide el IPA de esta versión.'\'')
                with z.open(files[0]) as src:
                    from_stream(src, target, expected, size)
            print('\''  100% · IPA verificado'\'', flush=True)
        finally:
            archive.unlink(missing_ok=True)
    if not apex_ipa(target):
        raise Stop('\''Este paquete no es el APEX universal de Xziel.'\'')
    return target


def apex_ipa(path):
    """Comprueba la estructura sin extraer ni ejecutar el contenido del IPA."""
    try:
        with zipfile.ZipFile(path) as z:
            infos = [e for e in z.infolist() if re.fullmatch(r'\''Payload/[^/]+\.app/Info\.plist'\'', e.filename)]
            if len(infos) != 1 or infos[0].file_size > 2_000_000:
                return False
            info = plistlib.loads(z.read(infos[0]))
            if not isinstance(info, dict) or info.get('\''CFBundleIdentifier'\'') != '\''com.xziel.apex'\'':
                return False
            exe = info.get('\''CFBundleExecutable'\'')
            folder = infos[0].filename.rsplit('\''/'\'', 1)[0]
            return (isinstance(exe, str) and '\''/'\'' not in exe and
                    z.getinfo(folder + '\''/'\'' + exe).file_size > 0 and
                    '\''iPhoneOS'\'' in info.get('\''CFBundleSupportedPlatforms'\'', ['\''iPhoneOS'\'']) and
                    {1, 2}.issubset(info.get('\''UIDeviceFamily'\'', [])))
    except (OSError, EOFError, ValueError, KeyError, TypeError, zipfile.BadZipFile,
            plistlib.InvalidFileException, RuntimeError):
        return False


def save_loopback(docs, wireguard):
    # Plantilla local de siboot. Nunca sustituye una configuración del usuario.
    data = wireguard.CONFIG.encode('\''utf-8'\'')
    if b'\''Endpoint = 127.0.0.1:51820\n'\'' not in data or b'\''AllowedIPs = 10.7.0.1/32\n'\'' not in data:
        raise Stop('\''El perfil de WireGuard no es el esperado.'\'')
    for name in ('\''Loopback.conf'\'', '\''APEX-Loopback.conf'\''):
        target = docs / name
        try:
            with target.open('\''xb'\'') as f:
                f.write(data)
        except FileExistsError:
            if (target.is_symlink() or not target.is_file() or target.stat().st_size != len(data)
                    or target.read_bytes() != data):
                continue
        return name
    raise Stop('\''Hay dos perfiles distintos con esos nombres. Guarda tus copias antes de continuar.'\'')


def setup_wireguard(docs, wireguard, netinfo):
    # El comando open presenta la hoja del sistema. El iPhone es quien
    # decide si importa y activa la configuración, nunca el código.
    if (netinfo.discover_vpn() or {}).get('\''kind'\'') in ('\''WireGuard'\'', '\''LocalDevVPN'\''):
        return
    first = not any((docs / f).exists() for f in ('\''Loopback.conf'\'', '\''APEX-Loopback.conf'\''))
    name = save_loopback(docs, wireguard)
    print('\''Activa '\'' + Path(name).stem + '\'' en WireGuard.'\'')
    print('\''Si falta el túnel, importa desde +'\'')
    print('\''En mi iPhone o iPad → a-Shell mini'\'')
    print(name + '\'' y regresa aquí.'\'', flush=True)
    if not first:
        return
    try:
        print('\''Elige WireGuard al compartir.'\'', flush=True)
        subprocess.run(['\''open'\'', str(docs / name)], check=True, timeout=8)
    except (OSError, subprocess.SubprocessError):
        return
    # Da tiempo a iOS para presentar la hoja. La comprobación definitiva
    # es la propia de siboot. Si no hay datos, siboot guía al usuario.
    for _ in range(30):
        time.sleep(1)
        info = netinfo.discover_vpn()
        if info and info.get('\''kind'\'') in ('\''WireGuard'\'', '\''LocalDevVPN'\''):
            return


def run():
    if os.environ.get('\''TERM_PROGRAM'\'') != '\''a-Shell'\'':
        raise Stop('\''Abre a-Shell mini en el iPhone o iPad y ejecuta el comando allí.'\'')
    docs = Path.home() / '\''Documents'\''
    if not docs.is_dir():
        raise Stop('\''Abre a-Shell mini una vez y vuelve a intentarlo.'\'')
    print('\''APEX  /  iPhone + iPad'\'', flush=True)
    print('\''Usa Wi-Fi. Acepta solo tu propio emparejamiento.'\'', flush=True)
    cache = docs / '\''.apex-setup'\''
    cache.mkdir(mode=0o700, exist_ok=True)
    ipa = download_ipa(cache)
    print('\''Preparando siboot, instalador de terceros…'\'', flush=True)
    tool = helper(cache)
    old_path = sys.path[:]
    try:
        for key in list(sys.modules):
            if key == '\''siboot'\'' or key.startswith('\''siboot.'\''):
                del sys.modules[key]
        sys.path.insert(0, str(tool))
        from siboot import ashell, launcher
        from siboot.device import wireguard
        from siboot.pairing import netinfo
        version = ashell.ios_version()
        if version and version[0] < 27:
            raise Stop('\''Sin computadora se requiere iOS o iPadOS 27 o posterior.'\'')
        setup_wireguard(docs, wireguard, netinfo)
        print('\''Abriendo siboot para firmar APEX en este dispositivo.'\'', flush=True)
        print('\''Si iOS se reinicia, vuelve a pegar la misma línea.'\'')
        print('\''No compartas contraseñas ni códigos.'\'', flush=True)
        if launcher.run(['\''install'\'', str(ipa)]) not in (None, 0):
            print('\''Revisa el aviso de siboot. Puedes repetir el comando.'\'')
    finally:
        sys.path[:] = old_path


if __name__ == '\''__main__'\'':
    try:
        run()
    except (EOFError, KeyboardInterrupt):
        print('\''\nAsistente cerrado.'\'')
    except Stop as e:
        print(str(e))
    except ImportError as e:
        print('\''Actualiza a-Shell mini y vuelve a abrirlo. Falta el componente'\'', e.name or '\''de Python'\'')
    except (zipfile.BadZipFile, KeyError):
        print('\''El paquete está incompleto. Vuelve a descargarlo.'\'')
    except OSError as e:
        print('\''Comprueba el espacio libre y la conexión. Error del sistema'\'', e.errno or '\'''\'')
' > "$folder/instalar.py"; then
        python3 "$folder/instalar.py"
    else
        echo 'No se pudo guardar el instalador en a-Shell mini.'
    fi
fi

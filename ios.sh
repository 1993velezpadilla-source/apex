#!/bin/sh
# APEX Universal. Instalador de pruebas para a-Shell mini en iPhone y iPad.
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
La descarga no tiene filtro de versión. El método de emparejamiento,
la compatibilidad y los permisos pertenecen a siboot e iOS.
La firma y el emparejamiento se hacen en el dispositivo mediante siboot.
El asistente de APEX no pide ni almacena contraseñas.
https://github.com/FrizzleM/siboot/tree/ab05266b37d5551d46a9788cd7eeb5709e04f45b/ashell
"""
import json
import contextlib
import http.client
import time
import urllib.error
from urllib.parse import urlsplit
import hashlib
import os
from pathlib import Path
import plistlib
import re
import shutil
import platform
import ssl
import subprocess
import sys
import tempfile
import urllib.request
import zipfile

BUILD = '\''ab05266b37d5551d46a9788cd7eeb5709e04f45b'\''
DIGEST = '\''f97ad844127ab6dd308da7a3e2c1f8ca1e9d96fb9d55478a63b3ab32e53cdb48'\''
URL = '\''https://raw.githubusercontent.com/FrizzleM/siboot/'\'' + BUILD + '\''/ashell/bin/siboot.zip'\''
HELPER_SIZE = 1135055  # ZIP de siboot fijado por commit y SHA-256


class Stop(Exception):
    pass


class Progress:
    """Una sola fila, incluso con una terminal estrecha. Velocidad media."""
    def __init__(self, label, total, network):
        self.size = total
        self.network = network
        self.done = self.last_bytes = 0
        self.start = self.last = time.monotonic()
        self.width = max(1, min(76, shutil.get_terminal_size((36, 24)).columns - 1))
        self.prev = 0
        self.complete = False
        print(label, flush=True)
        self.draw(False)

    def add(self, count):
        self.done += count
        now = time.monotonic()
        if now-self.last >= .12 or self.done-self.last_bytes >= self.size/100:
            self.last, self.last_bytes = now, self.done
            self.draw(False)

    def draw(self, final):
        n = 100 if final else min(99, self.done * 100 // max(1, self.size))
        elapsed = max(.001, time.monotonic()-self.start)
        speed = self.done / elapsed / 1e6
        total = '\''%.1f'\'' % (self.size/1e6)
        transfer = '\'' %*.1f/%s MB'\'' % (len(total), self.done/1e6, total)
        rate = '\'''\''
        if self.network:
            rate = '\'' %5.1f MB/s'\'' % speed if speed < 999.95 else '\''  >999 MB/s'\''
            if 0 < speed < .1:
                rate = '\'' %5.1f kB/s'\'' % (1000*speed)
            if self.width < 40:
                transfer = transfer.replace('\'' MB'\'', '\''MB'\'')
                rate = '\'' %4.1fMB/s'\'' % speed if speed < 99.95 else '\'' %4.0fMB/s'\'' % speed
                if speed >= 999.95:
                    rate = '\'' >999MB/s'\''
                if 0 < speed < .1:
                    rate = '\'' %4.1fkB/s'\'' % (1000*speed)
        info = '\''%3d%%'\'' % n
        if self.width >= len(info+transfer)+8:
            info += transfer
        if self.width >= len(info+rate)+7:
            info += rate
        if self.width >= len(info)+7:
            cells = min(32, self.width-len(info)-3)
            full, part = divmod(cells*n*8//100, 8)
            fill = '\''█'\''*full + ('\'' ▏▎▍▌▋▊▉'\''[part] if part else '\'''\'')
            info = '\''['\'' + fill.ljust(cells, '\''░'\'') + '\''] '\'' + info
        print('\''\r'\'' + info.ljust(self.prev)[:self.width], end='\'''\'', flush=True)
        self.prev = len(info)
        if final:
            self.complete = True
            print('\'''\'', flush=True)
            if rate and rate not in info:
                print('\''Media · %.1f MB/s'\'' % speed, flush=True)

    def finish(self, ok):
        if ok and self.done == self.size:
            self.draw(True)
        elif not self.complete:
            print('\'''\'', flush=True)


def cached(path, expected, size, title):
    if not path.is_file() or path.stat().st_size != size:
        return False
    sha = hashlib.sha256()
    progress = Progress('\''Comprobando '\'' + title + '\'' guardado…'\'', size, False)
    valid = False
    try:
        with path.open('\''rb'\'') as handle:
            for chunk in iter(lambda: handle.read(131072), b'\'''\''):
                sha.update(chunk)
                progress.add(len(chunk))
        valid = sha.hexdigest() == expected
        return valid
    finally:
        progress.finish(valid)


def from_stream(source, target, expected, limit, title):
    """Solo se llega al 100% tras verificar y guardar el archivo completo."""
    sha = hashlib.sha256()
    tmp = None
    valid = False
    network = title != '\''IPA'\''
    label = '\''Descargando '\'' + title + '\''…'\'' if network else '\''Extrayendo y verificando IPA…'\''
    size = limit
    progress = Progress(label, size, network)
    parts = iter(lambda: source.read(65536), b'\'''\'') if hasattr(source, '\''read'\'') else source
    try:
        with tempfile.NamedTemporaryFile(dir=str(target.parent), delete=False) as out:
            tmp = out.name
            for chunk in parts:
                if chunk is None:
                    # El servidor ignoró Range. Reiniciar solo la copia provisional.
                    out.seek(0)
                    out.truncate()
                    sha = hashlib.sha256()
                    limit = size
                    progress = Progress('\''El servidor reinició la descarga.'\'', size, network)
                    continue
                limit -= len(chunk)
                if limit < 0:
                    raise Stop('\''Descarga demasiado grande. Se detuvo el proceso.'\'')
                sha.update(chunk)
                out.write(chunk)
                progress.add(len(chunk))
        if limit or sha.hexdigest() != expected:
            raise Stop('\''Archivo incompleto o diferente. No se usará.'\'')
        os.replace(tmp, target)
        valid = True
        tmp = None
    finally:
        progress.finish(valid)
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
    for attempt in range(3):
        try:
            return read_metadata(path)
        except (OSError, ValueError, http.client.HTTPException):
            if attempt < 2:
                print('\''Reconectando con GitHub por Wi-Fi o datos…'\'', flush=True)
                time.sleep(1 + attempt)
    raise Stop('\''No pude leer GitHub. Revisa el Wi-Fi o los datos de a-Shell y repite la línea.'\'')


def read_metadata(path):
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


def network_parts(urls, size, title):
    """Reabrir por la red disponible tras un corte. Conservar solo bytes contiguos."""
    last = None
    offset = 0
    full = False
    for i in range(4):
        url = urls[i % len(urls)]
        if not allowed(url):
            raise Stop('\''Dirección no permitida.'\'')
        if i:
            print('\''\nReconectando por Wi-Fi o datos móviles…'\'', flush=True)
            time.sleep(1 << (i-1))
        headers = {'\''Accept-Encoding'\'': '\''identity'\'', '\''User-Agent'\'': '\''APEX-iOS-installer'\''}
        if offset and not full:
            headers['\''Range'\''] = '\''bytes=%d-'\'' % offset
        req = urllib.request.Request(url, headers=headers)
        try:
            with client().open(req, timeout=35) as stream:
                if not allowed(stream.geturl()):
                    raise Stop('\''Dirección final desconocida.'\'')
                if stream.status == 206:
                    expected = '\''bytes %d-%d/%d'\'' % (offset, size-1, size)
                    if '\''Range'\'' not in headers or stream.headers.get('\''Content-Range'\'') != expected:
                        raise Stop('\''El servidor devolvió otra parte del archivo. Descarga cancelada.'\'')
                    print('\''Reanudando %s desde %.1f MB…'\'' % (title, offset / 1e6), flush=True)
                elif stream.status == 200:
                    if offset:
                        yield None
                        offset = 0
                else:
                    raise Stop('\''GitHub no devolvió el archivo solicitado.'\'')
                last = None
                for chunk in iter(lambda: stream.read(65536), b'\'''\''):
                    offset += len(chunk)
                    yield chunk
                if offset == size:
                    return
        except urllib.error.HTTPError as err:
            last = err.code
            err.close()
            if last == 416:
                full = True
            if last in (403, 429):
                raise Stop('\''Descarga limitada. Espera unos minutos y repite el comando.'\'')
            if last in (404, 410) and i >= len(urls)-1:
                break
        except (OSError, http.client.HTTPException):
            last = None
    if last in (404, 410) and title == '\''APEX'\'':
        raise Stop('\''GitHub ya no ofrece este IPA. Vuelve a intentarlo en unos minutos.'\'')
    raise Stop('\''Falló la descarga de '\'' + title + '\''. Revisa el Wi-Fi o los datos y repite el comando.'\'')


def fetch(urls, dest, sha, limit, title):
    with contextlib.closing(network_parts(urls, limit, title)) as parts:
        from_stream(parts, dest, sha, limit, title)


def helper(cache):
    path = cache / ('\''siboot-'\'' + DIGEST[:16] + '\''.zip'\'')
    if not cached(path, DIGEST, HELPER_SIZE, '\''siboot'\''):
        fetch((URL, URL), path, DIGEST, HELPER_SIZE, '\''siboot 2.6.1'\'')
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
    if cached(target, expected, size, '\''IPA'\''):
        print('\''IPA local verificado.'\'', flush=True)
    else:
        print('\''Conectando con GitHub…'\'', flush=True)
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
                    from_stream(src, target, expected, size, '\''IPA'\'')
            print('\''IPA verificado.'\'', flush=True)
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


def prepare_connection(docs, wireguard, netinfo, flow):
    """Elegir la preparación según el emparejamiento y la red actual.
    siboot comprueba de nuevo la conexión en su interfaz si cambia la red.
    """
    record = flow.load_record()
    links = netinfo.links()
    if links.wifi:
        print('\''Red disponible · Wi-Fi'\'', flush=True)
    elif links.mobile_only:
        print('\''Red disponible · Datos móviles'\'', flush=True)
    elif not links.known:
        print('\''siboot comprobará la conexión disponible.'\'', flush=True)
    if record is None and not flow.can_self_pair():
        print('\''Falta el emparejamiento de este equipo.'\'')
        print('\''En siboot toca Tools → Pairing → Import pairing file.'\'')
        print('\''Se crea una vez con iLoader en una computadora. No lo compartas.'\'')
        if links.mobile_only:
            print('\''Una vez importado, puedes probar Compartir Internet en este equipo.'\'', flush=True)
        return '\''import'\''
    if flow.opens_directly(record):
        if links.wifi:
            print('\''Emparejamiento directo por Wi-Fi.'\'', flush=True)
        elif links.hotspot:
            print('\''Compartir Internet activo. siboot probará la conexión directa.'\'', flush=True)
        else:
            print('\''Para usar tus datos, activa Configuración → Compartir Internet.'\'')
            print('\''Regresa a siboot. También puedes conectarte a Wi-Fi.'\'', flush=True)
        return
    if links.mobile_only:
        vpn = (netinfo.discover_vpn() or {}).get('\''kind'\'')
        if record is None:
            print('\''El primer emparejamiento en este equipo requiere Wi-Fi.'\'')
            print('\''Puedes usar la red compartida de otro teléfono.'\'', flush=True)
        elif vpn == '\''LocalDevVPN'\'':
            print('\''Si siboot ofrece Mobile Data Mode (beta), sigue sus avisos.'\'', flush=True)
        elif vpn == '\''WireGuard'\'':
            print('\''WireGuard necesita Wi-Fi para instalar. Sirve la red de otro teléfono.'\'', flush=True)
        else:
            print('\''Si ya tienes LocalDevVPN, actívalo y elige Mobile Data Mode (beta).'\'')
            print('\''Con WireGuard usa Wi-Fi o la red compartida de otro teléfono.'\'', flush=True)
        # No pedir al usuario que importe un túnel incompatible con el modo móvil.
        # La interfaz de siboot permite cambiar de red y activar el túnel allí.
        return
    setup_wireguard(docs, wireguard, netinfo)


def prepare_import(ipa):
    """En siboot 2.6.1, cargar APEX y abrir la importación antes de intentar firmar."""
    from siboot import main, state
    os.makedirs(state.home(), exist_ok=True)
    def select(running):
        request = {'\''action'\'': '\''custom_file'\'', '\''path'\'': str(ipa)}
        return main.run_there(running, request, '\''No pude cargar APEX'\'', '\'''\'')
    active = main.task_taker(main.Running.load())
    if active:
        return select(active)
    return main.open_with('\''tools/pairing'\'', select)


def system_release():
    """Preferir la versión que declara el sistema. Darwin solo da una estimación."""
    try:
        info = platform.ios_ver()
        if info.system in ('\''iOS'\'', '\''iPadOS'\'') and re.fullmatch(r'\''[0-9]+(?:[.][0-9]+){1,2}'\'', info.release):
            return info.release
    except (AttributeError, OSError, ImportError, TypeError, ValueError, RuntimeError):
        pass
    try:
        with open('\''/System/Library/CoreServices/SystemVersion.plist'\'', '\''rb'\'') as src:
            product = plistlib.load(src)
        if product.get('\''ProductName'\'') in ('\''iPhone OS'\'', '\''iPhoneOS'\'', '\''iOS'\'', '\''iPadOS'\''):
            text = product.get('\''ProductVersion'\'')
            if isinstance(text, str) and re.fullmatch(r'\''[0-9]+(?:[.][0-9]+){1,2}'\'', text):
                return text
    except (OSError, AttributeError, ValueError, TypeError, plistlib.InvalidFileException):
        pass
    return None


def run():
    if os.environ.get('\''TERM_PROGRAM'\'') != '\''a-Shell'\'':
        raise Stop('\''Abre a-Shell mini en el iPhone o iPad y ejecuta el comando allí.'\'')
    docs = Path.home() / '\''Documents'\''
    if not docs.is_dir():
        raise Stop('\''Abre a-Shell mini una vez y vuelve a intentarlo.'\'')
    print('\''APEX  /  iPhone + iPad  ·  v3'\'', flush=True)
    print('\''Descarga automática por Wi-Fi o datos móviles.'\'', flush=True)
    print('\''Acepta solo tu propio emparejamiento.'\'', flush=True)
    cache = docs / '\''.apex-setup'\''
    cache.mkdir(mode=0o700, exist_ok=True)
    release = system_release()
    if release:
        print('\''Versión del sistema · '\'' + release, flush=True)
    ipa = download_ipa(cache)
    print('\''Preparando siboot, instalador de terceros…'\'', flush=True)
    tool = helper(cache)
    old_path = sys.path[:]
    previous = os.environ.get('\''SIBOOT_IOS'\'')
    try:
        # Usar la versión real informada por iOS, sin simular otro sistema.
        if release:
            os.environ['\''SIBOOT_IOS'\''] = release
        for key in list(sys.modules):
            if key == '\''siboot'\'' or key.startswith('\''siboot.'\''):
                del sys.modules[key]
        sys.path.insert(0, str(tool))
        from siboot import ashell, launcher
        from siboot.device import wireguard
        from siboot.pairing import flow, netinfo
        if not release:
            print('\''Versión estimada por siboot · '\'' + (ashell.ios_text() or '\''desconocida'\''), flush=True)
        step = prepare_connection(docs, wireguard, netinfo, flow)
        if step == '\''import'\'':
            if ashell.updates_to_27():
                print('\''Sin computadora, revisa si hay una actualización a iOS o iPadOS 27.'\'')
            print('\''Después de importar, toca Install → Install APEX.'\'', flush=True)
            prepare_import(ipa)
            return
        print('\''Abriendo siboot para firmar APEX en este dispositivo.'\'', flush=True)
        print('\''Si iOS se reinicia, vuelve a pegar la misma línea.'\'')
        print('\''No compartas contraseñas ni códigos.'\'', flush=True)
        if launcher.run(['\''install'\'', str(ipa)]) not in (None, 0):
            print('\''Revisa el aviso de siboot. Puedes repetir el comando.'\'')
    finally:
        sys.path[:] = old_path
        if previous is not None:
            os.environ['\''SIBOOT_IOS'\''] = previous
        else:
            os.environ.pop('\''SIBOOT_IOS'\'', None)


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

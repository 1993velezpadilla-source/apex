"""Check AUv3 metadata in a locally signed, development APEX IPA, offline.

Windows: py -3 check_signed_ipa.py APEX-signed.ipa
macOS/Linux: python3 check_signed_ipa.py APEX-signed.ipa

Inspect the actual final IPA, not an unsigned export. No extraction, execution
or network access. Exit 0 means consistent request and profile metadata only.
This does not authenticate signatures, trust, expiration or device eligibility.
Apple TN3125 describes the CMS and DER-Encoded-Profile layers. TN3126 describes
the two entitlement slots. Unknown layouts are deliberately inconclusive.
"""
import plistlib
import re
import struct
import sys
import zipfile

HOST = "inter-app-audio"
APP_ID = "application-identifier"


def require(condition):
    if not condition:
        raise ValueError("Unsupported metadata")


def fields(data):
    # Read only the definite-length, single-tag ASN.1 subset used here.
    pos = 0
    while pos < len(data):
        tag, size = data[pos], data[pos+1]
        pos += 2
        require(tag and tag & 31 != 31)
        if size >= 128:
            width = size - 128
            require(1 <= width <= 4 and pos + width <= len(data) and data[pos])
            size = int.from_bytes(data[pos:pos+width], "big")
            require(size >= 128)
            pos += width
        require(pos + size <= len(data))
        yield tag, data[pos:pos+size]
        pos += size


def value(field, tag):
    require(field[0] == tag)
    return field[1]


def single(data, tag):
    item, = fields(data)
    return value(item, tag)


def cms_payload(data):
    # RFC 5652 ContentInfo -> SignedData -> EncapsulatedContentInfo. Never
    # search for XML or strings in the archive, certificates or CMS attributes.
    oid, signed = fields(single(data, 0x30))
    require(value(oid, 6) == bytes.fromhex("2a864886f70d010702"))
    parts = fields(single(value(signed, 0xa0), 0x30))
    value(next(parts), 2)
    value(next(parts), 0x31)
    kind, content = fields(value(next(parts), 0x30))
    require(value(kind, 6) == bytes.fromhex("2a864886f70d010701"))
    tail = [tag for tag, _ in parts]
    require(tail and tail[-1] == 0x31 and tail[:-1] in ([], [0xa0], [0xa1], [0xa0, 0xa1]))
    return single(value(content, 0xa0), 4)


def dictionary(data):
    entries = {}
    for item in fields(data):
        key, entry = fields(value(item, 0x30))
        key = value(key, 12).decode("utf-8")
        require(key not in entries)
        entries[key] = entry
    return entries


def der_claims(data):
    version, pairs = fields(data)
    require(value(version, 2) == b"\x01")
    entries = dictionary(value(pairs, 0xb0))
    claims = {}
    if HOST in entries:
        flag = value(entries[HOST], 1)
        require(flag in (b"\x00", b"\xff"))
        claims[HOST] = flag == b"\xff"
    if APP_ID in entries:
        claims[APP_ID] = value(entries[APP_ID], 12).decode("utf-8")
    return claims


def signature(data):
    # APEX ships a single thin arm64 executable. Limit all offsets to that file.
    magic, cpu, _, kind, count, size = struct.unpack_from("<6I", data)
    require((magic, cpu, kind) == (0xfeedfacf, 0x0100000c, 2))
    pos, end = 32, 32 + size
    require(end <= len(data) and count <= 4096)
    locations = []
    platforms = []
    for _ in range(count):
        cmd, length = struct.unpack_from("<II", data, pos)
        require(length >= 8 and pos + length <= end)
        if cmd == 0x32:  # LC_BUILD_VERSION
            require(length >= 24)
            platforms.append(struct.unpack_from("<I", data, pos+8)[0])
        if cmd == 0x1d:  # LC_CODE_SIGNATURE
            require(length == 16)
            locations.append(struct.unpack_from("<II", data, pos+8))
        pos += length
    require(pos == end and platforms == [2])
    if not locations:
        return {}, {}, False
    (offset, length), = locations
    require(end <= offset and offset + length <= len(data) and length <= 8 << 20)
    buf = data[offset:offset+length]
    magic, total, n = struct.unpack_from(">3I", buf)
    require(magic == 0xfade0cc0 and 12 + 8*n <= total <= length and n <= 128)
    slots, spans = {}, []
    for i in range(n):
        key, start = struct.unpack_from(">II", buf, 12 + i*8)
        tag, size = struct.unpack_from(">II", buf, start)
        require(key not in slots and start >= 12 + 8*n and 8 <= size <= total - start)
        require(all(start >= b or start+size <= a for a, b in spans))
        spans.append((start, start + size))
        slots[key] = tag, buf[start+8:start+size]
    directory = value(slots[0], 0xfade0c02)
    flags, = struct.unpack_from(">I", directory, 4)
    cms = value(slots[65536], 0xfade0b01) if 65536 in slots else b""
    xml = plistlib.loads(value(slots[5], 0xfade7171)) if 5 in slots else {}
    der = der_claims(single(value(slots[7], 0xfade7172), 0x70)) if 7 in slots else {}
    return xml, der, cms.startswith(b"\x30") and not (flags & 2)


def profile(data):
    plist = plistlib.loads(cms_payload(data))
    if "DER-Encoded-Profile" not in plist:
        return plist["Entitlements"], None
    binary = dictionary(single(cms_payload(plist["DER-Encoded-Profile"]), 0x31))
    return plist["Entitlements"], der_claims(value(binary["Entitlements"], 0x70))


def inspect(ipa):
    with zipfile.ZipFile(ipa) as z:
        names = z.namelist()
        require(len(names) == len(set(names)))
        info_path, = (n for n in names if re.fullmatch(r"Payload/[^/]+\.app/Info\.plist", n))
        base = info_path[:-len("Info.plist")]

        def read(name, limit):
            item = z.getinfo(base + name)
            require(0 < item.file_size <= limit and not item.flag_bits & 1)
            return z.read(item)

        info = plistlib.loads(read("Info.plist", 1 << 20))
        bundle = info["CFBundleIdentifier"]
        require(info["CFBundleExecutable"] == "APEX" and info["DTPlatformName"] == "iphoneos"
                and re.fullmatch(r"[A-Za-z0-9.-]+", bundle))
        valid = True
        ids = []
        for title, part in (("APEX", "APEX"), ("Perfil", "embedded.mobileprovision")):
            if base + part not in names:
                print(title, "ausente")
                valid = False
                continue
            try:
                if part == "APEX":
                    xml, der, signed = signature(read(part, 128 << 20))
                    if not signed:
                        print("APEX sin firma final de desarrollo")
                        valid = False
                else:
                    xml, der = profile(read(part, 8 << 20))
                for fmt, claims in (("plist", xml), ("DER", der)):
                    if claims is None:
                        print(title, fmt, "ausente, no se pudo comprobar")
                        valid = False
                        continue
                    active = claims.get(HOST) is True
                    print(title, fmt, HOST, "activo" if active else "ausente o inactivo")
                    valid &= active
                if der is None or (part == "APEX" and not signed):
                    continue
                if not isinstance(xml.get(APP_ID), str) or xml[APP_ID] != der.get(APP_ID):
                    print(title, "sin identificador coincidente en plist y DER")
                    valid = False
                else:
                    ids.append(xml[APP_ID])
            except Exception:
                # Malformed documents can contain private values in exception messages.
                print(title, "con metadatos incompletos, incompatibles o ilegibles")
                valid = False
        if len(ids) == 2:
            app, allowed = ids
            prefix, _, suffix = app.partition(".")
            matches = (app == allowed or (allowed.endswith(".*") and app.startswith(allowed[:-1])))
            if not (matches and prefix and suffix == bundle and "*" not in app):
                print("El identificador de la app no coincide con la firma o el perfil")
                valid = False
        return valid and len(ids) == 2


def main(args):
    print("Solo metadatos AUv3. La firma y la instalacion deben validarse con Apple.")
    if len(args) != 1:
        print("Uso: python check_signed_ipa.py APEX-firmada.ipa")
        return 2
    try:
        if inspect(args[0]):
            print("Coinciden el permiso y los identificadores de APEX y del perfil.")
            return 0
    except Exception:
        print("No se pudo leer una IPA de APEX para iPhone o iPad.")
    print("No confirmado. Comprueba la IPA final y el perfil de desarrollo.")
    return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

"""Synthetic metadata only. No certificates, real profiles, or valid signatures."""
from contextlib import redirect_stdout
import io
import plistlib
import struct
import unittest
import zipfile

from check_signed_ipa import APP_ID, HOST, main

BUNDLE = "com.xziel.apex.local"
APP = "TestTeam." + BUNDLE
ROOT = "Payload/APEX.app/"


def tlv(tag, payload):
    n = len(payload)
    width = (n.bit_length()+7) // 8 if n >= 128 else 0
    return bytes([tag, 128+width if width else n]) + (n.to_bytes(width, "big") if width else b"") + payload


def pair(key, value):
    return tlv(0x30, tlv(12, key.encode()) + value)


def entitlement_der(flag=True, app=APP):
    pairs = pair(APP_ID, tlv(12, app.encode()))
    if flag is not None:
        pairs += pair(HOST, tlv(1, b"\xff" if flag else b"\0"))
    return tlv(0x70, tlv(2, b"\1") + tlv(0xb0, pairs))


def envelope(data):
    content = tlv(6, bytes.fromhex("2a864886f70d010701")) + tlv(0xa0, tlv(4, data))
    signed = tlv(2, b"\1") + tlv(0x31, b"") + tlv(0x30, content) + tlv(0x31, b"")
    return tlv(0x30, tlv(6, bytes.fromhex("2a864886f70d010702")) + tlv(0xa0, tlv(0x30, signed)))


def profile(app=APP, xml=True, der=True, legacy=False):
    document = {"Name": "SensitiveFixture", "Entitlements": {APP_ID: app, HOST: xml}}
    if not legacy:
        document["DER-Encoded-Profile"] = envelope(tlv(0x31, pair("Entitlements", entitlement_der(der, app))))
    return envelope(plistlib.dumps(document))


def executable(xml=True, der=True, adhoc=False, platform=2, der_app=APP):
    chunks = [(0, 0xfade0c02, struct.pack(">II", 0x20400, 2 if adhoc else 0)),
              (5, 0xfade7171, plistlib.dumps({APP_ID: APP, HOST: xml})),
              (7, 0xfade7172, entitlement_der(der, der_app)),
              (65536, 0xfade0b01, b"\x30\0")]
    index = blob = b""
    for key, kind, payload in chunks:
        index += struct.pack(">II", key, 12 + 8*len(chunks) + len(blob))
        blob += struct.pack(">II", kind, 8+len(payload)) + payload
    sig = struct.pack(">III", 0xfade0cc0, 12+len(index)+len(blob), len(chunks)) + index + blob
    return (struct.pack("<8I", 0xfeedfacf, 0x0100000c, 0, 2, 2, 40, 0, 0)
            + struct.pack("<6I", 0x32, 24, platform, 0, 0, 0)
            + struct.pack("<4I", 0x1d, 16, 72, len(sig)) + sig)


def ipa(app=executable(), provision=profile(), bundle=BUNDLE):
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as archive:
        info = dict(CFBundleIdentifier=bundle, CFBundleExecutable="APEX", DTPlatformName="iphoneos")
        archive.writestr(ROOT + "Info.plist", plistlib.dumps(info, fmt=plistlib.FMT_BINARY))
        archive.writestr(ROOT + "APEX", app)
        if provision:
            archive.writestr(ROOT + "embedded.mobileprovision", provision)
        # This unrelated data must never count towards the host permission.
        archive.writestr(ROOT + "Unrelated.entitlements", plistlib.dumps({HOST: True}))
    return buf


class CheckSignedIPA(unittest.TestCase):
    def check(self, archive, code=1):
        out = io.StringIO()
        with redirect_stdout(out):
            result = main([archive])
        text = out.getvalue()
        for private in ("SensitiveFixture", "TestTeam", BUNDLE):
            self.assertNotIn(private, text)
        self.assertEqual(result, code, text)
        return text

    def test_matching(self):
        for pattern in (APP, "TestTeam.*", "TestTeam.com.xziel.*"):
            text = self.check(ipa(provision=profile(app=pattern)), 0)
            self.assertIn("Solo metadatos", text)

    def test_permission_diagnosis(self):
        for scope, field, archive in (
            ("APEX", "plist", ipa(app=executable(xml="true"))),
            ("APEX", "DER", ipa(app=executable(der=False))),
            ("Perfil", "plist", ipa(provision=profile(xml=1))),
            ("Perfil", "DER", ipa(provision=profile(der=None))),
        ):
            self.assertIn(f"{scope} {field} {HOST} ausente", self.check(archive))

    def test_not_final(self):
        self.assertIn("Perfil ausente", self.check(ipa(provision=None)))
        self.assertIn("sin firma final", self.check(ipa(app=executable(adhoc=True))))
        self.assertIn("Perfil DER ausente", self.check(ipa(provision=profile(legacy=True))))

    def test_identifiers(self):
        for bad in ("Other.*", "TestTeam.com.xziel.ap*", "*", "TestTeam.another"):
            self.check(ipa(provision=profile(app=bad)))
        self.check(ipa(app=executable(der_app="Other.app")))
        self.check(ipa(bundle="com.example.another"))

    def test_malformed(self):
        for damaged in (b"SensitiveFixture", executable()[:-1], executable(platform=7)):
            self.check(ipa(app=damaged))
        for damaged in (profile()[:-1], b"bad" + profile(), plistlib.dumps({HOST: True})):
            self.check(ipa(provision=damaged))
        self.check(io.BytesIO(b"SensitiveFixture"))


if __name__ == "__main__":
    unittest.main()

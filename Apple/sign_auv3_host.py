"""Preserve JUCE's AUv3 request in CI and check a locally provisioned iOS app.

On macOS, after local signing and extracting the resulting IPA, run
    python3 Apple/sign_auv3_host.py verify Payload/APEX.app
This checks the AUv3 capability. Device eligibility still depends on iOS.
"""
import argparse
from pathlib import Path
import plistlib
import subprocess
from xml.parsers.expat import ExpatError


HOST_KEY = "inter-app-audio"


def require_host(claims, source):
    if not isinstance(claims, dict) or claims.get(HOST_KEY) is not True:
        raise SystemExit(f"{source} must contain inter-app-audio as a true Boolean")


def check_request(path):
    claims = plistlib.loads(path.read_bytes())
    require_host(claims, "JUCE host request")
    if set(claims) != {HOST_KEY}:
        raise SystemExit("Unexpected additional entitlements in the unprovisioned request")


def run(action, *command):
    # Tool output can include identities, device IDs and profile contents.
    result = subprocess.run(command, capture_output=True)
    if result.returncode:
        raise SystemExit(f"{action} failed (exit {result.returncode})")
    return result.stdout


def verify_signature(app, *, provisioned):
    requirement = ("-R", "=anchor apple generic") if provisioned else ()
    run("Signature verification", "codesign", "--verify", "--deep", "--strict", *requirement, app)
    claims = plistlib.loads(run("Reading signed entitlements", "codesign", "--display",
                                "--entitlements", "-", "--xml", app))
    require_host(claims, "APEX signature")
    return claims


def prepare(app, request):
    check_request(request)
    if (app / "embedded.mobileprovision").exists():
        raise SystemExit("Refusing to replace a provisioned app signature")
    sign = ("codesign", "--force", "--sign", "-", "--timestamp=none")
    # Sign inside out. Using --deep to sign would propagate the host's
    # entitlements to Python and its extension frameworks.
    frameworks = app / "Frameworks"
    for item in sorted(frameworks.iterdir()):
        if item.suffix in (".framework", ".dylib"):
            run("Framework signing", *sign, item)
    run("APEX signing", *sign, "--generate-entitlement-der", "--entitlements", request, app)
    verify_signature(app, provisioned=False)
    print("PASS ad hoc AUv3 host request. Physical devices require local signing and provisioning.")


def verify_provisioned(app):
    profile = app / "embedded.mobileprovision"
    if not profile.is_file():
        raise SystemExit("Expected the final locally signed app with an embedded provisioning profile")
    claims = verify_signature(app, provisioned=True)
    payload = plistlib.loads(run("Profile decoding", "security", "cms", "-D", "-i", profile))
    allowed = payload.get("Entitlements")
    require_host(allowed, "Provisioning profile")
    app_id = claims.get("application-identifier", "")
    pattern = allowed.get("application-identifier", "")
    if not app_id or not (pattern == app_id or (pattern.endswith("*") and app_id.startswith(pattern[:-1]))):
        raise SystemExit("The profile does not match the signed application identifier")
    print("PASS inter-app-audio enabled in the final app signature and its provisioning profile")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("request").add_argument("entitlements", type=Path)
    prepare_command = commands.add_parser("prepare")
    prepare_command.add_argument("app", type=Path)
    prepare_command.add_argument("entitlements", type=Path)
    commands.add_parser("verify").add_argument("app", type=Path)
    args = parser.parse_args()
    if args.command == "request":
        check_request(args.entitlements)
    elif args.command == "prepare":
        prepare(args.app, args.entitlements)
    else:
        verify_provisioned(args.app)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, ExpatError):
        raise SystemExit("Cannot read AUv3 signing data. Check the property lists and signing tools.") from None

import sys, zipfile, plistlib
with zipfile.ZipFile(sys.argv[1]) as archive:
    if archive.testzip() is not None:
        raise ValueError("ZIP dañado")
    base = "Payload/SideStore.app/"
    info = plistlib.loads(archive.read(base + "Info.plist"))
    if not {1,2}.issubset(info["UIDeviceFamily"]):
        raise ValueError("Se requiere iPhone y iPad")
    if info["CFBundleDisplayName"] != "Lanzadera":
        raise ValueError("Nombre incorrecto")
    for name in [info["CFBundleExecutable"],"SideBackup.ipa"]:
        if archive.getinfo(base + name).file_size < 1:
            raise ValueError(name)
    print(info["CFBundleIdentifier"],info["MinimumOSVersion"],info["UIDeviceFamily"])

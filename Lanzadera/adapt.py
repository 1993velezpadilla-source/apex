"""Lanzadera, adaptación de SideStore 0a83c781678775e7fb3732d9ce47ee7621890b2a, 26 diciembre 2026. AGPL-3.0."""
from pathlib import Path
import plistlib
def edit(path, old, new):
    p = Path(path)
    src = p.read_text()
    if src.count(old) != 1:
        raise ValueError(f"Unexpected SideStore revision in {path}: {old}")
    p.write_text(src.replace(old,new))
tab = "AltStore/TabBarController.swift"
apps = "AltStore/My Apps/MyAppsViewController.swift"
anchor = "        self.configureSidebarIfNeeded()\n    }\n    \n    override func viewWillAppear"
edit(tab,anchor,anchor.replace("self.configureSidebarIfNeeded()", "self.configureSidebarIfNeeded()\n        #if os(iOS)\n        self.select(.myApps)\n        #endif"))
edit(apps,"super.viewDidLoad()",'''super.viewDidLoad()
        #if os(iOS)
        let pick = UIBarButtonItem(title: "Install IPA", style: .plain, target: self, action: #selector(sideloadApp(_:)))
        pick.accessibilityHint = "Elegir un IPA desde Archivos"
        navigationItem.leftBarButtonItem = pick
        #endif''')
edit(apps,"        InstallAppDialog.presentSourceSelection(",r'''        #if os(iOS)
        let cellular = CellularRefreshManager.shared
        if cellular.isEnabled {
            presentDocumentPicker()
            return
        }
        let note = "Necesitas emparejamiento y LocalDevVPN. Configura los atajos \(cellular.turnOffDataShortcutName) y \(cellular.turnOnDataShortcutName). La conexión puede interrumpirse temporalmente. Si falla, vuelve a activar los datos manualmente."
        let alert = UIAlertController(title: "Modo celular experimental", message: note, preferredStyle: .alert)
        alert.addAction(UIAlertAction(title: "Cancelar", style: .cancel))
        alert.addAction(UIAlertAction(title: "Activar y abrir Archivos", style: .default) { [weak self] _ in
            CellularRefreshManager.shared.setEnabled(true)
            self?.presentDocumentPicker()
        })
        present(alert, animated: true)
        #else
        InstallAppDialog.presentSourceSelection(''')
edit(apps,"        )\n    }\n    \n    #if !os(tvOS)\n    private func presentDocumentPicker()",
     "        )\n        #endif\n    }\n    \n    #if !os(tvOS)\n    private func presentDocumentPicker()")
edit(apps,'forOpeningContentTypes: supportedTypes, asCopy: true','forOpeningContentTypes: supportedTypes.isEmpty ? [.data] : supportedTypes, asCopy: true')
edit(apps,'        InstallAppDialog.present(ipaURL: fileURL, from: self) { [weak self] in\n            self?.sideloadApp(at: fileURL) { (result) in',r'''        guard fileURL.pathExtension.lowercased() == "ipa",
              let count = try? fileURL.resourceValues(forKeys: [.fileSizeKey]).fileSize, count > 0 else {
            let alert = UIAlertController(title: "IPA no disponible", message: "Elige un archivo .ipa descargado y con contenido.", preferredStyle: .alert)
            alert.addAction(UIAlertAction(title: "Cerrar", style: .cancel))
            present(alert, animated: true)
            return
        }
        InstallAppDialog.present(ipaURL: fileURL, from: self) { [weak self] in
            self?.sideloadApp(at: fileURL) { (result) in''')
p = Path("AltStore/Info.plist")
d = plistlib.loads(p.read_bytes())
d["CFBundleDisplayName"] = "Lanzadera"
p.write_bytes(plistlib.dumps(d,sort_keys=False))


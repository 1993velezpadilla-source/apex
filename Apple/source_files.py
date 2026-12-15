"""List the canonical DAW translation units shared by both Apple targets."""
from pathlib import Path
import sys
import xml.etree.ElementTree as ET

project = Path(sys.argv[1])
excluded = {
    # Windows SEH/ASIO implementation and an empty Windows IDE placeholder.
    "Source/DeviceCore/SafeAsioDeviceTypeCore.cpp",
    "Builds/VisualStudio2026/ArrangementEditor/AutomationImplementations.cpp",
}
for node in ET.parse(project).iter("FILE"):
    name = node.attrib["file"]
    if node.get("compile") == "1" and name not in excluded:
        path = project.parent / name
        if not path.is_file():
            raise FileNotFoundError(path)
        print(path.resolve())

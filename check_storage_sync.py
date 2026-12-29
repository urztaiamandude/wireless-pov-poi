#!/usr/bin/env python3
"""Fail when a storage-mutating HTTP route is not covered by paired sync."""

from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parent
SKETCH = ROOT / "firmware" / "esp32_firmware" / "esp32_firmware.ino"

# Each mutating route and a hook that must appear in the sketch.
REQUIRED = {
    'server.on("/api/image"': "storageAfterLocalChange(kStoreKindImage",
    'server.on("/api/sd/delete"': "storageAfterLocalChange(kStoreKindImage",
    'server.on("/api/sd/rename"': "storageRenameLocal",
    'server.on("/api/sd/pattern/save"': "storageAfterLocalChange(kStoreKindPattern",
    'server.on("/api/sequence"': "storageAfterLocalChange(kStoreKindSequence",
    'server.on("/api/banks/create"': "storageAfterLocalChange(kStoreKindBanks",
    'server.on("/api/banks/save"': "storageAfterLocalChange(kStoreKindBanks",
    'server.on("/api/banks/delete"': "storageAfterLocalChange(kStoreKindBanks",
    'server.on("/api/sd/starters"': "storageScanCard",
}


def main() -> int:
    text = SKETCH.read_text(encoding="utf-8")
    missing = []
    for route, hook in REQUIRED.items():
        if route not in text:
            missing.append(f"missing route {route}")
        if hook not in text:
            missing.append(f"{route} is not covered by {hook}")
    if "syncAcceptStorageContent" not in (
        ROOT / "firmware" / "esp32_firmware" / "src" / "sync_logic.h"
    ).read_text(encoding="utf-8"):
        missing.append("storage content is not accepted independently of mirror mode")
    if missing:
        print("storage sync coverage failed:")
        for line in missing:
            print(" ", line)
        return 1
    print("storage sync coverage ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())

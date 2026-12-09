#!/usr/bin/env python3
"""Check that every license named by a packaged Qt Base SPDX file has text."""

import json
import re
import sys
from pathlib import Path


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: check_qt_notice_sbom.py QT_NOTICE_DIRECTORY", file=sys.stderr)
        return 2
    directory = Path(sys.argv[1])
    with (directory / "qtbase-6.8.3.spdx.json").open(encoding="utf-8") as stream:
        sbom = json.load(stream)
    if sbom.get("name") != "qtbase-6.8.3":
        raise ValueError("Packaged Qt Base SBOM has the wrong name")

    expressions = []
    for package in sbom.get("packages", []):
        expressions.extend((package.get("licenseDeclared"), package.get("licenseConcluded")))
        expressions.extend(package.get("licenseInfoFromFiles") or [])
    for file in sbom.get("files", []):
        expressions.append(file.get("licenseConcluded"))
        expressions.extend(file.get("licenseInfoInFiles") or [])
    expressions = [value for value in expressions if isinstance(value, str)]
    identifiers = set()
    for expression in expressions:
        identifiers.update(re.findall(r"[A-Za-z0-9][A-Za-z0-9.-]*", expression))
    identifiers.difference_update({"AND", "OR", "WITH", "NONE", "NOASSERTION"})
    identifiers.update(info["licenseId"] for info in sbom.get("hasExtractedLicensingInfos", []))
    if len(identifiers) != 31:
        raise ValueError(f"Qt Base 6.8.3 SBOM license inventory changed: {len(identifiers)} identifiers")
    missing = sorted(identifier for identifier in identifiers
                     if not (directory / "LICENSES" / f"{identifier}.txt").is_file())
    if missing:
        raise ValueError("Qt license texts missing for SBOM identifiers: " + ", ".join(missing))
    print(f"Qt Base SBOM license texts verified: {len(identifiers)} identifiers")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

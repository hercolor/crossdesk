#!/usr/bin/env python3
"""Fails when a built binary lacks the update key or download server.

Installed clients can only update themselves with both values; a release
without them would need every user to reinstall by hand. The expected values
are the defaults in apps/desktop/xmake/options.lua unless overridden by the
CROSSDESK_UPDATE_PUBLIC_KEY / CROSSDESK_DOWNLOAD_URL environment variables.
"""
import os
from pathlib import Path
import re
import sys

OPTIONS = Path(__file__).resolve().parents[2] / "apps" / "desktop" / "xmake" / "options.lua"


def default(name):
    match = re.search(rf'option\("{name}"\).*?set_default\("([^"]*)"\)',
                      OPTIONS.read_text(encoding="utf-8"), re.S)
    return match[1] if match else ""


def main(paths):
    expected = {
        "update public key": os.environ.get("CROSSDESK_UPDATE_PUBLIC_KEY") or default("CROSSDESK_UPDATE_PUBLIC_KEY"),
        "download URL": os.environ.get("CROSSDESK_DOWNLOAD_URL") or default("CROSSDESK_DOWNLOAD_URL"),
    }
    failed = False
    for label, value in expected.items():
        if not value:
            print(f"::error::No {label} is configured")
            failed = True
    for path in map(Path, paths):
        data = path.read_bytes()
        for label, value in expected.items():
            if value and value.encode() not in data:
                print(f"::error::{path} was built without the {label} {value}")
                failed = True
        if not failed:
            print(f"{path}: update settings present")
    return 1 if failed else 0


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit("usage: check_update_settings.py BINARY...")
    sys.exit(main(sys.argv[1:]))

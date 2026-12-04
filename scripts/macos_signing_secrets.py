#!/usr/bin/env python3
"""Stores the macOS Developer ID signing material as GitHub Actions secrets.

Reads ~/.config/ttremote/apple (developer-id-{application,installer}.p12,
p12-password, and notary with the Apple ID and app-specific password on two
lines). With --remove, deletes the secrets so CI builds unsigned packages.

    scripts/macos_signing_secrets.py            # enable signing in CI
    scripts/macos_signing_secrets.py --remove   # disable it again
"""
import argparse
import base64
from pathlib import Path
import subprocess

TEAM_ID = "4DT8DL2RDT"
NAMES = ("MACOS_APP_CERTIFICATE_P12_BASE64", "MACOS_INSTALLER_CERTIFICATE_P12_BASE64",
         "MACOS_P12_PASSWORD", "APPLE_ID", "APPLE_APP_SPECIFIC_PASSWORD", "APPLE_TEAM_ID")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--repo", default="hercolor/crossdesk")
    parser.add_argument("--dir", type=Path, default=Path.home() / ".config" / "ttremote" / "apple")
    parser.add_argument("--remove", action="store_true")
    args = parser.parse_args()
    if args.remove:
        for name in NAMES:
            subprocess.run(["gh", "secret", "delete", name, "--repo", args.repo], check=False)
        return
    apple_id, password = args.dir.joinpath("notary").read_text().split()[:2]
    values = {
        "MACOS_APP_CERTIFICATE_P12_BASE64": base64.b64encode(args.dir.joinpath("developer-id-application.p12").read_bytes()).decode(),
        "MACOS_INSTALLER_CERTIFICATE_P12_BASE64": base64.b64encode(args.dir.joinpath("developer-id-installer.p12").read_bytes()).decode(),
        "MACOS_P12_PASSWORD": args.dir.joinpath("p12-password").read_text().strip(),
        "APPLE_ID": apple_id,
        "APPLE_APP_SPECIFIC_PASSWORD": password,
        "APPLE_TEAM_ID": TEAM_ID,
    }
    for name in NAMES:
        subprocess.run(["gh", "secret", "set", name, "--repo", args.repo], input=values[name], text=True, check=True)
        print(f"set {name}")


if __name__ == "__main__":
    main()

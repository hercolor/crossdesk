#!/usr/bin/env bash
# Staples Apple's notarization ticket to signed TT远程 packages on a Mac.
#
# CI uploads the signed package even when Apple's notarization queue is slower
# than the job allows. Once Apple accepts the submission, its ticket can be
# stapled anywhere without credentials:
#
#   apps/desktop/scripts/macos/staple_pkgs.sh ttremote-macos-*.pkg
#
# Retries every 5 minutes (STAPLE_INTERVAL seconds) for up to STAPLE_TIMEOUT
# seconds (default 6 hours) while Apple is still processing a package.
set -euo pipefail

if [[ $# -eq 0 ]]; then
    echo "Usage: $0 <signed.pkg>..." >&2
    exit 2
fi
if [[ -z "${DEVELOPER_DIR:-}" && -d /Applications/Xcode.app ]]; then
    export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer
fi
interval="${STAPLE_INTERVAL:-300}"
deadline=$(( $(date +%s) + ${STAPLE_TIMEOUT:-21600} ))

for package in "$@"; do
    pkgutil --check-signature "$package" | grep -q "Developer ID Installer" || {
        echo "$package is not signed with a Developer ID Installer certificate" >&2
        exit 1
    }
    until xcrun stapler staple -q "$package" 2>/dev/null; do
        if (( $(date +%s) >= deadline )); then
            echo "Timed out waiting for Apple to notarize $package" >&2
            exit 1
        fi
        echo "$(date +%H:%M) $package: no notarization ticket yet; retrying in ${interval}s"
        sleep "$interval"
    done
    xcrun stapler validate -q "$package"
    spctl --assess --type install --verbose=2 "$package"
    echo "Stapled: $package"
done

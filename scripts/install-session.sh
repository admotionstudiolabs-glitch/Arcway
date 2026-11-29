#!/bin/sh
set -eu
root=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
if [ "$(uname -s)" != Linux ] || [ "$(uname -m)" != x86_64 ] ||
    [ "$(id -u)" -ne 0 ]; then
    echo "Run with sudo on an x86-64 Debian 13 installation." >&2
    exit 2
fi
. /etc/os-release
if [ "${ID:-}" != debian ] || [ "${VERSION_CODENAME:-}" != trixie ]; then
    echo "This installer targets Debian 13 (trixie)." >&2
    exit 2
fi
cd "$root"
apt-get update
# Package names come from the checked-in package list and contain no spaces.
# shellcheck disable=SC2046
apt-get install --no-install-recommends g++ make pkg-config libsdl2-dev libx11-dev libxtst-dev libwebkit2gtk-4.1-dev python3-pil \
    $(cat image/config/package-lists/arcway-desktop.list.chroot)
make -B test
"$root/scripts/stage-session.sh" /
printf '%s\n' "Select Arcway from the login screen's desktop session menu."

#!/bin/sh
set -eu
root=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
if [ "$(uname -s)" != Linux ] || [ "$(uname -m)" != x86_64 ]; then
    echo "Build the boot image on an x86-64 Linux host or VM running Debian 13." >&2
    exit 2
fi
if [ "$(id -u)" -ne 0 ]; then
    echo "Run this script with sudo. live-build needs chroot and mount access." >&2
    exit 2
fi
for command in lb debootstrap wget rsync xorriso mksquashfs make pkg-config; do
    if ! command -v "$command" >/dev/null; then
        echo "Missing $command. Install the Debian build dependencies in README.md." >&2
        exit 2
    fi
done

cd "$root"
# Build the Linux binary afresh in case this checkout was also used on a Mac.
make -B test
work=$(mktemp -d "$root/build/live.XXXXXX")
echo "Live image working directory is $work"
cd "$work"
lb config \
    --ignore-system-defaults \
    --mode debian \
    --distribution trixie \
    --architectures amd64 \
    --binary-image iso-hybrid \
    --bootloaders syslinux,grub-efi \
    --archive-areas "main non-free-firmware" \
    --apt-recommends false \
    --firmware-chroot false \
    --debian-installer live \
    --debian-installer-gui true \
    --bootappend-live "boot=live components hostname=arcway username=live" \
    --iso-volume "Arcway 13 amd64" \
    --image-name arcway
cp -a "$root/image/config/." config/
"$root/scripts/stage-session.sh" "$work/config/includes.chroot"
# Live-build can leave mounts behind if the build is interrupted.
trap 'lb clean --all >/dev/null 2>&1 || true' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
lb build

image=arcway-amd64.hybrid.iso
test -s "$image"
catalog=$(LC_ALL=C xorriso -indev "$image" -report_el_torito plain 2>&1)
printf '%s\n' "$catalog"
printf '%s\n' "$catalog" | awk '
    /^El Torito boot img/ && /BIOS/ { bios = 1 }
    /^El Torito boot img/ && /UEFI/ { uefi = 1 }
    END { if (!bios || !uefi) exit 1 }'
mv "$image" "$root/build/arcway-amd64.iso"
cd "$root/build"
sha256sum arcway-amd64.iso > arcway-amd64.iso.sha256
cd "$work"
printf '%s\n' "ISO and SHA-256 checksum are in $root/build/"

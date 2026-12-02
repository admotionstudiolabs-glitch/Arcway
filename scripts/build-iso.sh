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
source_id() {
    find Makefile assets image scripts src tests -type f ! -path '*/__pycache__/*' -print0 |
        LC_ALL=C sort -z | xargs -0 sha256sum | sha256sum | cut -d ' ' -f 1
}
revision=$(source_id)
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
    --uefi-secure-boot enable \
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
test "$revision" = "$(cd "$root" && source_id)" || {
    echo "Build inputs changed while the ISO was being built." >&2
    exit 1
}
releases=$root/build/releases
mkdir -p "$releases"
build_id=${work##*.}
output=$releases/$revision-$build_id
mkdir "$work/release"
mv "$image" "$work/release/arcway-amd64.iso"
(
    cd "$work/release"
    sha256sum arcway-amd64.iso > arcway-amd64.iso.sha256
    sha256sum -c arcway-amd64.iso.sha256
    printf '%s\n' "$revision" > arcway-amd64.source-sha256
)
mv -T "$work/release" "$output"
printf '%s\n' "Verified ISO and checksum: $output/"

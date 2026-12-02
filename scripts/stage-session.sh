#!/bin/sh
set -eu
root=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
target=${1:?Pass an absolute staging directory or / for Debian session installation}
case "$target" in
    /*) ;;
    *) echo "Staging directory must be absolute." >&2; exit 2 ;;
esac
base=${target%/}
source=$root/image/config/includes.chroot
for command in arcway-home arcway-session arcway-openarena; do
    install -D -m 0755 "$source/usr/local/bin/$command" "$base/usr/local/bin/$command"
done
install -D -m 0755 "$root/build/arcway" "$base/usr/local/bin/arcway"
install -D -m 0755 "$root/build/arcway-browser" "$base/usr/local/bin/arcway-browser"
install -D -m 0644 "$source/usr/share/xsessions/arcway.desktop" "$base/usr/share/xsessions/arcway.desktop"
install -D -m 0644 "$source/usr/share/arcway/xbindkeysrc" "$base/usr/share/arcway/xbindkeysrc"
install -D -m 0644 "$source/usr/share/arcway/openarena-pad.cfg" "$base/usr/share/arcway/openarena-pad.cfg"
install -D -m 0755 "$source/usr/libexec/arcway-install-game" "$base/usr/libexec/arcway-install-game"
install -D -m 0644 "$source/usr/share/polkit-1/actions/org.arcway.install-game.policy" \
    "$base/usr/share/polkit-1/actions/org.arcway.install-game.policy"
install -d "$base/usr/share/arcway/assets"
install -m 0644 "$root"/build/assets/*.bmp "$root"/build/assets/*.txt "$base/usr/share/arcway/assets/"
install -D -m 0644 /usr/share/doc/fonts-dejavu-core/copyright "$base/usr/share/arcway/DejaVu-copyright"

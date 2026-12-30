#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Build the app and install it for the current user, or remove it. Without an option nothing is written outside of the home folder.
# The part that changes the packages of Arch runs as root, so it is installed apart, where only root may write. Only that uses sudo.
# usage: install.sh [--remove | --engine | --remove-engine]
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); build=$here/build
prefix=$HOME/.local; data=${XDG_DATA_HOME:-$prefix/share}; id=lu.waldrich.Store
desktop=$data/applications/$id.desktop; icon=$data/icons/hicolor/scalable/apps/$id.svg
bus=$data/dbus-1/services; unit=$data/systemd/user/waldrich-store.service
engine=/usr/local/libexec/waldrich-store; policy=/usr/local/share/polkit-1/actions/$id.policy

refresh() { # the menu and the icons, where these tools exist
    { update-desktop-database -q "$data/applications" || true; kbuildsycoca6 || true; } > /dev/null 2>&1
    if [[ -f $data/icons/hicolor/icon-theme.cache ]]; then gtk-update-icon-cache -qtf "$data/icons/hicolor" 2> /dev/null || true; fi
}
compile() { # targets
    cmake -S "$here" -B "$build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$prefix" > /dev/null
    cmake --build "$build" -j"${JOBS:-$(nproc)}" --target "$@" > /dev/null
}

case ${1:-} in
--remove)
    if [[ $(busctl --user call --auto-start=no $id /Store $id State 2> /dev/null) == *'\"active\":true'* ]]; then echo "Waldrich Store is changing something right now. Wait until it is done." >&2; exit 1; fi
    systemctl --user disable --now waldrich-store.service 2> /dev/null || true
    rm -f "$prefix/bin/waldrich-store" "$prefix/bin/waldrich-stored" "$prefix/bin/waldrich-store-worker" "$desktop" "$icon" "$bus/$id.service" "$bus/$id.Window.service" "$unit"
    systemctl --user daemon-reload 2> /dev/null || true
    refresh
    echo "Removed."
    if [[ -e $engine ]]; then echo "The part that runs as root is still there: ./install.sh --remove-engine"; fi
    exit ;;
--engine)
    compile waldrich-store-engine
    watched=1; [[ -d ${policy%/*} ]] || watched=0 # polkit only looks at folders that existed when it started
    sudo install -D -o root -g root -m755 "$build/waldrich-store-engine" "$engine/waldrich-store-engine"
    sudo install -D -o root -g root -m644 "$build/$id.policy" "$policy"
    echo "Installed. Waldrich Store can change the packages of Arch now, and asks for your password each time."
    if [[ $watched == 0 ]]; then echo "Until the computer starts again, the password prompt shows a generic text. It works the same."; fi
    exit ;;
--remove-engine)
    if systemctl is-active -q waldrich-store-engine.service; then echo "Packages are being changed right now. Wait until that is done." >&2; exit 1; fi
    sudo rm -f "$engine/waldrich-store-engine" "$policy"
    sudo rm -rf /var/lib/waldrich-store # copies of the lists of packages, and how the last change ended
    if [[ -d $engine ]]; then sudo rmdir "$engine"; fi
    echo "Removed."
    exit ;;
"") ;;
*)
    echo "usage: install.sh [--remove | --engine | --remove-engine]" >&2
    exit 2 ;;
esac

compile waldrich-store waldrich-stored waldrich-store-worker
# install replaces the file instead of writing into it, so an open window goes on
install -Dm755 -t "$prefix/bin" "$build/waldrich-store" "$build/waldrich-stored" "$build/waldrich-store-worker"
install -Dm644 "$build/$id.desktop" "$desktop"
install -Dm644 -t "$bus" "$build/$id.service" "$build/$id.Window.service"
install -Dm644 "$build/waldrich-store.service" "$unit"
install -Dm644 "$here/data/icon.svg" "$icon"
refresh
if systemctl --user daemon-reload 2> /dev/null; then
    systemctl --user enable -q waldrich-store.service
    systemctl --user restart waldrich-store.service
fi # without systemd it is the bus that starts it
echo "Installed. It is in the applications menu as Store."
if [[ ! -e $engine/waldrich-store-engine ]]; then echo "To install, update and remove packages of Arch too: ./install.sh --engine (it asks for your password)"; fi

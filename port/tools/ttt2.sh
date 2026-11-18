#!/bin/sh
# TTT2 Recomp for Linux (packaged as ttt2.sh next to tekken_recomp and ttt2_setup).
#
#   ./ttt2.sh                          start; without game files in ./game, offers to install them
#   ./ttt2.sh --install <disc image> <title update> [--dlc <file or folder>]
#                                      build ./game from your own disc image and Title Update 3
#   ./ttt2.sh /path/to/game            link ./game to a game folder you already have (for example
#                                      one copied from a Windows install), then start
#   ./ttt2.sh --desktop                add a menu entry (with the game's icon) for this folder
HERE="$(cd "$(dirname "$0")" && pwd)"
GAME="$HERE/game"
NAME="Tekken Tag Tournament 2"

have() { command -v "$1" >/dev/null 2>&1; }
graphical() { [ -n "$DISPLAY$WAYLAND_DISPLAY" ]; }

usage_install() {
    echo "Game files not found: $GAME/tekken.img"
    echo
    echo "Install them from your own copy of the game (Xbox 360 disc image + Title Update 3):"
    echo "    $0 --install /path/to/disc.iso /path/to/TU_174Q22P_0000008000000.00000000000O2"
    echo "    (add  --dlc /path/to/dlc  for your downloadable content packages)"
    echo "or link a game folder you already have (copied from a Windows install):"
    echo "    $0 /path/to/game"
}

# Install with file pickers: zenity (progress bar too) or kdialog.
install_gui() {
    log="$(mktemp)"
    if have zenity; then
        zenity --question --title="$NAME" --width=460 --text="The game files are not installed yet.\n\nThey are built from your own copy of the game: the Xbox 360 disc image (.iso) and Title Update 3. About 13 GB of free space is needed.\n\nInstall them now?" || exit 1
        iso="$(zenity --file-selection --title="Your Tekken Tag Tournament 2 disc image (.iso)" --file-filter="Disc images | *.iso *.ISO" --file-filter="All files | *")" || exit 1
        tu="$(zenity --file-selection --title="Title Update 3 (TU_174Q22P_0000008000000.00000000000O2)")" || exit 1
        set --
        if zenity --question --title="$NAME" --text="Add your downloadable content (bonus tracks, bonus movies) too?" --ok-label="Choose folder" --cancel-label="No"; then
            dlc="$(zenity --file-selection --directory --title="The folder holding your downloadable content")" && set -- --dlc "$dlc"
        fi
        status="$(mktemp)"
        { "$HERE/ttt2_setup" --zenity "$@" "$iso" "$tu" "$GAME" 2>"$log"; echo $? > "$status"; } |
            zenity --progress --title="$NAME" --text="Installing..." --percentage=0 --auto-close --no-cancel --width=520
        rc="$(cat "$status")"; rm -f "$status"
        if [ "$rc" != 0 ]; then zenity --error --title="$NAME" --width=460 --text="$(cat "$log")"; rm -f "$log"; exit 1; fi
    elif have kdialog; then
        kdialog --title "$NAME" --yesno "The game files are not installed yet.\n\nThey are built from your own copy of the game: the Xbox 360 disc image (.iso) and Title Update 3. About 13 GB of free space is needed.\n\nInstall them now?" || exit 1
        iso="$(kdialog --title "Your Tekken Tag Tournament 2 disc image (.iso)" --getopenfilename "$HOME" "*.iso *.ISO|Disc images")" || exit 1
        tu="$(kdialog --title "Title Update 3 (TU_174Q22P_0000008000000.00000000000O2)" --getopenfilename "$HOME")" || exit 1
        set --
        if kdialog --title "$NAME" --yesno "Add your downloadable content (bonus tracks, bonus movies) too?"; then
            dlc="$(kdialog --title "The folder holding your downloadable content" --getexistingdirectory "$HOME")" && set -- --dlc "$dlc"
        fi
        kdialog --title "$NAME" --passivepopup "Installing the game files. This takes a few minutes; a message comes when it is done." 10 &
        if ! "$HERE/ttt2_setup" "$@" "$iso" "$tu" "$GAME" >"$log" 2>&1; then
            kdialog --title "$NAME" --error "$(tail -n 5 "$log")"; rm -f "$log"; exit 1
        fi
        kdialog --title "$NAME" --msgbox "The game files are installed."
    else
        rm -f "$log"; return 1
    fi
    rm -f "$log"
}

case "$1" in
--install)
    shift
    [ $# -ge 2 ] || { usage_install; exit 2; }
    exec "$HERE/ttt2_setup" "$@" "$GAME"
    ;;
--desktop)
    apps="${XDG_DATA_HOME:-$HOME/.local/share}/applications"
    mkdir -p "$apps"
    cat > "$apps/ttt2-recomp.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=$NAME
Comment=Native PC port (TTT2 Recomp)
Exec="$HERE/ttt2.sh"
Path=$HERE
Icon=$HERE/ttt2.png
Terminal=false
Categories=Game;
EOF
    have update-desktop-database && update-desktop-database "$apps" >/dev/null 2>&1
    echo "Menu entry added: $apps/ttt2-recomp.desktop"
    exit 0
    ;;
-h|--help)
    sed -n '2,9p' "$0" | sed 's/^# \{0,1\}//'
    exit 0
    ;;
"")
    ;;
*)
    [ -f "$1/tekken.img" ] || { echo "no tekken.img in $1"; exit 1; }
    [ -e "$GAME" ] && [ ! -L "$GAME" ] && { echo "$GAME exists and is not a link; remove it first"; exit 1; }
    ln -sfn "$(cd "$1" && pwd)" "$GAME"
    ;;
esac

if [ ! -f "$GAME/tekken.img" ]; then
    if [ -e "$GAME" ] || [ -L "$GAME" ]; then
        echo "$GAME is there but holds no tekken.img (an incomplete copy, or a link to a folder that is gone)."
        exit 1
    fi
    if graphical && install_gui; then :; else usage_install; exit 1; fi
fi
cd "$HERE" && exec ./tekken_recomp

#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
dest=VibeMach-0.7-preview/VibeMach-0.6.1
if [[ ! -f "$dest/v07/accounts.py" || ! -f "$dest/v07/build.sh" ]]; then
    echo 'Prepare the source first with bash v07/prepare.sh NAME' >&2
    exit 1
fi
if [[ -f "$dest/out-0.7/SHA256SUMS" ]]; then
    exec bash v07/gui.sh "$@"
fi
update_script(){
    local file=$1 previous=$2
    local path="$dest/v07/$file"
    if cmp -s "v07/$file" "$path"; then return; fi
    if [[ -L "$path" ]] || ! [[ " $previous " == *" $(sha256sum < "$path" | cut -d' ' -f1) "* ]]; then
        echo "Local changes detected in $path. Stopping." >&2
        exit 1
    fi
    cp "v07/$file" "$path"
}
update_script accounts.py "99d8635b4b6839ca6aec9c25bbb969a95686a896c53412b6e2848c760d519b5a a9ec10dd5aa9c074407c5d14f3d2b4f5bf877ae4a0d148646908df8b0187bf34 66d66d091c9da702a4470e63edd85ca2dfb443e2c8d6a23d4b9693f5a284ddf3"
update_script build.sh bc71b2e47af15cb157afac448d1989c3843f21df412adf33f2abed468c78e3bd
update_script login.c a4e6cca5271db7e961b2660b38fa424f3e222ac61322dc0db39d42a475fa69a3
if [[ ! -e "$dest/v07/login-ui.h" && ! -L "$dest/v07/login-ui.h" ]]; then
    cp v07/login-ui.h "$dest/v07/"
fi
update_script login-ui.h 49458f6b7bdb52f3feae8ec6c15ba3fbadf26fa78c4113022f05808316431892
if [[ ! -e "$dest/v07/greeter_font.py" && ! -L "$dest/v07/greeter_font.py" ]]; then
    cp v07/greeter_font.py "$dest/v07/"
fi
cmp v07/greeter_font.py "$dest/v07/greeter_font.py"
(cd "$dest" && bash ../../v07/platform.sh)
(cd "$dest" && bash ../../v07/audio.sh --patch-only)
exec bash "$dest/v07/build.sh" "$@"

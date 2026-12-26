#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
dest=VibeMach-0.7-preview/VibeMach-0.6.1
if [[ ! -f "$dest/v07/accounts.py" || ! -f "$dest/v07/build.sh" ]]; then
    echo 'Prepare the source first with bash v07/prepare.sh NAME' >&2
    exit 1
fi
update_script(){
    local file=$1 previous=$2
    local path="$dest/v07/$file"
    if cmp -s "v07/$file" "$path"; then return; fi
    if [[ -L "$path" ]] || ! echo "$previous  $path" | sha256sum --status -c -; then
        echo "Local changes detected in $path. Stopping." >&2
        exit 1
    fi
    cp "v07/$file" "$path"
}
update_script accounts.py 99d8635b4b6839ca6aec9c25bbb969a95686a896c53412b6e2848c760d519b5a
update_script build.sh bc71b2e47af15cb157afac448d1989c3843f21df412adf33f2abed468c78e3bd
exec bash "$dest/v07/build.sh" "$@"

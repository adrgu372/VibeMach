#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Publish the prepared snapshot to the intended GitHub account.
# No force-push, no replacement of existing release assets.
set -euo pipefail
root=$(cd -- "$(dirname -- "$0")" && pwd); cd "$root"
repo=adrgu372/VibeMach; tag=v0.2.2
remote="https://github.com/$repo.git"
for tool in git gh sha256sum; do command -v "$tool" >/dev/null || { echo "Missing $tool (sudo apt install git gh)." >&2; exit 1; }; done
for f in README.md NOTICE.md LICENSE docs/RELEASE-NOTES.md SOURCE-SHA256SUMS; do test -s "$f"; done
assets=(VibeMach-QEMU-0.16.0.zip VibeMach-QEMU-core-0.16.0.zip VibeMach-RPi-Zero2W-0.2.2.zip VibeMach-RPi-0.2.2.img VibeMach-RPi-0.2.2-tested.img SHA256SUMS)
for f in "${assets[@]}"; do test -s "dist/$f" || { echo "Missing dist/$f" >&2; exit 1; }; done
sha256sum -c SOURCE-SHA256SUMS --quiet
(cd dist; sha256sum -c SHA256SUMS --quiet)
if [[ ${1:-} == --check ]]; then echo 'Source and release checksums PASS; no GitHub changes.'; exit 0; fi
[[ $# == 0 ]] || { echo 'Usage: publish.sh [--check]' >&2; exit 2; }
if ! gh auth status --hostname github.com >/dev/null 2>&1; then
 gh auth login --hostname github.com --git-protocol https --web
fi
login=$(gh api --hostname github.com user --jq '.login')
[[ "$login" == adrgu372 ]] || { printf 'Wrong GitHub account: %s. Expected adrgu372. Nothing pushed.\n' "$login" >&2; exit 1; }
id=$(gh api --hostname github.com user --jq '.id')
# Avoid accidentally staging files in a surrounding repository.
if [[ ! -d .git ]]; then
 if git rev-parse --show-toplevel >/dev/null 2>&1; then echo 'Extract VibeMach outside any existing Git repository.' >&2; exit 1; fi
 if gh repo view "$repo" >/dev/null 2>&1; then echo "$repo already exists. Refusing to overwrite an existing repository." >&2; exit 1; fi
 git init -b main
 # Stage exactly the checked manifest, never unlisted local files.
 python3 - <<'PY' | xargs -0 -r git add -f --
import sys
for line in open('SOURCE-SHA256SUMS',encoding='utf-8'):
    path=line.rstrip('\n').split('  ',1)[1]
    sys.stdout.buffer.write(path.encode()+b'\0')
PY
 git add -f SOURCE-SHA256SUMS
 git -c user.name="$login" -c user.email="$id+$login@users.noreply.github.com" commit -m 'Initial VibeMach experimental checkpoint: QEMU 0.16.0 and Pi 0.2.2'
else
 [[ $(git rev-parse --show-toplevel) == "$root" && $(git branch --show-current) == main ]] || { echo 'Unexpected repository or branch.' >&2; exit 1; }
 [[ -z $(git status --porcelain --untracked-files=no) ]] || { echo 'Tracked files changed; review before publishing.' >&2; exit 1; }
fi
# GitHub CLI uses its own credential helper; no tokens in the snapshot.
gh auth setup-git --hostname github.com
if gh repo view "$repo" >/dev/null 2>&1; then
 [[ $(git remote get-url origin 2>/dev/null || true) == "$remote" ]] || { echo 'Remote exists but origin is unexpected. Refusing to push.' >&2; exit 1; }
 git push -u origin main
else
 if git remote get-url origin >/dev/null 2>&1; then
  [[ $(git remote get-url origin) == "$remote" ]] || { echo 'Unexpected origin.' >&2; exit 1; }
  gh repo create "$repo" --public --description 'Small native ARM64 operating system for QEMU and Raspberry Pi Zero 2 W'
  git push -u origin main
 else
  gh repo create "$repo" --public --description 'Small native ARM64 operating system for QEMU and Raspberry Pi Zero 2 W' --source . --remote origin --push
 fi
fi
if gh release view "$tag" --repo "$repo" >/dev/null 2>&1; then
 echo "Release $tag already exists. Not overwriting its files. Review: https://github.com/$repo/releases/tag/$tag" >&2
 exit 1
fi
paths=(); for f in "${assets[@]}"; do paths+=("dist/$f"); done
gh release create "$tag" --repo "$repo" --target main --prerelease --title 'VibeMach 0.2.2 - experimental checkpoint' --notes-file docs/RELEASE-NOTES.md "${paths[@]}"
printf '\nRepository: https://github.com/%s\nRelease: https://github.com/%s/releases/tag/%s\n' "$repo" "$repo" "$tag"

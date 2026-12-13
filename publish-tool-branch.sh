#!/usr/bin/env bash
# Publishes one tool's folder as a branch of its own: the branch named like the folder holds that folder alone, at its
# root, with its history (git subtree split), so a project can take that tool as a git submodule without the rest of
# this repository. Run from the repository root after the tool's change is in main:
#
#   ./publish-tool-branch.sh convention_check            # update the local branch convention_check
#   ./publish-tool-branch.sh convention_check --push     # and push it to origin
#
# The split is deterministic, so the branch only ever moves forward; a push that would not be a fast-forward is refused.
set -euo pipefail

tool="${1:?usage: publish-tool-branch.sh <tool folder> [--push]}"
push="${2:-}"
cd "$(dirname "${BASH_SOURCE[0]}")"
[ -d "$tool" ] || { echo "no folder '$tool' here" >&2; exit 2; }
[ "$(git rev-parse --abbrev-ref HEAD)" = main ] || { echo "run it on main" >&2; exit 2; }

commit="$(git subtree split --prefix="$tool" main)"
if git rev-parse --verify --quiet "refs/heads/$tool" > /dev/null &&
    ! git merge-base --is-ancestor "$tool" "$commit"; then
    echo "branch '$tool' is not an ancestor of the new split $commit: was it committed on by hand?" >&2
    exit 1
fi
git branch -f "$tool" "$commit"
echo "branch $tool -> $(git log --oneline -1 "$commit")"
if [ "$push" = --push ]; then
    git push origin "$tool"
fi

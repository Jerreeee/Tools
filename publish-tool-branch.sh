#!/usr/bin/env bash
# Publishes a tool's folder as a branch of its own: the branch named like the folder holds that folder alone, at its
# root, with its history (git subtree split), so a project can take that tool as a git submodule without the rest of
# this repository. Every tool has one. Run from main after a tool's change is merged:
#
#   ./publish-tool-branch.sh convention_check            # update the local branch convention_check
#   ./publish-tool-branch.sh convention_check --push     # and push it to origin
#   ./publish-tool-branch.sh --all [--push]              # every tool folder
#
# The split is deterministic, so a branch only ever moves forward; a push that would not be a fast-forward is refused.
set -euo pipefail

target="${1:?usage: publish-tool-branch.sh <tool folder>|--all [--push]}"
push="${2:-}"
cd "$(dirname "${BASH_SOURCE[0]}")"
[ "$(git rev-parse --abbrev-ref HEAD)" = main ] || { echo "run it on main" >&2; exit 2; }

publish() {
    local tool="$1" commit
    [ -d "$tool" ] || { echo "no folder '$tool' here" >&2; exit 2; }
    commit="$(git subtree split --prefix="$tool" main 2> /dev/null)"
    if git rev-parse --verify --quiet "refs/heads/$tool" > /dev/null &&
        ! git merge-base --is-ancestor "refs/heads/$tool" "$commit"; then
        echo "branch '$tool' is not an ancestor of the new split $commit: was it committed on by hand?" >&2
        exit 1
    fi
    git branch -f "$tool" "$commit"
    echo "branch $tool -> $(git log --oneline -1 "$commit")"
    if [ "$push" = --push ]; then
        git push origin "refs/heads/$tool:refs/heads/$tool"
    fi
}

if [ "$target" = --all ]; then
    for dir in */; do
        publish "${dir%/}"
    done
else
    publish "$target"
fi

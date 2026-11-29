#!/bin/sh
# Merge upstream BrainFlow into the current branch of brainflow-nosimpleble.
#
#   tools/fork/sync_upstream.sh [upstream-ref]
#
# Defaults: UPSTREAM_URL=https://github.com/brainflow-dev/brainflow.git, upstream-ref=master.
# Uses a merge (not a rebase) so the fork's published history is never rewritten.
#
# Conflicts that this fork always resolves the same way are handled automatically:
#   * third_party/SimpleBLE/**  : upstream changed SimpleBLE, the fork deleted it -> keep deleted
#   * README.md                 : take upstream's README and put the fork notice block (between
#                                 the fork-notice markers) back on top
# Any other conflict stops the script with the merge left in progress, so it can be finished by
# hand (resolve, git add, git commit) or abandoned (git merge --abort).
#
# Exit codes: 0 merged (or already up to date), 1 error, 2 conflicts need manual resolution.
set -eu

UPSTREAM_URL=${UPSTREAM_URL:-https://github.com/brainflow-dev/brainflow.git}
UPSTREAM_REMOTE=${UPSTREAM_REMOTE:-upstream}
UPSTREAM_REF=${1:-master}

cd "$(git rev-parse --show-toplevel)"

if [ -n "$(git status --porcelain --untracked-files=no)" ]; then
    echo "error: working tree has uncommitted changes" >&2
    exit 1
fi

if git remote get-url "$UPSTREAM_REMOTE" >/dev/null 2>&1; then
    git remote set-url "$UPSTREAM_REMOTE" "$UPSTREAM_URL"
else
    git remote add "$UPSTREAM_REMOTE" "$UPSTREAM_URL"
fi
git fetch --no-tags "$UPSTREAM_REMOTE" "$UPSTREAM_REF"
upstream_commit=$(git rev-parse FETCH_HEAD)

if git merge-base --is-ancestor "$upstream_commit" HEAD; then
    echo "already up to date with $UPSTREAM_REMOTE/$UPSTREAM_REF ($upstream_commit)"
    exit 0
fi

# Fork notice block at the top of README.md, taken from the fork's current README.
notice_file=$(mktemp)
trap 'rm -f "$notice_file"' EXIT
sed -n '/^<!-- fork-notice:start/,/^<!-- fork-notice:end -->$/p' README.md > "$notice_file"

message="Merge $UPSTREAM_REMOTE/$UPSTREAM_REF ($(git rev-parse --short "$upstream_commit")) into $(git rev-parse --abbrev-ref HEAD)"
if ! git merge --no-ff --no-edit -m "$message" "$upstream_commit"; then
    # Keep SimpleBLE deleted whatever upstream did to it.
    git diff --name-only --diff-filter=U -z -- third_party/SimpleBLE | xargs -0 -r git rm -q --
    # Files upstream added under third_party/SimpleBLE merge cleanly but must go as well.
    if [ -e third_party/SimpleBLE ]; then
        git rm -r -f -q --ignore-unmatch -- third_party/SimpleBLE
        rm -rf third_party/SimpleBLE
    fi
    # README.md: upstream's text wins, the fork notice goes back on top.
    if [ -s "$notice_file" ] && git diff --name-only --diff-filter=U -- README.md | grep -q .; then
        git checkout --theirs -- README.md
        { cat "$notice_file"; echo; sed '/^<!-- fork-notice:start/,/^<!-- fork-notice:end -->$/d' README.md; } > README.md.fork
        mv README.md.fork README.md
        git add README.md
    fi
    remaining=$(git diff --name-only --diff-filter=U)
    if [ -n "$remaining" ]; then
        echo "merge stopped: resolve these conflicts by hand, then git add and git commit:" >&2
        echo "$remaining" >&2
        exit 2
    fi
    git commit -q --no-edit -m "$message"
fi

# A clean merge can still bring SimpleBLE files back (new files upstream).
if [ -e third_party/SimpleBLE ]; then
    git rm -r -f -q -- third_party/SimpleBLE
    rm -rf third_party/SimpleBLE
    git commit -q -m "Keep SimpleBLE removed after merging $UPSTREAM_REMOTE/$UPSTREAM_REF"
fi

echo "merged $UPSTREAM_REMOTE/$UPSTREAM_REF ($upstream_commit)"
tools/fork/check_no_simpleble.sh || {
    echo "merge is committed, but upstream added SimpleBLE references: fix them in a follow-up commit" >&2
    exit 2
}

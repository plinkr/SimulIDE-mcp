#!/bin/bash
# Shares build caches between runs as workflow artifacts. actions/cache hides
# the caches of a branch or tag from the others, so the same code was compiled
# again in every one of them.
#
# Usage: cache.sh restore <name>             extract the newest artifact <name>
#        cache.sh pack <name> <path>...      create <name>.tar, to be uploaded
#
# restore needs GH_TOKEN. It is fine if there is no cache yet, but one that
# cannot be restored is an error: otherwise the only symptom is a slow build.

set -euo pipefail

COMMAND="${1:?usage: $0 <restore|pack> <name> [path...]}"
NAME="${2:?missing name}"

download() {
    local try
    for try in 1 2 3; do   # It takes a few seconds, but some connections are extremely slow
        timeout $((60*try)) gh api "repos/$GITHUB_REPOSITORY/actions/artifacts/$1/zip" > "$NAME.zip" && return
        sleep 5
    done
    return 1
}

case "$COMMAND" in
    restore)
        # Not the ones uploaded from a fork: these files end up in the releases
        id="$(gh api "repos/$GITHUB_REPOSITORY/actions/artifacts?name=$NAME&per_page=100" --jq '
            [.artifacts[] | select(.expired | not)
                          | select(.workflow_run.head_repository_id == .workflow_run.repository_id)]
            | sort_by(.created_at) | last | .id // empty')"
        if [ -z "$id" ]; then
            echo "::notice::No cache $NAME: building from scratch"
            echo "found=false" >> "$GITHUB_OUTPUT"
            exit
        fi
        download "$id"
        # Git Bash has no unzip
        "$(command -v python || command -v python3)" -m zipfile -e "$NAME.zip" .
        tar -xf "$NAME.tar"
        echo "Restored $NAME from artifact $id ($(du -h "$NAME.tar" | cut -f1))"
        rm "$NAME.zip" "$NAME.tar"
        echo "found=true" >> "$GITHUB_OUTPUT"
        ;;
    pack)
        shift 2
        tar -cf "$NAME.tar" "$@"   # A tar keeps dates, used to discard old objects, and permissions
        ls -lh "$NAME.tar"
        ;;
    *) echo "unknown command $COMMAND" >&2; exit 2 ;;
esac

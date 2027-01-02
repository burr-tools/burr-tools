#!/bin/sh
# Print the version of this source: what the programs show, the packages are
# named after and the update check compares.
#
#   on a release tag (v1.0.0)    the tag
#   between releases             v<NEXT>-<commits since the last tag>-g<commit>,
#                                the form git describe has, for the release
#                                being worked on; "-dirty" with local changes
#   without git (an archive)     <NEXT>-unknown
#
# usage: scripts/version.sh      (meson.build and the packaging scripts do)

# The release being worked on. Raise it when work on the next one starts; a
# tag that is newer wins.
NEXT=1.0.0

cd "$(dirname "$0")/.." || exit 1

# no tag in reach, as in a clone without history, still leaves the commit
described=$(git describe --tags --match 'v[0-9]*.[0-9]*.[0-9]*' --dirty 2>/dev/null) ||
  described=v0.0.0-0-g$(git describe --always --dirty --abbrev=9 --exclude '*' 2>/dev/null) || {
    echo "$NEXT-unknown"
    exit 0
  }

tag=${described%%-*}
case "${described#"$tag"}" in
  '' | -dirty) echo "$described"; exit 0 ;;
esac
newer=$({ echo "$tag"; echo "v$NEXT"; } | sort -t. -k1.2,1n -k2,2n -k3,3n | tail -n 1)
echo "$newer${described#"$tag"}"

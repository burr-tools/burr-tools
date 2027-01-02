#!/bin/sh
# Print the version of this source: what the programs show, the packages are
# named after and the update check compares.
#
#   on a release tag (v1.0.0)    the tag
#   before the release NEXT      v<NEXT>-pre-<commits since the last tag>-g<commit>
#   after the last release       <tag>-<commits since it>-g<commit>, the form
#                                git describe has, until NEXT is raised
#   no tag in reach              v<NEXT>-0-g<commit>: before or after is unknown
#   local changes                "-dirty" after any of these
#   without git (an archive)     <NEXT>-unknown
#
# usage: scripts/version.sh      (meson.build and the packaging scripts do)

# The update check (src/tools/versionnumber.h) reads these forms: a "-pre" build
# is offered the release it came before, one after it is not.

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
case "$tag" in
  "$newer" | v0.0.0) pre= ;;
  *) pre=-pre ;;
esac
echo "$newer$pre${described#"$tag"}"

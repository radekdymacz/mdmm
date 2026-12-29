#!/bin/bash
# No ROM, firmware or data of the original machines in what a push would publish (doc/release/REVIEW-1.0.md).
#
#   scripts/mdmm-check-no-original-data.sh [from] [to]     default: origin/main HEAD
#
# Looks at every file that any commit of the range adds or changes, not only at the last tree: what a push has once
# published stays in the history. MDMM_ALLOW_ORIGINAL_DATA=1 lets the three data folders through (source/elektron/native/
# PROVENANCE.md), each only with its LICENCE.md filled in. Exits 1 and names each file on a find.
set -euo pipefail
cd "$(dirname "$0")/.."
from="${1:-origin/main}"; to="${2:-HEAD}"
native=source/elektron/native
bad=0
say() { echo "FAIL $*"; bad=1; }

files="$(git log --no-renames --diff-filter=AM --name-only --format= "${from}..${to}" | sort -u)"

while IFS= read -r f; do
	[[ -n "$f" ]] || continue
	case "$f" in
		"${native}"/originalSamples/*|"${native}"/originalTables/*|"${native}"/originalContent/*)
			[[ "${MDMM_ALLOW_ORIGINAL_DATA:-0}" == 1 ]] || say "$f: data of the original machines" ;;
		doc/manuals/*) say "$f: a manual of the original machines" ;;
	esac
	shopt -s nocasematch
	case "$f" in
		*.syx|*.rom|*.bin|*.mid|*.sds|*.dgp|*.dmp|*.mot|*.srec) say "$f: a ROM, dump or SysEx file type" ;;
	esac
	shopt -u nocasematch
done <<< "$files"

# The table slots: names and sizes only, their data comes from originalTables/ by an include. A slot with numbers of its
# own in any commit of the range is a find.
while read -r commit; do
	while IFS= read -r f; do
		[[ -n "$f" ]] || continue
		if git show "${commit}:${f}" | grep -vE '^\s*//' | grep -qE '(-?(0x[0-9a-fA-F]+|[0-9]+)[uUlLfF.]*[0-9fF]*\s*,\s*){6}'; then
			say "$f in ${commit:0:9}: a table slot with data in it"
		fi
	done < <(git diff-tree --no-commit-id --root --no-renames --diff-filter=AM -r --name-only "$commit" -- "${native}/engine/romTables")
done < <(git rev-list "${from}..${to}")

if [[ "${MDMM_ALLOW_ORIGINAL_DATA:-0}" == 1 ]]; then
	for d in originalSamples originalTables originalContent; do
		git cat-file -e "${to}:${native}/${d}" 2>/dev/null || continue
		text="$(git show "${to}:${native}/${d}/LICENCE.md" 2>/dev/null || true)"
		[[ -n "$text" ]] || say "${native}/${d}: no LICENCE.md"
		grep -qiE 'TODO|to be filled|fill in|not yet' <<< "$text" && say "${native}/${d}/LICENCE.md is not filled in"
	done
fi

[[ $bad == 0 ]] && echo "ok: nothing of the original machines in $(grep -c . <<< "$files") files of ${from}..${to}"
exit $bad

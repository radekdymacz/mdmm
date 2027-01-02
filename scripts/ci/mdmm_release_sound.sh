#!/bin/bash
# mdmm-release-check.yml: each VST3 of the release plays notes in scripts/vst3EditorHost (--sound) at three sample rates
# and block sizes, each time in a second copy opened from its state too; then it opens what the same plug-in of each
# release in $PREVIOUS saved.
#   RELEASE_TAG=<tag> scripts/ci/mdmm_release_sound.sh <dir of mdmm_release_files.sh> <host>
set -uo pipefail

dir="$1"; host="$2"; status=0; rows=()
work="$(mktemp -d)"
native() { if command -v cygpath > /dev/null; then cygpath -m "$1"; else printf '%s' "$1"; fi; }
bundle() { find "${dir}/$1/unpacked/" -name "$2.vst3" -prune 2>/dev/null | head -n 1; }
play() {	# <label> <vst3> [options]
	local label="$1" vst3="$2" n="${#rows[@]}"; shift 2
	mkdir -p "${work}/data-${n}"
	if GEARMULATOR_DATA_ROOT="$(native "${work}/data-${n}")/" "${host}" "$(native "${vst3}")" --sound "$@" > "${work}/out.txt" 2>&1; then
		rows+=("| ${label} | $(grep -c '^sound of' "${work}/out.txt") copies sound |")
	else
		echo "::error::${label}: $(tail -n 1 "${work}/out.txt")"
		rows+=("| ${label} | FAILED: $(tail -n 1 "${work}/out.txt") |")
		status=1
	fi
	echo "== ${label}"; cat "${work}/out.txt"
}

for product in "Machinedrum Editor" "Monomachine Editor"; do
	new="$(bundle "${RELEASE_TAG}" "${product}")"
	[[ -n "${new}" ]] || { echo "::error::no ${product}.vst3 in ${RELEASE_TAG}"; status=1; continue; }
	play "${product}, 48 kHz, 480 frames" "${new}"
	play "${product}, 44.1 kHz, 64 frames" "${new}" --rate 44100 --block 64
	play "${product}, 96 kHz, 1024 frames" "${new}" --rate 96000 --block 1024
	for release in ${PREVIOUS:-}; do
		[[ "${release}" == "${RELEASE_TAG}" ]] && continue
		old="$(bundle "${release}" "${product}")"
		state="$(native "${work}/state-${#rows[@]}.txt")"
		silent=""; [[ "${release}" == mdmm-v0.* ]] && silent="--silent"	# no engine without a ROM before 1.0
		play "${product} of ${release} saves" "${old}" ${silent} --save "${state}"
		play "${product} opens that" "${new}" --state "${state}"
	done
done
{ echo "### Plug-ins in a host"; echo; echo "| What | Result |"; echo "|---|---|"; printf '%s\n' "${rows[@]}"; } | tee -a "${GITHUB_STEP_SUMMARY:-/dev/null}"
rm -rf "${work}"
exit "${status}"

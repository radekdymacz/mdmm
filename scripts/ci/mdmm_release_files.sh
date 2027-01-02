#!/bin/bash
# mdmm-release-check.yml: downloads one system's two files of the release, and of the releases in $PREVIOUS, into
# <dir>/<tag>/, checks them with the release's SHA256SUMS and unpacks archives into <dir>/<tag>/unpacked/.
#   TAG=mdmm-v1.0.0 scripts/ci/mdmm_release_files.sh <end of the file names> <dir>
# Without TAG the branch says it (release-check/<tag>). Writes RELEASE_TAG to $GITHUB_ENV.
set -euo pipefail

tag="${TAG:-${GITHUB_REF_NAME#release-check/}}"
end="$1"; dir="$2"
[[ "${tag}" =~ ^mdmm-v[0-9]+\.[0-9]+\.[0-9]+(-[a-z0-9]+)?$ ]] || { echo "::error::no release tag: ${tag}"; exit 1; }
echo "RELEASE_TAG=${tag}" >> "${GITHUB_ENV:-/dev/null}"
sum() { if command -v sha256sum > /dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1 | tr -d '\\'; }

for release in "${tag}" ${PREVIOUS:-}; do
	[[ -d "${dir}/${release}" ]] && continue
	mkdir -p "${dir}/${release}"
	gh release download "${release}" --repo "${GITHUB_REPOSITORY}" --dir "${dir}/${release}" --pattern "*-${end}" --pattern SHA256SUMS
	count=0
	for file in "${dir}/${release}"/*-"${end}"; do
		name="$(basename "${file}")"
		wanted="$(tr -d '\r' < "${dir}/${release}/SHA256SUMS" | awk -v n="${name}" '$2 == n || $2 == "*" n {print $1}')"
		[[ -n "${wanted}" && "$(sum "${file}")" == "${wanted}" ]] || { echo "::error::${release}: ${name} is not the file SHA256SUMS names"; exit 1; }
		count=$((count + 1))
		mkdir -p "${dir}/${release}/unpacked"
		case "${name}" in
			*.tar.gz) tar -C "${dir}/${release}/unpacked" -xzf "${file}" ;;
			*.zip) 7z x -y -bso0 -bsp0 "-o${dir}/${release}/unpacked/${name%.zip}" "${file}" ;;	# no unzip on GitHub's Windows
			*.pkg) [[ "${release}" == "${tag}" ]] || pkgutil --expand-full "${file}" "${dir}/${release}/unpacked/${name%.pkg}" ;;
		esac
	done
	(( count == 2 )) || { echo "::error::${release}: ${count} files for ${end}, 2 expected"; exit 1; }
	echo "${release}: 2 files, sums right"
done

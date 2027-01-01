#!/usr/bin/env python3
"""Make source/elektron/native/originalSamples/: the recorded samples of the original machines, for the native engine.

Recordings and sampled waves only. The engine's tables, coefficients and addresses of the original are never copied:
the DPRO-BBOX block is cut into its 24 drums here, so that the cut positions do not have to be kept as a table.

  mdmm-original-samples.py <native-groovebox checkout> [--rom-slots <folder>] [--loops <file>]
  mdmm-original-samples.py --loops <file>      puts the loops into the folder that is there

The checkout is the private repository that holds the words (engine/romTables/). --rom-slots is a folder with the WAV
files that the Machinedrum editor writes with Sampler > Export all from a machine in its factory state ("ROM-01 NAME.wav");
without it the ROM slots stay empty. --loops is the file that mdOriginalDataTool writes: a line "slot start end" for
each ROM sample that goes on sounding between two points; a WAV file of Export all does not say it.

The folder is not under GPL-3.0 and goes into a commit of its own. LICENCE.md is written once with a placeholder that
has to be filled in before the folder is pushed anywhere, and is never overwritten.
"""
import argparse
import hashlib
import pathlib
import re
import struct
import sys
import wave

OUT = pathlib.Path(__file__).resolve().parent.parent / "source/elektron/native/originalSamples"

E12 = (4199, 3980, 2916, 28643, 6104, 1241, 1601, 5500, 16249, 27150, 26521, 2284, 16438, 1112, 2039, 7601, 3942, 5940, 6997, 21875, 6259)
PI = {"piBd": ("piBdExciter", 1480), "piSd": ("piSdWindow", 1131), "piMt": ("piMtExciter", 1676), "piMl": ("piMlExciter", 2681), "piRs": ("piRsClick", 586)}
DRUMS = 24
FRAMES, LEAD_IN = 64 * 2048, 2048	# the wave memory starts with words that are no wave

LICENCE = """# Licence of the original samples

**TO BE FILLED IN BEFORE THIS FOLDER IS PUSHED OR SHIPPED.**

The files in this folder are recordings and sampled waves of the Elektron Machinedrum and Monomachine. They are not
under GPL-3.0 and not part of the licence of the rest of this repository.

- Rights holder: _to be filled in_
- Permission: _to be filled in (who gave it, when, its wording and what it covers)_
- Terms for whoever receives these files: _to be filled in_
"""

README = """# The original samples

Made by `scripts/mdmm-original-samples.py`; do not edit by hand. The native engine plays these recordings in place of its
own sounds when this folder is there (`engine/fnaOriginalSamples.h`). Delete the folder, or configure with
`-DMDMM_ORIGINAL_SAMPLES=OFF`, and the engine plays its own sounds.

Licence: `LICENCE.md`. Not GPL-3.0.

| File | What |
|---|---|
"""


def fail(why):
	sys.exit("mdmm-original-samples: " + why)


def read_words(tables, name, count):
	"""The words of one engine/romTables header, checked against its count and the digest in its comment."""
	path = tables / (name + ".h")
	if not path.is_file():
		fail(f"{path} is missing")
	text = path.read_text()
	code = re.sub(r"//.*|^#.*", "", text, flags=re.M)
	body = re.search(r"std::array<int32_t,[^>]*>\s*" + name + r"\s*\{(.*?)\}", code, re.S)
	words = [int(w) for w in re.findall(r"-?\d+", body.group(1))] if body else []
	if len(words) != count:
		fail(f"{name}: {len(words)} words, {count} expected (a checkout without the data?)")
	digest = hashlib.sha256(b"".join((w & 0xffffff).to_bytes(3, "little") for w in words)).hexdigest()
	said = re.search(r"SHA-256:\s*([0-9a-f]{64})", text)
	if not said or said.group(1) != digest:
		fail(f"{name}: the words do not match the digest in the file")
	return words


def write_inc(name, values):
	with open(OUT / (name + ".inc"), "w", newline="\n") as f:
		for i in range(0, len(values), 16):
			f.write(",".join(map(str, values[i:i + 16])) + ",\n")


def read_rom_slots(folder):
	slots = {}
	for path in sorted(folder.glob("*.wav")):
		m = re.fullmatch(r"ROM-(\d\d)(?: (.*))?", path.stem)
		if not m or not 1 <= int(m.group(1)) <= 48:
			fail(f"{path.name}: not a file of Export all")
		if int(m.group(1)) in slots:
			fail(f"{path.name}: the slot is there twice")
		with wave.open(str(path)) as w:
			if w.getnchannels() != 1 or w.getsampwidth() != 2 or not w.getnframes():
				fail(f"{path.name}: not 16-bit mono")
			pcm = struct.unpack(f"<{w.getnframes()}h", w.readframes(w.getnframes()))
			slots[int(m.group(1))] = (re.sub(r'[^ !#-\[\]-~]', "_", m.group(2) or ""), w.getframerate(), pcm)
	if not slots:
		fail(f"{folder}: no WAV files")
	return slots


def put_loops(path):
	"""Lines into originalSamples.cpp, after the slots'; those of an earlier run go."""
	cpp = OUT / "originalSamples.cpp"
	lines = [l for l in cpp.read_text().split("\n") if not re.fullmatch(r"\s*s\.romSlots\[\d+\]\.loop = .*", l)]
	counts = {int(m.group(1)): int(m.group(2)) for l in lines if (m := re.match(r"\s*s\.romSlots\[(\d+)\] = \{romSlot_\d\d, (\d+), ", l))}
	loops = [tuple(map(int, l.split())) for l in path.read_text().splitlines() if l.strip()]
	for slot, start, end in loops:
		if not 0 <= start < end <= counts.get(slot - 1, 0):
			fail(f"{path}: the loop of ROM-{slot:02d} is outside its sample")
	where = lines.index("\t\t\treturn s;")
	lines[where:where] = [f"\t\t\ts.romSlots[{slot - 1}].loop = {start}, s.romSlots[{slot - 1}].loopEnd = {end};" for slot, start, end in loops]
	cpp.write_text("\n".join(lines))
	print(f"{cpp}: {len(loops)} loops")


def main():
	args = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	args.add_argument("checkout", type=pathlib.Path, nargs="?")
	args.add_argument("--rom-slots", type=pathlib.Path)
	args.add_argument("--loops", type=pathlib.Path)
	args = args.parse_args()
	if not args.checkout:
		return put_loops(args.loops) if args.loops else fail("no checkout")
	tables = args.checkout / "engine/romTables"

	# everything is read and checked before anything is written
	data = {f"e12_{i:02d}": (read_words(tables, f"e12Sample{i:02d}", n), f"Machinedrum E12, sample {i}") for i, n in enumerate(E12)}
	for name, (source, count) in PI.items():
		data[name] = (read_words(tables, source, count), f"Machinedrum P-I-{name[2:].upper()}, the hit")
	data["dproWaves"] = (read_words(tables, "mmDproWave", 33 * 256), "Monomachine DPRO-WAVE, 33 waves")
	drums, starts = read_words(tables, "mmDproSample", 63049), read_words(tables, "mmDproStart", DRUMS + 1)
	cuts = [s - starts[0] for s in starts]
	if cuts != sorted(set(cuts)) or cuts[-1] > len(drums):
		fail("mmDproStart: the drums do not follow each other")
	for i in range(DRUMS):
		data[f"dproDrum_{i:02d}"] = (drums[cuts[i]:cuts[i + 1]], f"Monomachine DPRO-BBOX, drum {i + 1}")
	data["dproFrames"] = (read_words(tables, "mmDproWaveMemory", LEAD_IN + FRAMES)[LEAD_IN:], "Monomachine DPRO-DDRW and DPRO-DENS, 64 waves")
	slots = read_rom_slots(args.rom_slots) if args.rom_slots else {}

	OUT.mkdir(exist_ok=True)
	for old in OUT.glob("*.inc"):
		old.unlink()
	readme = README
	for name, (words, what) in data.items():
		write_inc(name, words)
		readme += f"| `{name}.inc` | {what}: {len(words)} words |\n"
	for slot, (name, rate, pcm) in slots.items():
		write_inc(f"romSlot_{slot:02d}", pcm)
		readme += f"| `romSlot_{slot:02d}.inc` | Machinedrum ROM-{slot:02d} {name}: {len(pcm)} samples, {rate} Hz |\n"

	lines = ["// Made by scripts/mdmm-original-samples.py. The data is not under GPL-3.0: LICENCE.md in this folder.",
		'#include "../engine/fnaOriginalSamples.h"', "", "namespace fna::originalData", "{", "\tnamespace", "\t{"]
	lines += [f'\t\tconstexpr int32_t {n}[]{{\n#include "{n}.inc"\n\t\t}};' for n in data]
	lines += [f'\t\tconstexpr int16_t romSlot_{s:02d}[]{{\n#include "romSlot_{s:02d}.inc"\n\t\t}};' for s in slots]
	lines += ["", "\t\ttemplate<size_t N> constexpr OriginalWords all(const int32_t (&_words)[N]) { return {_words, N}; }", "\t}", "",
		"\tconst OriginalSamples& samples();", "\tconst OriginalSamples& samples()", "\t{", "\t\tstatic const OriginalSamples all_ = []", "\t\t{", "\t\t\tOriginalSamples s;"]
	for n in data:
		group, _, index = n.partition("_")
		group = "dproDrums" if group == "dproDrum" else group
		lines.append(f"\t\t\ts.{group}{f'[{int(index)}]' if index else ''} = all({n});")
	lines += [f'\t\t\ts.romSlots[{s - 1}] = {{romSlot_{s:02d}, {len(pcm)}, {rate}, "{name}"}};' for s, (name, rate, pcm) in slots.items()]
	lines += ["\t\t\treturn s;", "\t\t}();", "\t\treturn all_;", "\t}", "}", ""]
	(OUT / "originalSamples.cpp").write_text("\n".join(lines))
	(OUT / "README.md").write_text(readme)
	if args.loops:
		put_loops(args.loops)
	if not (OUT / "LICENCE.md").exists():
		(OUT / "LICENCE.md").write_text(LICENCE)
	print(f"{OUT}: {len(data)} recordings, {len(slots)} ROM slots. Fill in LICENCE.md before any push.")


if __name__ == "__main__":
	main()

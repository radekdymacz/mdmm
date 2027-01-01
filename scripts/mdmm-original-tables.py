#!/usr/bin/env python3
"""Make source/elektron/native/originalTables/: the original machines' tables and short attack sounds, for the native engine.

  mdmm-original-tables.py <native-groovebox checkout>

The checkout is the private repository that holds the data (engine/romTables/). Every slot of this repository's
engine/romTables/ gets one file with the words; nothing is written unless all of them are there with their size.

The folder is not under GPL-3.0 and goes into a commit of its own. LICENCE.md is written once with a placeholder that
has to be filled in before the folder is pushed or shipped, and is never overwritten.
"""
import argparse
import pathlib
import re
import sys

NATIVE = pathlib.Path(__file__).resolve().parent.parent / "source/elektron/native"
SLOTS, OUT = NATIVE / "engine/romTables", NATIVE / "originalTables"
ARRAY = r"inline (?:constexpr|FNA_TABLE) std::array<(\w+),\s*(\w+)>\s+(\w+)[^\n]*\n#if FNA_ROM_TABLES\n(.*?)^#else"

LICENCE = """# Licence of the original tables

**TO BE FILLED IN BEFORE THIS FOLDER IS PUSHED OR SHIPPED.**

The files in this folder are tables, coefficients and short sounds read from the Elektron Machinedrum and Monomachine.
They are not under GPL-3.0 and not part of the licence of the rest of this repository.

- Rights holder: _to be filled in_
- Permission: _to be filled in (who gave it, when, its wording and what it covers)_
- Terms for whoever receives these files: _to be filled in_
"""

README = """# The original tables

Made by `scripts/mdmm-original-tables.py`; do not edit by hand. The native engine reads these in place of its own laws
when this folder is there (the slots in `engine/romTables/`). Delete the folder, or configure with
`-DMDMM_ORIGINAL_TABLES=OFF`, and the engine computes its own.

Licence: `LICENCE.md`. Not GPL-3.0.

| File | Words |
|---|---|
"""


def fail(why):
	sys.exit("mdmm-original-tables: " + why)


def arrays(path):
	"""Per table of a header: its type, its size and the text of its data."""
	text = path.read_text()
	counts = {n: int(v) for n, v in re.findall(r"inline constexpr size_t (\w+)\s*=\s*(\d+)\s*;", text)}
	found = {}
	for kind, size, name, body in re.findall(ARRAY, text, re.S | re.M):
		if not size.isdigit() and size not in counts:
			fail(f"{path}: the size of {name} is not in the file")
		found[name] = (kind, int(size) if size.isdigit() else counts[size], body)
	return found


def main():
	args = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	args.add_argument("checkout", type=pathlib.Path)
	source = args.parse_args().checkout / "engine/romTables"

	# everything is read and checked before anything is written
	data = {}
	for slot in sorted(SLOTS.glob("*.h")):
		wanted = arrays(slot)
		if not wanted:
			continue	# another name of a slot
		if not (source / slot.name).is_file():
			fail(f"{source / slot.name} is missing")
		there = arrays(source / slot.name)
		for name, (kind, size, _) in wanted.items():
			if name not in there or there[name][:2] != (kind, size):
				fail(f"{slot.name}: {name} is not there as {size} words of {kind}")
			words = [int(w, 0) for w in re.findall(r"-?(?:0x[0-9a-fA-F]+|\d+)", re.sub(r"//[^\n]*", "", there[name][2]))]
			if len(words) != size or not any(words):
				fail(f"{slot.name}: {name} has {len(words)} words, {size} expected (a checkout without the data?)")
			data[name] = words

	OUT.mkdir(exist_ok=True)
	for old in OUT.glob("*.inc"):
		old.unlink()
	readme = README
	for name, words in data.items():
		with open(OUT / (name + ".inc"), "w", newline="\n") as f:
			for i in range(0, len(words), 16):
				f.write(",".join(map(str, words[i:i + 16])) + ",\n")
		readme += f"| `{name}.inc` | {len(words)} |\n"
	if not (OUT / "LICENCE.md").exists():
		(OUT / "LICENCE.md").write_text(LICENCE)
	(OUT / "README.md").write_text(readme)
	print(f"{OUT}: {len(data)} tables. Fill in LICENCE.md before any push.")


if __name__ == "__main__":
	main()

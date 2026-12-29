#!/usr/bin/env python3
"""Make source/elektron/native/originalContent/: the factory kits, patterns and songs of the original machines, for the
native engine to start with (the same demo songs as with the ROM).

  mdmm-original-content.py --tool <mdFactoryContentTool> --md <Machinedrum ROM> --mm <Monomachine ROM>

The tool (built with the tests) starts a machine from each ROM, unheard, and reads its factory data as SysEx dumps; no
other part of a ROM is copied. The script writes only into originalContent/ and prints what it wrote.

The folder is not under GPL-3.0 and goes into a commit of its own. LICENCE.md is written once with a placeholder that
has to be filled in before the folder is pushed or shipped, and is never overwritten.
"""
import argparse
import pathlib
import subprocess
import sys
import tempfile

OUT = pathlib.Path(__file__).resolve().parent.parent / "source/elektron/native/originalContent"
# per model: its SysEx product number, and per kind the dump's command and how many slots there are
MODELS = {
	"md": ("machinedrum", 0x02, {"kits": (0x52, 64), "patterns": (0x67, 128), "songs": (0x69, 32)}),
	"mm": ("monomachine", 0x03, {"kits": (0x52, 128), "patterns": (0x67, 128), "songs": (0x69, 24)}),
}

LICENCE = """# Licence of the original kits, patterns and songs

**TO BE FILLED IN BEFORE THIS FOLDER IS PUSHED OR SHIPPED.**

The files in this folder are the factory kits, patterns and songs of the Elektron Machinedrum and Monomachine, read from
the user's own ROM. They are not under GPL-3.0 and not part of the licence of the rest of this repository.

- Rights holder: _to be filled in_
- Permission: _to be filled in (who gave it, when, its wording and what it covers)_
- Terms for whoever receives these files: _to be filled in_
"""

README = """# The original factory kits, patterns and songs

Made by `scripts/mdmm-original-content.py`; do not edit by hand. The native machines start with these in place of this
project's own when this folder is there (`mdNative/nativeOriginalContent.h`). Delete the folder, or configure with
`-DMDMM_ORIGINAL_CONTENT=OFF`, and they start with this project's own.

Licence: `LICENCE.md`. Not GPL-3.0.

| File | What |
|---|---|
"""


def fail(why):
	sys.exit("mdmm-original-content: " + why)


def split(data):
	"""The SysEx dumps of a file."""
	dumps = []
	at = 0
	while at < len(data):
		end = data.find(0xF7, at)
		if data[at] != 0xF0 or end < 0:
			fail("the tool's file is not a row of SysEx dumps")
		dumps.append(data[at:end + 1])
		at = end + 1
	return dumps


def read(tool, model, rom, folder):
	name, product, kinds = MODELS[model]
	if not rom.is_file():
		fail(f"{rom} is not a file")
	path = pathlib.Path(folder) / (name + ".syx")
	if subprocess.run([str(tool.resolve()), model, str(rom), str(path)]).returncode:
		fail(f"no factory data from {rom}")
	dumps = split(path.read_bytes())
	wanted = [bytes((0xF0, 0x00, 0x20, 0x3C, product)) for _, n in kinds.values() for _ in range(n)]
	commands = [c for c, n in kinds.values() for _ in range(n)]
	if len(dumps) != len(wanted) or any(d[:5] != w or d[6] != c for d, w, c in zip(dumps, wanted, commands)):
		fail(f"{rom}: not the dumps expected")
	return dumps, ", ".join(f"{n} {k}" for k, (_, n) in kinds.items())


def main():
	args = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	args.add_argument("--tool", type=pathlib.Path, required=True)
	args.add_argument("--md", type=pathlib.Path)
	args.add_argument("--mm", type=pathlib.Path)
	args = args.parse_args()
	roms = {m: r for m, r in (("md", args.md), ("mm", args.mm)) if r}
	if not roms:
		fail("name a ROM with --md or --mm")
	if not args.tool.is_file():
		fail(f"{args.tool} is missing (build mdFactoryContentTool)")

	# everything is read and checked before anything is written
	with tempfile.TemporaryDirectory() as folder:
		data = {m: read(args.tool, m, rom, folder) for m, rom in roms.items()}

	OUT.mkdir(exist_ok=True)
	for old in OUT.glob("*.inc"):
		old.unlink()
	readme = README
	lines = ["// Made by scripts/mdmm-original-content.py. The data is not under GPL-3.0: LICENCE.md in this folder.",
		'#include "../mdNative/nativeOriginalContent.h"', "", "namespace mdNative::originalData", "{"]
	fields = []
	for model, (dumps, what) in data.items():
		name = MODELS[model][0]
		with open(OUT / (name + ".inc"), "w", newline="\n") as f:
			for d in dumps:
				for i in range(0, len(d), 32):
					f.write(",".join(map(str, d[i:i + 32])) + ",\n")
		size = sum(map(len, dumps))
		readme += f"| `{name}.inc` | {what}, as SysEx dumps: {size} bytes |\n"
		lines += [f"\tstatic constexpr uint8_t g_{name}[]{{", f'#include "{name}.inc"', "\t};"]
		fields.append(f"\t\t\tc.{name} = g_{name};\n\t\t\tc.{name}Size = sizeof(g_{name});")
		print(f"{OUT / (name + '.inc')}: {what}, {size} bytes")
	lines += ["", "\tconst OriginalContent& content();", "\tconst OriginalContent& content()", "\t{", "\t\tstatic const OriginalContent content_ = []",
		"\t\t{", "\t\t\tOriginalContent c;", *fields, "\t\t\treturn c;", "\t\t}();", "\t\treturn content_;", "\t}", "}", ""]
	(OUT / "originalContent.cpp").write_text("\n".join(lines))
	(OUT / "README.md").write_text(readme)
	if not (OUT / "LICENCE.md").exists():
		(OUT / "LICENCE.md").write_text(LICENCE)
	print(f"{OUT}: also originalContent.cpp, README.md and LICENCE.md. Fill in LICENCE.md before any push.")


if __name__ == "__main__":
	main()

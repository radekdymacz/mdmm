#!/usr/bin/env python3
"""Puts the original machines' waves, drums, tables and kits into the packages a CI run built and tested without them
(source/elektron/md/mdJucePlugin/mdOriginalSounds.h says where each package has them).

  python3 scripts/mdmm-app-original.py --packages DIR --out DIR [--native DIR | --block FILE] [--tag mdmm-vX]

--packages  a folder (searched in depth) with a green run's packages: the artifacts mdmm-windows-linux-not-tested
            (two zips, two tar.gz) and macos-mdmm-universal (one zip). What is not there is left out, and said.
--native    the folder with originalSamples/, originalTables/ and originalContent/ (default: source/elektron/native here)
--block     the data as scripts/mdmm-web-original.mjs --block wrote it, in place of --native
            Data with a gap is refused: no stand-in may play in a release.
--tag       the version of the macOS installers (scripts/macos/package_mdmm_installers.sh)
--out       gets the release's files under their names, and SHA256SUMS. A new or empty folder.

Nothing is compiled: the programs are the tested ones, with the data behind them (Windows, Linux) or in the bundle's
Resources (macOS, signed again as that script does; on a Mac only). Every file is read back and compared.
"""
import argparse
import hashlib
import io
import pathlib
import re
import shutil
import struct
import subprocess
import sys
import tarfile
import tempfile
import zipfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
TAIL = b"MDMMTAIL"
IN_BUNDLE = "mdmm-original.dat"
ROM_SLOTS = 32		# a Machinedrum comes with ROM-01 to ROM-32, the rest are empty


def fail(why):
	sys.exit("mdmm-app-original: " + why)


def names_of(block):
	"""The names of what a block has (nativeOriginalData.h)."""
	names, at = set(), 24
	def u32():
		nonlocal at
		at += 4
		return struct.unpack("<I", block[at - 4:at])[0]
	for _ in range(struct.unpack("<I", block[20:24])[0]):
		size = u32()
		names.add(block[at:at + size].decode())
		at += size
		width, count, _rate = u32(), u32(), u32()
		label = u32()	# before `at` is read: u32 moves it
		at += label + width * count
	return names


def missing_in(block):
	"""What the machines would play a stand-in for (nativeOriginalData.cpp's originalDataMissing, and the table slots)."""
	need = {f"s/e12_{i:02d}" for i in range(21)} | {f"s/dproDrum_{i:02d}" for i in range(24)} | {f"s/romSlot_{i:02d}" for i in range(1, ROM_SLOTS + 1)}
	need |= {"s/piBd", "s/piSd", "s/piMt", "s/piMl", "s/piRs", "s/dproWaves", "s/dproFrames", "s/romLoops", "c/machinedrum", "c/monomachine"}
	for header in (ROOT / "source/elektron/native/engine/romTables").glob("*.h"):
		need |= {"t/" + n for n in re.findall(r"^\s*inline FNA_TABLE std::array<[^>]*>\s+(\w+)", header.read_text(), re.M)}
	return sorted(need - names_of(block))


def products():
	lines = (ROOT / "scripts/mdmm-product.env").read_text().splitlines()
	return [l.split("=", 1)[1].strip("\"'") for l in lines if l.startswith("MDMM_PRODUCT_NAME_")]


def is_binary(name):
	"""The standalone or the plug-in itself; a folder's name never comes here."""
	base = name.rsplit("/", 1)[-1]
	return any(base == p + end for p in products() for end in ("", ".exe", ".vst3", ".so"))


def with_block(binary, block, where):
	if binary[-16:-8] == TAIL:
		fail(f"{where}: has the data already")
	return binary + block + TAIL + struct.pack("<Q", len(block))


def block_of(binary):
	if binary[-16:-8] != TAIL:
		return b""
	size = struct.unpack("<Q", binary[-8:])[0]
	return binary[-16 - size:-16]


def fill_zip(source, target, block):
	filled = []
	with zipfile.ZipFile(source) as old, zipfile.ZipFile(target, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as new:
		for item in old.infolist():
			data = old.read(item)
			if not item.is_dir() and is_binary(item.filename):
				data = with_block(data, block, item.filename)
				filled.append(item.filename)
			new.writestr(item, data, None if item.is_dir() else zipfile.ZIP_DEFLATED)
	return filled


def fill_tar(source, target, block):
	filled = []
	with tarfile.open(source, "r:gz") as old, tarfile.open(target, "w:gz", format=tarfile.GNU_FORMAT) as new:
		for item in old:
			if not item.isfile():
				new.addfile(item)
				continue
			data = old.extractfile(item).read()
			if is_binary(item.name):
				data = with_block(data, block, item.name)
				item.size = len(data)
				filled.append(item.name)
			new.addfile(item, io.BytesIO(data))
	return filled


def parts_of(path, filled):
	"""Each file's mode and checksum, one file in memory at a time; a program's with the data: what is before it, and the data's."""
	def part(name, mode, data):
		has = block_of(data) if name in filled else b""
		tested = data[:-16 - len(has)] if has else data
		return mode, hashlib.sha256(tested).digest(), hashlib.sha256(has).digest()
	if path.name.endswith(".zip"):
		with zipfile.ZipFile(path) as z:
			return {i.filename: part(i.filename, i.external_attr, z.read(i)) for i in z.infolist() if not i.is_dir()}
	with tarfile.open(path, "r:gz") as t:
		return {i.name: part(i.name, i.mode, t.extractfile(i).read()) for i in t if i.isfile()}


def check(source, target, block, filled):
	"""The same files, and only the programs differ: by the data behind them."""
	if len(filled) != 2:
		fail(f"{source.name}: {len(filled)} programs in it, 2 expected: {', '.join(filled)}")
	old, new = parts_of(source, filled), parts_of(target, filled)
	if old.keys() != new.keys():
		fail(f"{target.name}: other files than {source.name}")
	for name, (mode, tested, _) in old.items():
		if new[name] != (mode, tested, hashlib.sha256(block if name in filled else b"").digest()):
			fail(f"{target.name}: {name} is not the tested file" + (" with the data" if name in filled else ""))


def fill_macos(source, out, block, tag, work):
	def run(*command):
		subprocess.run([str(c) for c in command], check=True)
	tree = work / "macos"
	run("ditto", "-x", "-k", source, tree)
	bundles = [b for end in (".app", ".vst3", ".component") for b in tree.rglob("*" + end) if b.is_dir() and b.stem in products()]
	if len(bundles) != 6:
		fail(f"{source.name}: {len(bundles)} bundles, 6 expected")
	for b in bundles:
		(b / "Contents/Resources").mkdir(exist_ok=True)
		(b / "Contents/Resources" / IN_BUNDLE).write_bytes(block)
	tops = list(tree.iterdir())
	filled = work / source.name
	run("ditto", "-c", "-k", *(["--keepParent", tops[0]] if len(tops) == 1 else [tree]), filled)
	run(ROOT / "scripts/macos/package_mdmm_installers.sh", filled, out, tag)


def sha256_of(path):
	h = hashlib.sha256()
	with open(path, "rb") as f:
		while part := f.read(1 << 20):
			h.update(part)
	return h.hexdigest()


def main():
	parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	parser.add_argument("--packages", type=pathlib.Path, required=True)
	parser.add_argument("--out", type=pathlib.Path, required=True)
	parser.add_argument("--native", type=pathlib.Path, default=ROOT / "source/elektron/native")
	parser.add_argument("--block", type=pathlib.Path)
	parser.add_argument("--tag", default="mdmm-v0.0.0")
	parser.add_argument("--incomplete", action="store_true", help="for a test: take data with gaps")
	args = parser.parse_args()
	if args.out.exists() and any(args.out.iterdir()):
		fail(f"{args.out} is not empty")
	args.out.mkdir(parents=True, exist_ok=True)
	out = args.out.resolve()

	with tempfile.TemporaryDirectory(prefix="mdmm-original-") as tmp:
		work = pathlib.Path(tmp)
		if not args.block:
			args.block = work / "block"
			subprocess.run(["node", str(ROOT / "scripts/mdmm-web-original.mjs"), "--native", str(args.native), "--block", str(args.block)], check=True)
		block = args.block.read_bytes()
		if block[:8] != b"MDMMORIG" or struct.unpack("<I", block[12:16])[0] != len(block):
			fail(f"{args.block} is not a block of the original data")
		if gaps := missing_in(block):
			if not args.incomplete:
				fail(f"stand-ins would play for {len(gaps)} of the originals: {', '.join(gaps)}")

		missing = []
		for machine in ("Machinedrum", "Monomachine"):
			for end, fill in (("Windows-x64-not-tested.zip", fill_zip), ("Linux-x64-not-tested.tar.gz", fill_tar)):
				name = f"{machine}-Editor-{end}"
				found = sorted(args.packages.rglob(name))
				if len(found) != 1:
					missing.append(f"{name} ({len(found)} found)")
					continue
				filled = fill(found[0], out / name, block)
				check(found[0], out / name, block, filled)
				print(f"{name}: {', '.join(filled)}")
		mac = sorted(args.packages.rglob("Gearmulator-Elektron-macOS-*.zip"))
		if len(mac) == 1 and shutil.which("ditto"):
			fill_macos(mac[0], out, block, args.tag, work)
		else:
			missing.append("the macOS installers" + ("" if len(mac) == 1 else f" ({len(mac)} packages found)"))

	made = sorted(p for p in out.iterdir() if p.is_file())
	(out / "SHA256SUMS").write_text("".join(f"{sha256_of(p)}  {p.name}\n" for p in made))
	print(f"{len(made)} files in {out}, {len(block)} bytes of data in each program")
	for m in missing:
		print("NOT made: " + m)
	sys.exit(1 if missing else 0)


if __name__ == "__main__":
	main()

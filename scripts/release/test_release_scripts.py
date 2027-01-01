#!/usr/bin/env python3
"""Tests for the release scripts of the in-app updates (doc/modern-ux/DESIGN-updates.md); run by ctest.

The RFC 8032 vectors, the signing statement, latest.json with and without the key, the key check against
updateKey.h, and the site's version line. Uses a throw-away test key, never a release key.

Also the plug-in identity (scripts/mdmm-product.env: the AU codes the build and the installer use, not the codes
up to 0.5.x that the original Gearmulator MD / MM share, B-048), and the macOS installer's clean-up of old copies of
the editors (scripts/macos/pkg-resources/remove-old-bundles, B-032): the name list in scripts/mdmm-product.env, and
the rendered script run against a temporary folder with stand-ins for the macOS tools. It never touches the real
/Library or home folder. The built bundles' codes: scripts/check_mdmm_plugin_ids.py (ctest mdmmIdentityTest).
"""

import base64
import hashlib
import json
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.dont_write_bytecode = True  # no __pycache__ in the repository
sys.path.insert(0, HERE)
import mdmm_ed25519 as ed  # noqa: E402
import make_latest_json  # noqa: E402
import sign_update  # noqa: E402

failures = 0


def check(ok, what):
    global failures
    print("  %s %s" % ("ok  " if ok else "FAIL", what))
    if not ok:
        failures += 1


def run(args, env=None):
    e = dict(os.environ)
    e.pop("MDMM_UPDATE_SIGNING_KEY", None)
    e.update(env or {})
    return subprocess.run([sys.executable] + args, capture_output=True, text=True, env=e)


print("test_release_scripts")
check(ed.self_test() == 0, "RFC 8032 vectors")

seed = hashlib.sha256(b"mdmm-update test key, never a release key").digest()
pub = ed.public_key(seed)
check(pub.hex() == "e6e477dbe6e37718980cab5abee3f905278c5dc76cfea0cb79da63588699a1bc", "the test key's public half (mdmmUpdateTest.cpp uses it)")
msg = ed.update_message("Machinedrum-Editor-macOS.pkg", "0.3.3", hashlib.sha256(b"hello update").hexdigest())
check(msg == b"mdmm-update-v1\nMachinedrum-Editor-macOS.pkg\n0.3.3\ned70ed98d448ff57ee2b137e52bfcc54729095de8dd049f8432c1bbc06581687\n",
      "the signed statement")
check(base64.b64encode(ed.sign(seed, msg)).decode() ==
      "OqUWLRFl4MVug1zsUDdct7X1U8A2yoFW1HqR55IISFMYIJqjEL0vwqeCNRW66x3Q2S4st+ScYSFCpRmKn7i6CQ==",
      "the statement's signature (mdmmUpdateTest.cpp checks it with Monocypher)")

with tempfile.TemporaryDirectory() as tmp:
    assets = os.path.join(tmp, "assets")
    os.makedirs(assets)
    for name in ("Machinedrum-Editor-macOS.pkg", "Monomachine-Editor-macOS.pkg", "Machinedrum-Editor-Linux-x64-not-tested.tar.gz"):
        with open(os.path.join(assets, name), "wb") as f:
            f.write(b"hello update" if name.endswith(".pkg") else b"linux")
    out = os.path.join(tmp, "latest.json")

    # without the key: hashes, no signatures
    r = run([os.path.join(HERE, "make_latest_json.py"), "--tag", "mdmm-v0.3.3", "--assets", assets, "--out", out, "--date", "2026-10-08"])
    check(r.returncode == 0, "latest.json without the key: written " + r.stderr.strip().replace("\n", " | "))
    doc = json.load(open(out))
    check(doc["schema"] == 1 and doc["version"] == "0.3.3" and doc["tag"] == "mdmm-v0.3.3" and doc["date"] == "2026-10-08", "its header")
    check(doc["notes"] == "https://github.com/radekdymacz/gearmulator-md-mm/releases/tag/mdmm-v0.3.3" and doc["page"] == "https://mdmm.dev/get/", "notes and page")
    md = doc["assets"]["mac"]["md"]
    check(md["url"] == "https://github.com/radekdymacz/gearmulator-md-mm/releases/download/mdmm-v0.3.3/Machinedrum-Editor-macOS.pkg", "the asset URL")
    check(md["size"] == 12 and md["sha256"] == hashlib.sha256(b"hello update").hexdigest() and "sig" not in md, "size, sha256, no sig")
    check("win" not in doc["assets"] and list(doc["assets"]["linux"]) == ["md"], "missing assets are left out")

    # a test header with the test key: signs; a header with another key: refuses; the placeholder: signs and warns
    header = os.path.join(tmp, "updateKey.h")
    with open(header, "w") as f:
        f.write('inline constexpr const char* g_updatePublicKeyHex = "%s";\n' % pub.hex())
    sign_update.check_key(seed, header)
    check(True, "the matching key is accepted")
    with open(header, "w") as f:
        f.write('inline constexpr const char* g_updatePublicKeyHex = "%s";\n' % ("00" * 32))
    try:
        sign_update.check_key(seed, header)
        check(False, "a key for another public key is refused")
    except SystemExit:
        check(True, "a key for another public key is refused")
    check(sign_update.compiled_public_key() is None or len(sign_update.compiled_public_key()) == 32, "updateKey.h reads (placeholder or a key)")

    signed = make_latest_json.manifest("mdmm-v0.3.3", assets, "2026-10-08", seed)
    sig = base64.b64decode(signed["assets"]["mac"]["md"]["sig"])
    check(ed.verify(pub, msg, sig), "latest.json's signature verifies against the statement")
    check(base64.b64encode(sig).decode() == "OqUWLRFl4MVug1zsUDdct7X1U8A2yoFW1HqR55IISFMYIJqjEL0vwqeCNRW66x3Q2S4st+ScYSFCpRmKn7i6CQ==",
          "the same signature as the C++ test's")

    r = run([os.path.join(HERE, "make_latest_json.py"), "--tag", "mdmm-v0.3.3-rc1", "--assets", assets, "--out", out])
    check(r.returncode != 0, "a pre-release tag is refused")
    r = run([os.path.join(HERE, "make_latest_json.py"), "--tag", "mdmm-v0.3.3", "--assets", tmp + "/none", "--out", out])
    check(r.returncode != 0, "no assets is an error")
    r = run([os.path.join(HERE, "sign_update.py"), "--version", "0.3.3", os.path.join(assets, "Machinedrum-Editor-macOS.pkg")],
            {"MDMM_UPDATE_SIGNING_KEY": "xyz"})
    check(r.returncode != 0, "a malformed key is refused")

    # the site's version line
    cfg = os.path.join(tmp, "config.js")
    with open(cfg, "w") as f:
        f.write('window.MDMM_CONFIG = {\n  // Bumped\n  version: "0.3.2",\n  other: { version: 3 }\n};\n')
    r = run([os.path.join(HERE, "set_site_version.py"), "0.3.3", cfg])
    text = open(cfg).read()
    check(r.returncode == 0 and 'version: "0.3.3",' in text and "version: 3" in text, "config.js: the version line, nothing else")
    r = run([os.path.join(HERE, "set_site_version.py"), "0.3.3", cfg])
    check(r.returncode == 0 and "unchanged" in r.stdout, "config.js: the same version is a no-op")
    rc_cfg = os.path.join(tmp, "rc.js")
    full = 'x = {\n  version: "1.0.0",\n  edition: "",\n  mac: {\n    label: "macOS",\n  },\n  url: "https://github.com/o/r/releases/latest/download/A.pkg"\n};\n'
    with open(rc_cfg, "w") as f:
        f.write(full)
    r = run([os.path.join(HERE, "set_site_version.py"), "1.0.0-rc5", rc_cfg])
    text = open(rc_cfg).read()
    check(r.returncode == 0 and 'edition: "1.0 RC5"' in text and 'label: "macOS"' in text and "/releases/download/mdmm-v1.0.0-rc5/A.pkg" in text,
          "config.js: a release candidate has its name and its own tag's downloads")
    r = run([os.path.join(HERE, "set_site_version.py"), "1.0.0", rc_cfg])
    check(r.returncode == 0 and open(rc_cfg).read() == full, "config.js: the full release after it goes back to the latest downloads")
    r = run([os.path.join(HERE, "set_site_version.py"), "0.3", cfg])
    check(r.returncode != 0, "config.js: a bad version is refused")
    site_cfg = os.path.join(HERE, "..", "..", "site", "public", "config.js")
    check(len(re.findall(r'^\s*version:\s*"[0-9.]+(-rc[0-9]+)?",', open(site_cfg).read(), re.M)) == 1, "site/public/config.js has exactly one version line")


# ---------------------------------------------------------------------------------------------------------------
# The installer's clean-up of the bundles left under the old names (B-032): scripts/macos/pkg-resources/
# remove-old-bundles, rendered by scripts/macos/render_remove_old_bundles.sh. Run against a temporary folder as
# the install location and a temporary home; the macOS tools it calls (PlistBuddy, pkgutil, stat, dscl) are
# replaced by stand-ins in the rendered copy, so the real /Library and the real home folder are never looked at.
# ---------------------------------------------------------------------------------------------------------------
REPO = os.path.join(HERE, "..", "..")
MACOS = os.path.join(REPO, "scripts", "macos")


def read_env(path):
    values = {}
    with open(path) as f:
        for line in f:
            m = re.match(r'^(MDMM_[A-Z_]+)="(.*)"$', line.rstrip("\n"))
            if m:
                values[m.group(1)] = m.group(2)
    return values


PLISTBUDDY_STUB = r"""#!/bin/sh
# Print :KEY of FILE (-c "Print :KEY" FILE) for an XML plist, like PlistBuddy does (the real one is used on a Mac).
# A nested key (AudioComponents:0:subtype) reads its last part, the first one in the file: the test plists hold one.
key="${2#Print :}"
key="${key##*:}"
/usr/bin/sed -n "/<key>${key}<\/key>/{n;s/.*<string>\(.*\)<\/string>.*/\1/p;}" "$3"
"""
PKGUTIL_STUB = r"""#!/bin/sh
# pkgutil [--volume V] --files ID: the lines of $MDMM_TEST_RECEIPTS/ID (a receipt the test made), else an error.
for last; do :; done
[ -f "${MDMM_TEST_RECEIPTS}/${last}" ] && /bin/cat "${MDMM_TEST_RECEIPTS}/${last}" || exit 1
"""
STAT_STUB = r"""#!/bin/sh
# stat -f%Su /dev/console: the person at the console.
echo "${MDMM_TEST_CONSOLE_USER}"
"""
DSCL_STUB = r"""#!/bin/sh
# dscl . -read /Users/NAME NFSHomeDirectory
[ "$3" = "/Users/${MDMM_TEST_CONSOLE_USER}" ] && echo "NFSHomeDirectory: ${MDMM_TEST_CONSOLE_HOME}" || exit 1
"""

PLIST = ('<?xml version="1.0" encoding="UTF-8"?>\n<plist version="1.0"><dict>\n'
         '<key>CFBundleIdentifier</key>\n<string>%s</string>\n<key>CFBundleExecutable</key>\n'
         '<string>%s</string>\n%s</dict></plist>\n')
# An Audio Unit's registration, as JUCE writes it (B-048: the AU preinstall finds an old copy by these codes).
AU_COMPONENTS = ('<key>AudioComponents</key>\n<array>\n<dict>\n<key>type</key>\n<string>aumu</string>\n'
                 '<key>subtype</key>\n<string>%s</string>\n<key>manufacturer</key>\n<string>%s</string>\n'
                 '</dict>\n</array>\n')

# The expected names, written out here on purpose: the installer deletes by these, so a change to the product env
# file (or to the renderer) that moves them must be a visible change to this test.
EXPECT = {
    "md": {"new": "Machinedrum Editor", "old": "Gearmulator MD", "id": "com.nativekloud.machinedrum-editor",
           "old_id": "local.gearmulator.preview.GearmulatorMD", "other_old": "Gearmulator MM",
           "subtype": "Mded", "other_subtype": "Mmed", "legacy_subtype": "Tmdr"},
    "mm": {"new": "Monomachine Editor", "old": "Gearmulator MM", "id": "com.nativekloud.monomachine-editor",
           "old_id": "local.gearmulator.preview.GearmulatorMM", "other_old": "Gearmulator MD",
           "subtype": "Mmed", "other_subtype": "Mded", "legacy_subtype": "Tmno"},
}
AU_MANUFACTURER = "FNAu"  # Future Native Audio's own (RND-4X uses it too)
LEGACY_AU_MANUFACTURER = "GmPv"  # up to 0.5.x, and the original Gearmulator MD / MM's
KINDS = {  # kind -> (folder below the install root, bundle extension)
    "app": ("Applications", "app"),
    "vst3": ("Library/Audio/Plug-Ins/VST3", "vst3"),
    "au": ("Library/Audio/Plug-Ins/Components", "component"),
}

env_file = read_env(os.path.join(REPO, "scripts", "mdmm-product.env"))
for machine, e in EXPECT.items():
    up = machine.upper()
    check(env_file.get("MDMM_PRODUCT_NAME_" + up) == e["new"] and env_file.get("MDMM_LEGACY_NAME_" + up) == e["old"],
          "%s: the product env file names %r (old %r)" % (machine, e["new"], e["old"]))
    check(env_file.get("MDMM_BUNDLE_ID_" + up) == e["id"]
          and env_file.get("MDMM_LEGACY_BUNDLE_ID_" + up) == e["old_id"],
          "%s: the product env file's bundle identifiers (%s, old %s)" % (machine, e["id"], e["old_id"]))
with open(os.path.join(REPO, "source", "elektron", "md", "mdJucePlugin", "mdmmPlugins.cmake")) as f:
    cmake_text = f.read()
# The AU codes the preinstall looks for (B-048) are the build's: the env file, the plug-ins' CMakeLists, juce.cmake.
check(env_file.get("MDMM_AU_MANUFACTURER") == AU_MANUFACTURER,
      "the product env file's AU manufacturer is %s" % AU_MANUFACTURER)
check(env_file.get("MDMM_LEGACY_AU_MANUFACTURER") == LEGACY_AU_MANUFACTURER,
      "the product env file's old AU manufacturer is %s" % LEGACY_AU_MANUFACTURER)
with open(os.path.join(REPO, "source", "elektron", "md", "mdJucePlugin", "CMakeLists.txt")) as f:
    plugins_cmake = f.read()
with open(os.path.join(REPO, "source", "juce.cmake")) as f:
    juce_cmake = f.read()
# The build takes the codes from the env file: juce.cmake's hook, set by mdmmPlugins.cmake; the plug-in codes are
# createJucePlugin's argument.
check(re.search(r"PLUGIN_MANUFACTURER_CODE \$\{pluginManufacturerCode\}", juce_cmake) is not None
      and "-DIDCOMPANY=${pluginManufacturerCode}" in juce_cmake,
      "juce.cmake takes the manufacturer code (and auval's) from the per-target hook")
for machine, e in EXPECT.items():
    check(re.search(r'set\(GEARMULATOR_PLUGIN_MANUFACTURER_CODE_%sJucePlugin "\$\{MDMM_AU_MANUFACTURER\}"\)' % machine,
                    cmake_text) is not None,
          "%s: mdmmPlugins.cmake sets the manufacturer code from the env file" % machine)
    check(env_file.get("MDMM_AU_SUBTYPE_" + machine.upper()) == e["subtype"],
          "%s: the product env file's AU subtype is %s" % (machine, e["subtype"]))
    check(env_file.get("MDMM_LEGACY_AU_SUBTYPE_" + machine.upper()) == e["legacy_subtype"],
          "%s: the product env file's old AU subtype is %s" % (machine, e["legacy_subtype"]))
    check(re.search(r'createJucePlugin\(%sJucePlugin "[^"]*" TRUE "\$\{MDMM_AU_SUBTYPE_%s\}"'
                    % (machine, machine.upper()), plugins_cmake) is not None,
          "%s: the build's plug-in code is the env file's AU subtype" % machine)
# The old codes are gone from the build: the shipped targets, the processor, the editor (the test probes keep theirs:
# they are never installed). The built bundles: scripts/check_mdmm_plugin_ids.py.
with open(os.path.join(REPO, "source", "elektron", "md", "mdJucePlugin", "mdPluginProcessor.cpp")) as f:
    processor_cpp = f.read()
with open(os.path.join(REPO, "source", "jucePluginEditorLib", "pluginEditor.cpp")) as f:
    editor_cpp = f.read()
shipped_lines = "\n".join(l for l in plugins_cmake.splitlines() if "createJucePlugin(" in l)
for old in ("Tmdr", "Tmno", "GmPv"):
    check(old not in shipped_lines and old not in processor_cpp and old not in editor_cpp
          and ('"%s"' % old) not in cmake_text,
          "the old code %s is not in the editors' build or code" % old)
check("PLUGIN_MANUFACTURER_CODE GmPv" not in juce_cmake, "juce.cmake no longer hard-codes GmPv for every target")
for machine, e in EXPECT.items():
    found = re.search(r'GEARMULATOR_PLUGIN_BUNDLE_ID_%sJucePlugin "([^"]+)"' % machine, cmake_text)
    check(found is not None and found.group(1) == e["id"],
          "%s: the build's bundle identifier is the env file's" % machine)
with open(os.path.join(MACOS, "build_mdmm_pkg.sh")) as f:
    build_pkg = f.read()
check("render_remove_old_bundles.sh" in build_pkg and "write_preinstall" in build_pkg
      and build_pkg.count("write_preinstall \"") >= 3,
      "build_mdmm_pkg.sh renders the preinstall for the app, the VST3 and the AU")

if (os.name == "posix" and os.path.exists("/bin/sh") and os.path.exists("/usr/bin/sed")
        and os.path.exists("/usr/bin/grep")):
    with tempfile.TemporaryDirectory() as tmp:
        tools = os.path.join(tmp, "tools")
        os.makedirs(tools)
        real_plistbuddy = "/usr/libexec/PlistBuddy"
        stubs = {"pkgutil": PKGUTIL_STUB, "stat": STAT_STUB, "dscl": DSCL_STUB}
        if not os.path.exists(real_plistbuddy):
            stubs["PlistBuddy"] = PLISTBUDDY_STUB
        for name, text in stubs.items():
            with open(os.path.join(tools, name), "w") as f:
                f.write(text)
            os.chmod(os.path.join(tools, name), 0o755)
        render_env = dict(os.environ,
                          MDMM_RENDER_PLISTBUDDY=(real_plistbuddy if os.path.exists(real_plistbuddy)
                                                  else os.path.join(tools, "PlistBuddy")),
                          MDMM_RENDER_PKGUTIL=os.path.join(tools, "pkgutil"),
                          MDMM_RENDER_STAT=os.path.join(tools, "stat"),
                          MDMM_RENDER_DSCL=os.path.join(tools, "dscl"))
        print("  (the property-list reader: %s)"
              % ("the real PlistBuddy" if os.path.exists(real_plistbuddy) else "a stand-in"))

        def make_bundle(root, folder, name, ext, identifier, executable, link_to=None, au_subtype=None,
                        au_manufacturer=AU_MANUFACTURER):
            path = os.path.join(root, folder, "%s.%s" % (name, ext))
            os.makedirs(os.path.dirname(path), exist_ok=True)
            if link_to:
                os.symlink(link_to, path)
                return path
            os.makedirs(os.path.join(path, "Contents", "MacOS"))
            with open(os.path.join(path, "Contents", "Info.plist"), "w") as f:
                f.write(PLIST % (identifier, executable,
                                 AU_COMPONENTS % (au_subtype, au_manufacturer) if au_subtype else ""))
            with open(os.path.join(path, "Contents", "MacOS", executable), "w") as f:
                f.write("x")
            return path

        for machine, e in EXPECT.items():
            for kind, (folder, ext) in KINDS.items():
                label = "%s %s" % (machine, kind)
                script = os.path.join(tmp, "preinstall-%s-%s" % (machine, kind))
                r = subprocess.run([os.path.join(MACOS, "render_remove_old_bundles.sh"), machine, kind, script],
                                   capture_output=True, text=True, env=render_env)
                check(r.returncode == 0, "%s: the preinstall renders %s" % (label, r.stderr.strip()))
                if r.returncode != 0:
                    continue

                def run_script(root, home, receipts=None, console=None, hide_plist=False):
                    senv = {"PATH": os.environ.get("PATH", "/usr/bin:/bin"), "HOME": home,
                            "MDMM_TEST_RECEIPTS": receipts or os.path.join(tmp, "no-receipts"),
                            "MDMM_TEST_CONSOLE_USER": console[0] if console else "nobody-at-the-console",
                            "MDMM_TEST_CONSOLE_HOME": console[1] if console else "/nonexistent"}
                    rendered = script
                    if hide_plist:  # the property-list reader is missing: the identifier is unknown
                        rendered = script + "-noplist"
                        with open(script) as f:
                            text = f.read()
                        with open(rendered, "w") as f:
                            f.write(re.sub(r'^plistbuddy=".*"$', 'plistbuddy="/nonexistent/PlistBuddy"', text,
                                           flags=re.M))
                    return subprocess.run(["/bin/sh", rendered, "/pkg.pkg", root, "/", "/"], capture_output=True,
                                          text=True, env=senv)

                # ---- the install root and the home folder (as an all-users install by a person whose home is known)
                case = os.path.join(tmp, "case-" + label.replace(" ", "-"))
                root, home = os.path.join(case, "root"), os.path.join(case, "home")
                os.makedirs(root)
                os.makedirs(home)
                os.makedirs(os.path.join(case, "elsewhere"))
                gone = [
                    # 0.3.1: old name, our identifier
                    make_bundle(root, folder, e["old"], ext, e["id"], e["old"]),
                    # the same, by hand in the home folder
                    make_bundle(home, folder, e["old"], ext, e["id"], e["old"]),
                ]
                kept = [
                    # the current bundle
                    make_bundle(root, folder, e["new"], ext, e["id"], e["new"]),
                    make_bundle(home, folder, e["new"], ext, e["id"], e["new"]),
                    # the other machine's old one
                    make_bundle(root, folder, e["other_old"], ext, e["old_id"], e["other_old"]),
                    # an unrelated bundle
                    make_bundle(root, folder, "Osirus", ext, "local.gearmulator.preview.Osirus", "Osirus"),
                    # a name that only starts the same
                    make_bundle(root, folder, e["old"] + " 2", ext, e["id"], e["old"]),
                ]
                foreign_home = os.path.join(case, "foreign-home")
                os.makedirs(foreign_home)
                # another user's home folder is never looked at, whatever it holds
                kept.append(make_bundle(foreign_home, folder, e["old"], ext, e["id"], e["old"]))
                # the old name at another path (one folder deeper) is not the path the old version used
                kept.append(make_bundle(root, folder + "/sub", e["old"], ext, e["id"], e["old"]))
                r = run_script(root, home)
                check(r.returncode == 0, "%s: exit 0 (%s)" % (label, r.stderr.strip()))
                check(all(not os.path.exists(p) for p in gone),
                      "%s: the old-named bundles with our identifier are removed" % label)
                check(all(os.path.exists(p) for p in kept),
                      "%s: the current, the other machine's, unrelated, other-path and other users' bundles stay"
                      % label)

                # ---- upstream's identifier at the exact old path: the original Gearmulator plug-in (or our 0.3.0
                # and earlier, which nothing tells apart from it). Since the editors have their own codes it stays,
                # beside the editor, with the old codes it registers.
                case2 = os.path.join(tmp, "case2-" + label.replace(" ", "-"))
                root2, home2 = os.path.join(case2, "root"), os.path.join(case2, "home")
                os.makedirs(root2)
                os.makedirs(home2)
                a = make_bundle(root2, folder, e["old"], ext, e["old_id"], e["old"], au_subtype=e["legacy_subtype"],
                                au_manufacturer=LEGACY_AU_MANUFACTURER)
                b = make_bundle(home2, folder, e["old"], ext, e["old_id"], e["old"], au_subtype=e["legacy_subtype"],
                                au_manufacturer=LEGACY_AU_MANUFACTURER)
                beside = make_bundle(root2, folder, e["new"], ext, e["id"], e["new"], au_subtype=e["subtype"])
                r = run_script(root2, home2)
                check(r.returncode == 0 and os.path.exists(a) and os.path.exists(b) and os.path.exists(beside),
                      "%s: the original Gearmulator plug-in (upstream's identifier, old codes) stays beside the "
                      "editor, in the root and in the home folder" % label)
                check("Removing" not in r.stdout, "%s: nothing is removed next to the original plug-in" % label)

                # ---- somebody else's bundle at the old name, a symbolic link, a plain file
                case3 = os.path.join(tmp, "case3-" + label.replace(" ", "-"))
                root3, home3 = os.path.join(case3, "root"), os.path.join(case3, "home")
                os.makedirs(root3)
                os.makedirs(home3)
                foreign = make_bundle(root3, folder, e["old"], ext, "com.example.somebody-else", e["old"])
                target = make_bundle(case3, "elsewhere", "Real " + e["old"], ext, e["id"], e["old"])
                link = make_bundle(home3, folder, e["old"], ext, None, None, link_to=target)
                r = run_script(root3, home3)
                check(os.path.exists(foreign), "%s: a bundle with a foreign identifier stays" % label)
                check(os.path.islink(link) and os.path.exists(target),
                      "%s: a symbolic link at the old name, and what it points to, stay" % label)

                # ---- our receipt lists a copy with a foreign identifier: it is ours
                case4 = os.path.join(tmp, "case4-" + label.replace(" ", "-"))
                root4, home4 = os.path.join(case4, "root"), os.path.join(case4, "home")
                receipts = os.path.join(case4, "receipts")
                os.makedirs(root4)
                os.makedirs(home4)
                os.makedirs(receipts)
                listed = make_bundle(root4, folder, e["old"], ext, "com.example.unknown", e["old"])
                with open(os.path.join(receipts, "com.nativekloud.mdmm.%s.%s" % (machine, kind)), "w") as f:
                    f.write("%s/%s.%s\n%s/%s.%s/Contents\n" % (folder, e["old"], ext, folder, e["old"], ext))
                r = run_script(root4, home4, receipts=receipts)
                check(not os.path.exists(listed), "%s: a copy our package's receipt lists is removed" % label)

                # ---- a root-run installer: its home is unusable, the person at the console is found
                case5 = os.path.join(tmp, "case5-" + label.replace(" ", "-"))
                root5, console_home, stranger_home = (
                    os.path.join(case5, n) for n in ("root", "console-home", "stranger-home"))
                for d in (root5, console_home, stranger_home):
                    os.makedirs(d)
                at_console = make_bundle(console_home, folder, e["old"], ext, e["id"], e["old"])
                stranger = make_bundle(stranger_home, folder, e["old"], ext, e["id"], e["old"])
                r = run_script(root5, "/var/root", console=("tester", console_home))
                check(not os.path.exists(at_console),
                      "%s: the old copy in the console user's home folder is removed" % label)
                check(os.path.exists(stranger), "%s: another user's home folder is left alone" % label)

                # ---- built before the rename: the current name, an old executable
                case6 = os.path.join(tmp, "case6-" + label.replace(" ", "-"))
                root6, home6 = os.path.join(case6, "root"), os.path.join(case6, "home")
                os.makedirs(root6)
                os.makedirs(home6)
                stale = make_bundle(root6, folder, e["new"], ext, e["old_id"], e["old"])
                fresh = make_bundle(home6, folder, e["new"], ext, e["id"], e["new"])
                r = run_script(root6, home6)
                check(not os.path.exists(stale),
                      "%s: a bundle at the new name with the old executable is removed" % label)
                check(os.path.exists(fresh), "%s: a current bundle is not touched" % label)

                # ---- no property-list reader: nothing is removed by identifier, the exit is still 0
                case7 = os.path.join(tmp, "case7-" + label.replace(" ", "-"))
                root7, home7 = os.path.join(case7, "root"), os.path.join(case7, "home")
                os.makedirs(root7)
                os.makedirs(home7)
                unreadable = make_bundle(root7, folder, e["old"], ext, e["id"], e["old"])
                r = run_script(root7, home7, hide_plist=True)
                check(r.returncode == 0 and os.path.exists(unreadable),
                      "%s: without a property-list reader nothing is removed, and the exit is 0" % label)

                # ---- B-048: an old copy of ours at another name that registers our AU codes, current or up to
                # 0.5.x (the AU only); the original Gearmulator plug-in at any name stays
                case9 = os.path.join(tmp, "case9-" + label.replace(" ", "-"))
                root9, home9 = os.path.join(case9, "root"), os.path.join(case9, "home")
                receipts9 = os.path.join(case9, "receipts")
                os.makedirs(root9)
                os.makedirs(home9)
                os.makedirs(receipts9)
                renamed_ours = make_bundle(home9, folder, "Copy of " + e["new"], ext, e["id"], e["new"],
                                           au_subtype=e["subtype"])
                renamed_ours_old = make_bundle(root9, folder, "Old " + e["new"], ext, e["id"], e["new"],
                                               au_subtype=e["legacy_subtype"], au_manufacturer=LEGACY_AU_MANUFACTURER)
                listed_old = make_bundle(root9, folder, "Listed preview", ext, "com.example.unknown", e["old"],
                                         au_subtype=e["legacy_subtype"], au_manufacturer=LEGACY_AU_MANUFACTURER)
                with open(os.path.join(receipts9, "com.nativekloud.mdmm.%s.%s" % (machine, kind)), "w") as f:
                    f.write("%s/Listed preview.%s\n" % (folder, ext))
                original9 = make_bundle(root9, folder, "MD preview", ext, e["old_id"], e["old"],
                                        au_subtype=e["legacy_subtype"], au_manufacturer=LEGACY_AU_MANUFACTURER)
                original_new_codes9 = make_bundle(root9, folder, "MD preview new", ext, e["old_id"], e["old"],
                                                  au_subtype=e["subtype"])
                current9 = make_bundle(root9, folder, e["new"], ext, e["id"], e["new"], au_subtype=e["subtype"])
                foreign9 = make_bundle(root9, folder, "Somebody's", ext, "com.example.somebody-else", "x",
                                       au_subtype=e["subtype"])
                other9 = make_bundle(root9, folder, "Other machine preview", ext, e["old_id"], e["old"],
                                     au_subtype=e["other_subtype"])
                plain9 = make_bundle(root9, folder, "No codes", ext, e["old_id"], e["old"])
                deeper9 = make_bundle(root9, folder + "/sub", "Old " + e["new"], ext, e["id"], e["new"],
                                      au_subtype=e["subtype"])
                r = run_script(root9, home9, receipts=receipts9)
                check(r.returncode == 0, "%s: exit 0 with AU-coded copies around (%s)" % (label, r.stderr.strip()))
                ours9 = (renamed_ours, renamed_ours_old, listed_old)
                if kind == "au":
                    check(not any(os.path.exists(p) for p in ours9),
                          "%s: an old copy of ours at another name that registers our codes (current or up to 0.5.x, "
                          "our identifier or our receipt) is removed, in the root and in the home folder" % label)
                else:
                    check(all(os.path.exists(p) for p in ours9), "%s: no search by AU codes outside the AU" % label)
                check(all(os.path.exists(p) for p in (current9, foreign9, other9, plain9, deeper9, original9,
                                                      original_new_codes9)),
                      "%s: the current AU, the original Gearmulator plug-in (old or new codes, upstream's identifier), "
                      "a foreign one with our codes, the other machine's, one without codes and one a folder deeper "
                      "stay" % label)

                # ---- nothing there at all
                case8 = os.path.join(tmp, "case8-" + label.replace(" ", "-"))
                root8, home8 = os.path.join(case8, "root"), os.path.join(case8, "home")
                os.makedirs(root8)
                os.makedirs(home8)
                r = run_script(root8, home8)
                check(r.returncode == 0 and "Removing" not in r.stdout,
                      "%s: with no old copy there is nothing to do, and the exit is 0" % label)
else:
    print("  (no /bin/sh here: the installer clean-up is not run)")


# scripts/mdmm-app-original.py on made-up packages and a made-up block: only the programs change, by the data behind them.
import io  # noqa: E402
import struct  # noqa: E402
import tarfile  # noqa: E402
import zipfile  # noqa: E402

with tempfile.TemporaryDirectory() as tmp:
    script = os.path.join(HERE, "..", "mdmm-app-original.py")
    packages, block_file = os.path.join(tmp, "packages"), os.path.join(tmp, "block")
    os.makedirs(packages)
    body = (struct.pack("<II", 2, 12) + b"s/romSlot_01" + struct.pack("<IIII", 2, 2, 44100, 4) + b"KICKabcd"
            + struct.pack("<I", 11) + b"s/dproWaves" + struct.pack("<IIII", 4, 1, 0, 0) + b"\xff\xfe\xfd\xfc")
    block = b"MDMMORIG" + struct.pack("<III", 1, 20 + len(body), 0) + body
    with open(block_file, "wb") as f:
        f.write(block)
    for machine in ("Machinedrum", "Monomachine"):
        top, product = machine + "-Editor-Windows-x64/", machine + " Editor"
        with zipfile.ZipFile(os.path.join(packages, machine + "-Editor-Windows-x64-not-tested.zip"), "w") as z:
            z.writestr(top + product + ".exe", b"MZ exe")
            z.writestr(top + product + ".vst3/Contents/x86_64-win/" + product + ".vst3", b"MZ dll")
            z.writestr(top + product + ".vst3/Contents/Resources/moduleinfo.json", b"{}")
            z.writestr(top + "README.txt", b"read me")
        top = machine + "-Editor-Linux-x64/"
        with tarfile.open(os.path.join(packages, machine + "-Editor-Linux-x64-not-tested.tar.gz"), "w:gz") as t:
            for name, mode in (("Standalone/" + product, 0o755), ("Standalone/libgtk-3.so", 0o755),
                               ("VST3/" + product + ".vst3/Contents/x86_64-linux/" + product + ".so", 0o755), ("README.txt", 0o644)):
                info = tarfile.TarInfo(top + name)
                info.size, info.mode = 3, mode
                t.addfile(info, io.BytesIO(b"ELF"))
    out = os.path.join(tmp, "out")

    def fill(source, target, *more):
        return subprocess.run([sys.executable, script, "--packages", source, "--block", block_file, "--out", target, *more], capture_output=True, text=True)
    r = fill(packages, out)
    check(r.returncode != 0 and "stand-ins would play" in r.stderr and "s/dproWaves" not in r.stderr and "s/romSlot_01" not in r.stderr and "s/romSlot_02" in r.stderr and "t/mmDproWave" in r.stderr and not os.listdir(out),
          "mdmm-app-original: data with gaps is refused, each gap by name")
    r = fill(packages, out, "--incomplete")
    check(r.returncode == 1 and "NOT made: the macOS installers (0 packages found)" in r.stdout and r.stdout.count("NOT made") == 1,
          "mdmm-app-original: a package that is not there is said, and the exit is 1")
    tail = block + b"MDMMTAIL" + struct.pack("<Q", len(block))
    with zipfile.ZipFile(os.path.join(out, "Monomachine-Editor-Windows-x64-not-tested.zip")) as z:
        top = "Monomachine-Editor-Windows-x64/"
        check(z.read(top + "Monomachine Editor.exe") == b"MZ exe" + tail
              and z.read(top + "Monomachine Editor.vst3/Contents/x86_64-win/Monomachine Editor.vst3") == b"MZ dll" + tail
              and z.read(top + "README.txt") == b"read me", "mdmm-app-original: the Windows programs have the data behind them, nothing else changed")
    with tarfile.open(os.path.join(out, "Machinedrum-Editor-Linux-x64-not-tested.tar.gz")) as t:
        top = "Machinedrum-Editor-Linux-x64/"
        app, shim = t.getmember(top + "Standalone/Machinedrum Editor"), t.getmember(top + "Standalone/libgtk-3.so")
        check(t.extractfile(app).read() == b"ELF" + tail and app.mode == 0o755 and shim.size == 3,
              "mdmm-app-original: the Linux programs too, and they stay executable")
    with open(os.path.join(out, "SHA256SUMS")) as f:
        check(len(f.read().splitlines()) == 4, "mdmm-app-original: SHA256SUMS names the four archives")
    r = fill(out, os.path.join(tmp, "twice"), "--incomplete")
    check(r.returncode != 0 and "has the data already" in r.stderr, "mdmm-app-original: a filled package is not filled twice")
    r = fill(packages, out)
    check(r.returncode != 0 and "is not empty" in r.stderr, "mdmm-app-original: an old result is not overwritten")


# The README's "latest" link follows the version: the notes of the version the plug-ins carry (the first thing a
# reader of the repository sees), and that file exists. Bump MDMM_EDITOR_VERSION and forget the README, and this fails.
root = os.path.join(HERE, "..", "..")
with open(os.path.join(root, "source", "elektron", "md", "mdJucePlugin", "mdmmPlugins.cmake")) as f:
    found = re.search(r"^set\(MDMM_EDITOR_VERSION ([0-9.]+)\)\s*$", f.read(), re.M)
check(found is not None, "mdmmPlugins.cmake has the MDMM_EDITOR_VERSION line")
if found:
    notes = "doc/release/v%s.md" % found.group(1)
    check(os.path.isfile(os.path.join(root, notes)), "%s exists" % notes)
    with open(os.path.join(root, "README.md")) as f:
        check(("(%s)" % notes) in f.read(), "README.md links %s (the current version's notes)" % notes)

print("test_release_scripts: %s" % ("all passed" if failures == 0 else "%d FAILED" % failures))
sys.exit(1 if failures else 0)

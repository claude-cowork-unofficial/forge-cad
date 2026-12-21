"""Collect ForgeCAD.exe with every DLL it needs from the conda environment.

usage: python package_windows.py <build/ForgeCAD.exe> <output folder>
"""
import os
import shutil
import subprocess
import sys

import pefile

exe, out = sys.argv[1], sys.argv[2]
prefix = os.environ["CONDA_PREFIX"]
search = [os.path.join(prefix, "Library", "bin"), prefix, os.path.join(prefix, "DLLs")]
os.makedirs(out, exist_ok=True)
shutil.copy2(exe, out)

# Qt plugins and Qt DLLs
deploy = None
for name in ("windeployqt6.exe", "windeployqt.exe"):
    for d in search + [os.path.join(prefix, "Library", "lib", "qt6", "bin")]:
        if os.path.exists(os.path.join(d, name)):
            deploy = os.path.join(d, name)
            break
    if deploy:
        break
if deploy:
    subprocess.run([deploy, "--release", "--no-translations", "--no-system-d3d-compiler", "--no-opengl-sw",
                    os.path.join(out, os.path.basename(exe))], check=False)
else:
    print("windeployqt not found; copying plugins by hand")
plugin_roots = [os.path.join(prefix, "Library", "lib", "qt6", "plugins"), os.path.join(prefix, "Library", "plugins")]
for sub in ("platforms", "styles", "imageformats", "iconengines"):
    for root in plugin_roots:
        src = os.path.join(root, sub)
        if os.path.isdir(src) and not os.path.isdir(os.path.join(out, sub)):
            shutil.copytree(src, os.path.join(out, sub))
with open(os.path.join(out, "qt.conf"), "w") as f:
    f.write("[Paths]\nPlugins = .\n")


def find(dll):
    for d in search:
        p = os.path.join(d, dll)
        if os.path.exists(p):
            return p
    return None


# walk the import tables of every binary in the folder and copy what the env provides
seen = set()
todo = []
for root, _, files in os.walk(out):
    for f in files:
        if f.lower().endswith((".exe", ".dll")):
            todo.append(os.path.join(root, f))
while todo:
    path = todo.pop()
    try:
        pe = pefile.PE(path, fast_load=True)
        pe.parse_data_directories(directories=[pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_IMPORT"],
                                               pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT"]])
    except Exception as e:  # noqa: BLE001
        print("skip", path, e)
        continue
    names = []
    for attr in ("DIRECTORY_ENTRY_IMPORT", "DIRECTORY_ENTRY_DELAY_IMPORT"):
        for entry in getattr(pe, attr, []):
            names.append(entry.dll.decode("ascii", "ignore"))
    for n in names:
        key = n.lower()
        if key in seen:
            continue
        seen.add(key)
        if key.startswith("api-ms-") or key.startswith("ext-ms-"):
            continue
        if os.path.exists(os.path.join(out, n)):
            continue
        src = find(n)
        if src:
            shutil.copy2(src, out)
            todo.append(os.path.join(out, os.path.basename(src)))

total = sum(os.path.getsize(os.path.join(r, f)) for r, _, fs in os.walk(out) for f in fs)
print(f"packaged {len(os.listdir(out))} items, {total / 1e6:.1f} MB")

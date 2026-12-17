"""Build a LeviLauncher lip package (format 4) around release/BE-Matica.mcmod.

Players add the hosted zip's https URL as a package source once; LeviLauncher's "update" then
re-downloads it and installs a newer version, keeping their settings (preserve).
Usage: lip_package.py <BE-Matica.mcmod> <out.zip>
"""
import json, sys, tomllib, zipfile
from pathlib import Path

mcmod, out = Path(sys.argv[1]), Path(sys.argv[2])
manifest = json.loads(zipfile.ZipFile(mcmod).read("manifest.json"))
name, version = manifest["name"], manifest["version"]
lip = f'''format = 4
id = "projects.1mayer.com/lip/bematica"
version = "{version}"

[info]
name = "{name}"
description = "Litematica-style schematics for Minecraft Bedrock on Android."
tags = ["schematic", "native"]

[[variants.""]]
side = "client"
platform = "android-arm64"
preserve = ["mods/{name}/config/config.json"]
assets = [{{ type = "mcmod", src = "{mcmod.name}" }}]
'''
t = tomllib.loads(lip)  # self-check: valid TOML with the keys LeviLauncher's Manifest requires
assert t["format"] == 4 and t["variants"][""][0]["assets"][0]["type"] == "mcmod"
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
    z.writestr("lip.toml", lip)
    z.write(mcmod, mcmod.name)
print(f"Packed {out} ({name} {version}, {out.stat().st_size} bytes)")

#!/usr/bin/env python3
"""Identify a local UEFI snapshot, including nested repos and generated inputs."""
from hashlib import sha256
import json
import os
from pathlib import Path
import subprocess
import sys

root = Path(sys.argv[1]).resolve(strict=True)


def git(repo, *args):
    return subprocess.check_output(["git", "--no-optional-locks", "-C", repo, *args])


def fingerprint(path):
    return sha256(os.fsencode(path.readlink()) if path.is_symlink() else path.read_bytes()).hexdigest()


# Fingerprint file paths, modes and bytes, including ignored inputs such as BaseTools.
# Exclude Git admin data and the old build directory masked by the builder.
tree = sha256()
repos, inputs = {}, {}
count = 0
for folder, dirs, files in os.walk(root):
    directory = Path(folder)
    if ".git" in dirs or ".git" in files:
        changed = git(directory, "diff", "--name-only", "-z", "--ignore-submodules=all", "HEAD")
        extra = git(directory, "ls-files", "--others", "--exclude-standard", "-z")
        changes = {}
        for name in sorted(set((changed + extra).decode().split("\0"))):
            if name and not name.endswith("/"):
                path = directory / name
                changes[name] = fingerprint(path) if path.is_file() or path.is_symlink() else "deleted"
        repos[str(directory.relative_to(root))] = {
            "commit": git(directory, "rev-parse", "HEAD").decode().strip(), "working_files": changes}
    dirs[:] = sorted(d for d in dirs if d != ".git" and not (directory == root and d == "workspace"))
    for name in sorted(files + [d for d in dirs if (directory / d).is_symlink()]):
        if name == ".git":
            continue
        path = directory / name
        rel = path.relative_to(root).as_posix()
        value = fingerprint(path)
        tree.update(f"{path.lstat().st_mode:o} {value} {rel}\0".encode())
        count += 1
        if rel.startswith(("Common/edk2/BaseTools/Source/C/bin/", "GPLDrivers/Library/simple-init/build/")):
            inputs[rel] = value

print(json.dumps({
    "tree_sha256": tree.hexdigest(), "files": count, "repositories": repos,
    "submodule_status": git(root, "submodule", "status", "--recursive").decode().splitlines(),
    "generated_and_tool_inputs": inputs,
    "external_inputs_and_licenses_complete": False,
}, sort_keys=True, indent=2))

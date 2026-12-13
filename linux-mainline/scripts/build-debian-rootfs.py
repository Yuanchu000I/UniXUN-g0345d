#!/usr/bin/env python3
"""Fetch the locked official Debian arm64 OCI layer and build a RAM initramfs."""
from __future__ import annotations

import argparse
import copy
import gzip
import hashlib
import json
import os
import posixpath
import shutil
import stat
import subprocess
import tarfile
import tomllib
import urllib.parse
import urllib.request
from pathlib import Path, PurePosixPath

ROOT = Path(__file__).resolve().parent.parent
LOCK_PATH = ROOT / "debian/sources.lock"
ACCEPT_INDEX = ", ".join((
    "application/vnd.oci.image.index.v1+json",
    "application/vnd.docker.distribution.manifest.list.v2+json",
))
ACCEPT_MANIFEST = ", ".join((
    "application/vnd.oci.image.manifest.v1+json",
    "application/vnd.docker.distribution.manifest.v2+json",
))


def fail(message: str) -> None:
    raise SystemExit(message)


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def request_bytes(url: str, headers: dict[str, str] | None = None):
    request = urllib.request.Request(url, headers=headers or {}, method="GET")
    with urllib.request.urlopen(request, timeout=60) as response:
        return response.read(), response.headers


def verify_digest(data: bytes, expected: str, label: str) -> None:
    algorithm, separator, digest = expected.partition(":")
    if algorithm != "sha256" or not separator or sha256(data) != digest:
        fail(f"{label} digest mismatch")


def safe_archive_name(raw_name: str) -> bool:
    path = PurePosixPath(raw_name)
    return not path.is_absolute() and ".." not in path.parts


def extract_layer(layer_path: Path, rootfs: Path) -> None:
    def rootfs_filter(member: tarfile.TarInfo, destination: str):
        if member.issym() and member.linkname.startswith("/"):
            target = posixpath.normpath(member.linkname)
            if target == "/.." or target.startswith("/../"):
                fail(f"Absolute symlink escapes Debian rootfs: {member.name} -> {member.linkname}")
            member = copy.copy(member)
            member.linkname = posixpath.relpath(target.lstrip("/"), posixpath.dirname(member.name))
        return tarfile.data_filter(member, destination)

    with tarfile.open(layer_path, mode="r:gz") as archive:
        for member in archive.getmembers():
            if not safe_archive_name(member.name):
                fail(f"Unsafe OCI layer member: {member.name}")
            name = PurePosixPath(member.name)
            if any(part.startswith(".wh.") for part in name.parts):
                fail(f"Unexpected OCI whiteout in the single-layer Debian image: {member.name}")
            if not (member.isfile() or member.isdir() or member.issym() or member.islnk()):
                fail(f"Unsupported special file in Debian base layer: {member.name}")
        archive.extractall(rootfs, filter=rootfs_filter)


def cpio_write_entry(handle, inode: int, name: str, mode: int, data: bytes,
                     epoch: int, rdevmajor: int = 0, rdevminor: int = 0) -> int:
    encoded_name = name.encode("utf-8") + b"\0"
    fields = (inode, mode, 0, 0, 2 if stat.S_ISDIR(mode) else 1, epoch,
              len(data), 0, 0, rdevmajor, rdevminor, len(encoded_name), 0)
    handle.write(b"070701" + b"".join(f"{field:08x}".encode("ascii") for field in fields))
    handle.write(encoded_name)
    handle.write(b"\0" * (-handle.tell() % 4))
    handle.write(data)
    handle.write(b"\0" * (-handle.tell() % 4))
    return inode + 1


def rootfs_entries(rootfs: Path) -> list[Path]:
    entries: list[Path] = []
    for current, directories, files in os.walk(rootfs, topdown=True, followlinks=False):
        current_path = Path(current)
        directories.sort()
        for directory in list(directories):
            path = current_path / directory
            entries.append(path)
            if path.is_symlink():
                directories.remove(directory)
        entries.extend(current_path / name for name in sorted(files))
    return sorted(entries, key=lambda path: path.relative_to(rootfs).as_posix().encode("utf-8"))


def create_initramfs(rootfs: Path, initrd_path: Path, raw_path: Path, epoch: int) -> dict:
    rootfs.joinpath("dev").mkdir(mode=0o755, exist_ok=True)
    rootfs.joinpath("proc").mkdir(mode=0o755, exist_ok=True)
    rootfs.joinpath("sys").mkdir(mode=0o755, exist_ok=True)
    rootfs.joinpath("run").mkdir(mode=0o755, exist_ok=True)
    tmp_path = rootfs / "tmp"
    tmp_path.mkdir(mode=0o1777, exist_ok=True)
    tmp_path.chmod(0o1777)
    for name in ("console", "kmsg", "null"):
        path = rootfs / "dev" / name
        if path.exists() or path.is_symlink():
            if path.is_dir() and not path.is_symlink():
                fail(f"Cannot replace directory with device node: {path}")
            path.unlink()

    with raw_path.open("wb") as archive:
        inode = 1
        seen: set[str] = set()
        for path in rootfs_entries(rootfs):
            name = path.relative_to(rootfs).as_posix()
            if name in seen or not safe_archive_name(name):
                fail(f"Invalid or duplicate initramfs path: {name}")
            seen.add(name)
            mode = path.lstat().st_mode
            if stat.S_ISDIR(mode):
                data = b""
            elif stat.S_ISLNK(mode):
                data = os.readlink(path).encode("utf-8")
            elif stat.S_ISREG(mode):
                data = path.read_bytes()
            else:
                fail(f"Unsupported filesystem entry in Debian rootfs: {name}")
            inode = cpio_write_entry(archive, inode, name, mode, data, epoch)

        for name, mode, major, minor in (
            ("dev/console", stat.S_IFCHR | 0o600, 5, 1),
            ("dev/kmsg", stat.S_IFCHR | 0o600, 1, 11),
            ("dev/null", stat.S_IFCHR | 0o666, 1, 3),
        ):
            if name in seen:
                fail(f"Duplicate initramfs device node: {name}")
            cpio_write_entry(archive, inode, name, mode, b"", epoch, major, minor)
            inode += 1

        cpio_write_entry(archive, inode, "TRAILER!!!", 0, b"", epoch)
        archive.write(b"\0" * (-archive.tell() % 512))

    with raw_path.open("rb") as source, initrd_path.open("wb") as target:
        with gzip.GzipFile(filename="", mode="wb", compresslevel=9, fileobj=target, mtime=0) as compressed:
            shutil.copyfileobj(source, compressed, length=1024 * 1024)
    raw_bytes = raw_path.stat().st_size
    compressed_bytes = initrd_path.stat().st_size
    raw_digest = hashlib.sha256(raw_path.read_bytes()).hexdigest()
    initrd_digest = hashlib.sha256(initrd_path.read_bytes()).hexdigest()
    raw_path.unlink()
    return {"cpio_bytes": raw_bytes, "cpio_sha256": raw_digest,
            "gzip_bytes": compressed_bytes, "gzip_sha256": initrd_digest}


def main() -> None:
    if not hasattr(tarfile, "data_filter"):
        fail("Python 3.12+ (or patched 3.11 with tarfile.data_filter) is required")
    parser = argparse.ArgumentParser()
    parser.add_argument("--output-dir", type=Path, required=True)
    args = parser.parse_args()
    output = args.output_dir.resolve()
    rootfs = output / "rootfs"
    init = output / "init"
    layer_path = output / ".debian-layer.download"
    initrd_path = output / "debian-initrd.cpio.gz"
    raw_path = output / ".debian-initrd.cpio"
    record_path = output / "debian-rootfs-manifest.json"
    if any(path.exists() for path in (rootfs, init, layer_path, initrd_path, raw_path, record_path)):
        fail(f"Refusing to overwrite existing L002 output: {output}")
    output.mkdir(parents=True, exist_ok=True)
    lock = tomllib.loads(LOCK_PATH.read_text())
    source = lock["debian"]
    epoch = source["source_date_epoch"]

    token_url = "https://auth.docker.io/token?" + urllib.parse.urlencode({
        "service": "registry.docker.io",
        "scope": f"repository:{source['oci_repository']}:pull",
    })
    token_data, _ = request_bytes(token_url)
    token = json.loads(token_data)["token"]
    base = f"https://{source['oci_registry']}/v2/{source['oci_repository']}"
    auth = {"Authorization": f"Bearer {token}", "User-Agent": "g0345d-linux-debian-builder/1"}

    index_data, index_headers = request_bytes(
        f"{base}/manifests/{source['oci_tag']}", {**auth, "Accept": ACCEPT_INDEX})
    verify_digest(index_data, source["oci_index_digest"], "Debian OCI index")
    index_response_digest = index_headers.get("Docker-Content-Digest")
    if index_response_digest and index_response_digest != source["oci_index_digest"]:
        fail("Debian OCI index response digest header mismatch")
    index = json.loads(index_data)
    platforms = [item for item in index.get("manifests", [])
                 if item.get("platform", {}).get("os") == "linux"
                 and item.get("platform", {}).get("architecture") == "arm64"
                 and item.get("platform", {}).get("variant") == "v8"]
    if len(platforms) != 1 or platforms[0].get("digest") != source["oci_arm64_manifest_digest"]:
        fail("Debian OCI index does not resolve to the locked arm64/v8 manifest")

    manifest_data, manifest_headers = request_bytes(
        f"{base}/manifests/{source['oci_arm64_manifest_digest']}",
        {**auth, "Accept": ACCEPT_MANIFEST})
    verify_digest(manifest_data, source["oci_arm64_manifest_digest"], "Debian arm64 manifest")
    manifest_response_digest = manifest_headers.get("Docker-Content-Digest")
    if manifest_response_digest and manifest_response_digest != source["oci_arm64_manifest_digest"]:
        fail("Debian arm64 manifest response digest header mismatch")
    manifest = json.loads(manifest_data)
    if manifest.get("config", {}).get("digest") != source["oci_config_digest"]:
        fail("Debian OCI config digest differs from lock")
    layers = manifest.get("layers", [])
    if len(layers) != 1 or layers[0].get("digest") != source["oci_layer_digest"]:
        fail("Debian OCI layer digest differs from lock")
    if layers[0].get("size") != source["oci_layer_bytes"]:
        fail("Debian OCI layer size differs from lock")

    config_data, config_headers = request_bytes(f"{base}/blobs/{source['oci_config_digest']}", auth)
    verify_digest(config_data, source["oci_config_digest"], "Debian image config")
    config_response_digest = config_headers.get("Docker-Content-Digest")
    if config_response_digest and config_response_digest != source["oci_config_digest"]:
        fail("Debian config response digest header mismatch")
    image_config = json.loads(config_data)
    if image_config.get("architecture") != "arm64" or image_config.get("os") != "linux":
        fail("Debian OCI config is not linux/arm64")

    request = urllib.request.Request(f"{base}/blobs/{source['oci_layer_digest']}", headers=auth)
    digest = hashlib.sha256()
    byte_count = 0
    with urllib.request.urlopen(request, timeout=120) as response, layer_path.open("xb") as target:
        response_digest = response.headers.get("Docker-Content-Digest")
        if response_digest and response_digest != source["oci_layer_digest"]:
            fail("Debian layer response digest header mismatch")
        while True:
            chunk = response.read(1024 * 1024)
            if not chunk:
                break
            target.write(chunk)
            digest.update(chunk)
            byte_count += len(chunk)
    if digest.hexdigest() != source["oci_layer_digest"].partition(":")[2] or byte_count != source["oci_layer_bytes"]:
        fail("Debian OCI layer content digest or size mismatch")

    rootfs.mkdir()
    extract_layer(layer_path, rootfs)
    layer_path.unlink()
    version_path = rootfs / "etc/debian_version"
    bash_path = rootfs / "bin/bash"
    status_path = rootfs / "var/lib/dpkg/status"
    if not version_path.is_file() or not version_path.read_text().strip().startswith(source["version"]):
        fail("Extracted rootfs does not identify the locked Debian release")
    if not bash_path.is_file() or not status_path.is_file():
        fail("Debian rootfs is missing bash or dpkg status")

    compiler = os.environ.get("CROSS_COMPILE", "aarch64-linux-gnu-") + "gcc"
    subprocess.run([
        compiler, "-static", "-Os", "-Wall", "-Wextra", "-Werror", "-fno-ident",
        f"-ffile-prefix-map={ROOT}=.", "-Wl,--build-id=none", "-o", str(init),
        str(ROOT / "debian/init.c"),
    ], check=True)
    if init.read_bytes()[:6] != b"\x7fELF\x02\x01":
        fail("Built /init is not a little-endian ELF64 executable")
    shutil.copyfile(init, rootfs / "init")
    (rootfs / "init").chmod(0o755)
    for path in rootfs.rglob("*"):
        try:
            os.utime(path, (epoch, epoch), follow_symlinks=False)
        except (NotImplementedError, PermissionError):
            pass
    os.utime(rootfs, (epoch, epoch))

    archive = create_initramfs(rootfs, initrd_path, raw_path, epoch)
    package_names = []
    for paragraph in status_path.read_text(errors="replace").split("\n\n"):
        fields = dict(line.split(": ", 1) for line in paragraph.splitlines() if ": " in line)
        if fields.get("Status") == "install ok installed" and fields.get("Package"):
            package_names.append(fields["Package"])
    rootfs_bytes = sum(path.stat().st_size for path in rootfs.rglob("*") if path.is_file())
    record = {
        "schema": 1,
        "distribution": "Debian GNU/Linux",
        "suite": source["suite"],
        "version": version_path.read_text().strip(),
        "architecture": "arm64",
        "oci": {key: source[key] for key in (
            "oci_tag", "oci_index_digest", "oci_arm64_manifest_digest",
            "oci_config_digest", "oci_layer_digest", "oci_layer_bytes")},
        "rootfs_bytes": rootfs_bytes,
        "initramfs": archive,
        "init": {"sha256": hashlib.sha256(init.read_bytes()).hexdigest(), "bytes": init.stat().st_size},
        "installed_packages": sorted(package_names),
        "storage_mounts": False,
        "network_enabled": False,
        "pid1": "/init Bash supervisor; interactive /bin/bash child",
        "init_system": "custom RAM-only launcher; systemd was not tested",
    }
    record_path.write_text(json.dumps(record, indent=2, sort_keys=True) + "\n")
    print(f"Debian {record['version']} arm64 rootfs: {rootfs_bytes} bytes")
    print(f"Debian initramfs: {archive['gzip_bytes']} bytes; SHA-256 {archive['gzip_sha256']}")
    print(f"Installed Debian packages: {len(package_names)}")
    print("No device operations performed")


if __name__ == "__main__":
    main()

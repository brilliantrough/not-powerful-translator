#!/usr/bin/env python3
"""Minimal Qt 6.12.0 SDK installer for CI/dev machines (Windows MSVC x64 & Linux gcc_64)."""

from __future__ import annotations

import argparse
import hashlib
import pathlib
import shutil
import tempfile
import urllib.request

import py7zr

QT_VER_PREFIX = "6.12.0-0-202609280346"

ARCHIVES = {
    "windows": (
        "online/qtsdkrepository/windows_x86/desktop/qt6_6120/qt6_6120_msvc2022_64",
        [
            ("", f"qt.qt6.6120.win64_msvc2022_64/{QT_VER_PREFIX}qtbase-Windows-Windows_11_24H2-MSVC2022-Windows-Windows_11_24H2-X86_64.7z"),
            ("", f"qt.qt6.6120.win64_msvc2022_64/{QT_VER_PREFIX}qtsvg-Windows-Windows_11_24H2-MSVC2022-Windows-Windows_11_24H2-X86_64.7z"),
            ("", f"qt.qt6.6120.win64_msvc2022_64/{QT_VER_PREFIX}qttools-Windows-Windows_11_24H2-MSVC2022-Windows-Windows_11_24H2-X86_64.7z"),
            ("", f"qt.qt6.6120.addons.qtimageformats.win64_msvc2022_64/{QT_VER_PREFIX}qtimageformats-Windows-Windows_11_24H2-MSVC2022-Windows-Windows_11_24H2-X86_64.7z"),
        ],
    ),
    "linux": (
        "online/qtsdkrepository/linux_x64/desktop/qt6_6120/qt6_6120",
        [
            ("", f"qt.qt6.6120.linux_gcc_64/{QT_VER_PREFIX}qtbase-Linux-RHEL_9_6-GCC-Linux-RHEL_9_6-X86_64.7z"),
            ("", f"qt.qt6.6120.linux_gcc_64/{QT_VER_PREFIX}qtsvg-Linux-RHEL_9_6-GCC-Linux-RHEL_9_6-X86_64.7z"),
            ("", f"qt.qt6.6120.linux_gcc_64/{QT_VER_PREFIX}qtwayland-Linux-RHEL_9_6-GCC-Linux-RHEL_9_6-X86_64.7z"),
            ("lib", f"qt.qt6.6120.linux_gcc_64/{QT_VER_PREFIX}icu-linux-Rhel8.6-x86_64.7z"),
            ("", f"qt.qt6.6120.addons.qtimageformats.linux_gcc_64/{QT_VER_PREFIX}qtimageformats-Linux-RHEL_9_6-GCC-Linux-RHEL_9_6-X86_64.7z"),
        ],
    ),
}


def download_and_verify(url: str, dest_file: pathlib.Path, timeout: int = 120) -> None:
    sha1_url = url + ".sha1"
    with urllib.request.urlopen(sha1_url, timeout=30) as resp:
        expected_sha1 = resp.read().decode("utf-8").strip().split()[0].lower()
    if len(expected_sha1) != 40:
        raise RuntimeError(f"Invalid SHA-1 from {sha1_url}: {expected_sha1!r}")

    hasher = hashlib.sha1()
    with urllib.request.urlopen(url, timeout=timeout) as resp, dest_file.open("wb") as out:
        while True:
            chunk = resp.read(256 * 1024)
            if not chunk:
                break
            out.write(chunk)
            hasher.update(chunk)

    actual_sha1 = hasher.hexdigest().lower()
    if actual_sha1 != expected_sha1:
        raise RuntimeError(f"SHA-1 mismatch for {dest_file.name}: {actual_sha1} != {expected_sha1}")


def main() -> int:
    parser = argparse.ArgumentParser(description="Install minimal Qt 6.12.0 SDK")
    parser.add_argument("--platform", choices=("windows", "linux"), required=True)
    parser.add_argument("--dest", required=True, help="Target Qt prefix directory (e.g. C:/Qt/6.12.0/msvc2022_64)")
    parser.add_argument("--mirror", default="https://download.qt.io", help="Base Qt mirror URL")
    args = parser.parse_args()

    dest = pathlib.Path(args.dest).resolve()
    dest.mkdir(parents=True, exist_ok=True)
    subpath, items = ARCHIVES[args.platform]
    mirror = args.mirror.rstrip("/")

    with tempfile.TemporaryDirectory() as tmp:
        for subdir, rel in items:
            url = f"{mirror}/{subpath}/{rel}"
            fname = rel.rsplit("/", 1)[-1]
            out_path = pathlib.Path(tmp) / fname
            target_dir = dest / subdir if subdir else dest
            target_dir.mkdir(parents=True, exist_ok=True)
            print(f"Downloading & verifying {fname} ...", flush=True)
            download_and_verify(url, out_path)
            print(f"Extracting {fname} ({out_path.stat().st_size // 1048576} MB) -> {target_dir} ...", flush=True)
            with py7zr.SevenZipFile(out_path, "r") as zf:
                zf.extractall(path=target_dir)
            out_path.unlink(missing_ok=True)

    # Handle archives that extract nested 6.12.0/<arch>/... instead of flat bin/lib
    cmake_cfg = dest / "lib" / "cmake" / "Qt6" / "Qt6Config.cmake"
    if not cmake_cfg.is_file():
        nested = list(dest.glob("6.12.0/*/lib/cmake/Qt6/Qt6Config.cmake"))
        if nested:
            nested_root = nested[0].parents[3]
            for child in list(nested_root.iterdir()):
                target = dest / child.name
                if child.is_dir():
                    shutil.copytree(child, target, symlinks=True, dirs_exist_ok=True)
                else:
                    shutil.copy2(child, target)
            shutil.rmtree(dest / "6.12.0", ignore_errors=True)

    (dest / "bin").mkdir(parents=True, exist_ok=True)
    (dest / "bin" / "qt.conf").write_text("[Paths]\nPrefix=..\n", encoding="utf-8")
    if not cmake_cfg.is_file():
        raise RuntimeError(f"Expected {cmake_cfg} after extraction")
    if args.platform == "linux" and not (dest / "lib" / "libicui18n.so.73").exists():
        raise RuntimeError(f"Expected {dest / 'lib' / 'libicui18n.so.73'} after ICU extraction")
    print(f"Qt 6.12.0 ({args.platform}) ready at {dest}", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

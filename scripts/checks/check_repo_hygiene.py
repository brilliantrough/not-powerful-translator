"""检查 Git 索引卫生（禁止跟踪凭据、日志、生成物与本地开发资料）和仓库软链有效性。"""

from __future__ import annotations

import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

FORBIDDEN_INDEX_BASENAMES = {
    "log.txt",
    "mainwindow_ui.py",
    "icon_rc.py",
    "resources_rc.py",
    "aqtinstall.log",
}
FORBIDDEN_INDEX_ROOT_FILES = {
    "AGENTS.md",
}
FORBIDDEN_INDEX_PREFIXES = (
    "docs/",
    "screenshot_image/",
    ".venv/",
    "apps/python/.venv/",
    "build/",
    ".cortexkit/",
    ".pi/",
)
SYMLINK_SKIP_DIRS = {".git", ".venv", "build", "docs", "__pycache__"}


def _git_indexed_files(root: Path) -> list[str]:
    env = {k: v for k, v in os.environ.items() if not k.startswith("GIT_")}
    raw = subprocess.check_output(
        ["git", "ls-files", "--stage", "-z"], cwd=root, env=env
    ).decode("utf-8", errors="surrogateescape")
    indexed: set[str] = set()
    for record in raw.split("\0"):
        if not record:
            continue
        meta, name = record.split("\t", 1)
        mode, _, stage = meta.split()
        if stage == "0" and mode in {"100644", "100755", "120000"}:
            indexed.add(name)
    ita = subprocess.check_output(
        ["git", "diff", "--ita-invisible-in-index", "--diff-filter=A", "--name-only", "-z", "--"],
        cwd=root,
        env=env,
    ).decode("utf-8", errors="surrogateescape")
    for name in ita.split("\0"):
        if name:
            indexed.discard(name)
    return sorted(indexed)


def _check_git_index(root: Path) -> list[str]:
    if not (root / ".git").exists():
        return []
    errors: list[str] = []
    for rel in _git_indexed_files(root):
        name = Path(rel).name
        if name == "settings.json" or name.startswith("settings.json."):
            errors.append(f"{rel}: 真实配置文件禁止进入 Git 索引，请执行 `git rm --cached` 保留本地文件。")
        elif rel in FORBIDDEN_INDEX_ROOT_FILES:
            errors.append(f"{rel}: 按 DEC-MEMORY-001 属于本地开发资料，禁止进入 Git 索引。")
        elif name in FORBIDDEN_INDEX_BASENAMES:
            errors.append(f"{rel}: 属于生成物或运行日志，禁止进入 Git 索引。")
        elif any(rel.startswith(prefix) for prefix in FORBIDDEN_INDEX_PREFIXES):
            errors.append(f"{rel}: 属于本地资料、虚拟环境、构建产物或截图目录，禁止进入 Git 索引。")
    return errors


def _check_symlinks(root: Path) -> list[str]:
    errors: list[str] = []
    resolved_root = root.resolve()
    for dirpath, dirnames, filenames in os.walk(root, followlinks=False):
        cur = Path(dirpath)
        dirnames[:] = [d for d in dirnames if d not in SYMLINK_SKIP_DIRS]
        for entry in list(dirnames) + filenames:
            path = cur / entry
            if not path.is_symlink():
                continue
            rel = path.relative_to(root).as_posix()
            if not path.exists():
                errors.append(f"{rel}: 存在悬空软链，请清理或替换为仓库内文件。")
                continue
            target = path.resolve()
            if not target.is_relative_to(resolved_root):
                errors.append(
                    f"{rel}: 软链指向仓库外部路径（{target}），迁移或换机后会失效，请改用本地副本或配置路径。"
                )
    return errors


def check_repo(root: Path = ROOT) -> list[str]:
    errors: list[str] = []
    errors.extend(_check_git_index(root))
    errors.extend(_check_symlinks(root))
    return errors


def main() -> int:
    root = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else ROOT
    errors = check_repo(root)
    if errors:
        for err in errors:
            print(err, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

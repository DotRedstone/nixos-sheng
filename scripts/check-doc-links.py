#!/usr/bin/env python3
"""离线检查 Git 跟踪的 Markdown 中的相对文件、图片与章节链接。"""

import os
import posixpath
import re
import subprocess
from pathlib import Path
from urllib.parse import unquote, urlsplit


# 覆盖仓库使用的行内链接、图片与引用定义。保留标签中的代码，跳过代码示例。
LINK = re.compile(r'(?:\]\(\s*|^ {0,3}\[[^\]]+\]:\s*)(?:<([^>]+)>|((?:[^\s()]+|\([^()]*\))+))')
HEADING = re.compile(r"^ {0,3}#{1,6}\s+(.+?)\s*$")


def parse(path):
    anchors, links = set(), []
    fence = None
    for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if fence:
            if fence.fullmatch(line):
                fence = None
            continue
        if opening := re.match(r"^ {0,3}(`{3,}|~{3,})", line):
            marker = opening[1]
            fence = re.compile(rf" {{0,3}}{marker[0]}{{{len(marker)},}}\s*")
            continue
        if heading := HEADING.match(line):
            title = re.sub(r"\s+#+$", "", heading[1])
            base = re.sub(r"[^\w -]", "", title.lower()).replace(" ", "-")
            slug = base
            suffix = 0
            while slug in anchors:
                suffix += 1
                slug = f"{base}-{suffix}"
            anchors.add(slug)
        line = re.sub(r"(`+).+?\1", "", line)
        for match in LINK.finditer(line):
            links.append((number, match[1] or match[2]))
    return anchors, links


def main():
    os.chdir(Path(__file__).resolve().parents[1])
    # 只认可版本库里的目标，避免本机 out/ 或未跟踪文件掩盖发布后的断链。
    tracked = subprocess.check_output(["git", "ls-files", "-z"]).decode().split("\0")
    files = {Path(name) for name in tracked if name and Path(name).is_file()}
    directories = {parent for path in files for parent in path.parents}
    docs = {path: parse(path) for path in sorted(files) if path.suffix.lower() == ".md"}
    checked = errors = 0
    for path, (_, links) in docs.items():
        for number, link in links:
            url = urlsplit(link)
            if url.scheme or url.netloc:
                continue
            checked += 1
            dest = unquote(url.path)
            target = Path(posixpath.normpath(path.parent / dest)) if dest else path
            if target not in files and target not in directories:
                reason = "目标不存在或未跟踪"
            elif target in docs and url.fragment and unquote(url.fragment) not in docs[target][0]:
                reason = "章节不存在"
            else:
                continue
            print(f"{path}:{number}: {reason} {link}")
            errors += 1
    print(f"Markdown 文件 {len(docs)}，本地链接 {checked}，错误 {errors}")
    return int(errors != 0)


if __name__ == "__main__":
    raise SystemExit(main())

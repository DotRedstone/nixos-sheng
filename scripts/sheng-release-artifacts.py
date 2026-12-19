#!/usr/bin/env python3
"""用独立签收记录校验 Actions 运行、附件 ZIP 和缩容前的原始镜像。"""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile


NAMES = {
    "boot": "sheng-mobile-nixos-boot",
    "minimal": "nixos-sheng-rootfs-mobileRootfsImage",
    "gnome": "nixos-sheng-rootfs-mobileRootfsImageGnome",
}
IDS = ("run_id", "run_attempt", "artifact_id")
HASHES = ("sha256", "artifact_sha256")


def require(condition, message):
    if not condition:
        raise ValueError(message)


def unique_fields(pairs):
    obj = dict(pairs)
    require(len(obj) == len(pairs), "duplicate JSON key")
    return obj


def validate_record(record, role):
    require(isinstance(record, dict) and set(record) == set(IDS + HASHES),
            f"{role}: incomplete approval")
    for key in IDS:
        require(type(record[key]) is int and record[key] > 0, f"{role}: invalid {key}")
    for key in HASHES:
        require(isinstance(record[key], str) and re.fullmatch("[0-9a-f]{64}", record[key]),
                f"{role}: invalid {key}")


def approval():
    raw = os.environ.get("SHENG_RELEASE_APPROVAL")
    require(raw, "missing SHENG_RELEASE_APPROVAL")
    data = json.loads(raw, object_pairs_hook=unique_fields)
    require(isinstance(data, dict) and set(data) == {"tag", "sha", "username", "image_size", *NAMES},
            "expected tag, sha, username, image_size and three approved builds")
    require(data["tag"] == os.environ["RELEASE_TAG"] and data["sha"] == os.environ["GITHUB_SHA"],
            "approval tag or source SHA mismatch")
    require(re.fullmatch(r"[a-z_][a-z0-9_-]{0,31}", data["username"]) and data["username"] != "root",
            "invalid approved test username")
    require(re.fullmatch(r"auto|[0-9]+([KkMGTPEZY](B|iB)?)?", data["image_size"]),
            "invalid approved image_size")
    for role in NAMES:
        validate_record(data[role], role)
    for key in ("run_id", "artifact_id"):
        require(len({data[role][key] for role in NAMES}) == 3, f"duplicate {key}")
    return data


def api(path, **kwargs):
    endpoint = f"repos/{os.environ['GITHUB_REPOSITORY']}/actions/{path}"
    return subprocess.run(["gh", "api", endpoint], check=True, **kwargs)


def check_remote(data, role):
    record = data[role]
    run_id, attempt, artifact_id = (record[key] for key in IDS)
    workflow = "kernel.yml" if role == "boot" else "nixos-rootfs.yml"
    run = json.loads(api(f"runs/{run_id}", stdout=subprocess.PIPE).stdout)
    require(run["id"] == run_id and run["run_attempt"] == attempt
            and run["head_sha"] == data["sha"] and run["status"] == "completed"
            and run["conclusion"] == "success" and run["event"] == "workflow_dispatch"
            and run["path"].split("@")[0] == f".github/workflows/{workflow}",
            f"{role}: approved run changed, failed or rerun")
    artifact = json.loads(api(f"artifacts/{artifact_id}", stdout=subprocess.PIPE).stdout)
    require(artifact["id"] == artifact_id and artifact["expired"] is False
            and artifact["name"] == NAMES[role] and artifact["workflow_run"]["id"] == run_id
            and artifact["workflow_run"]["head_sha"] == data["sha"]
            and artifact["digest"] == "sha256:" + record["artifact_sha256"],
            f"{role}: approved artifact expired, replaced or mismatched")


def download(data, role, directory):
    record = data[role]
    check_remote(data, role)
    directory.mkdir()
    # 只按不可变 ID 取包。先验证传输摘要，再释放单层文件，避免同名重跑和路径覆盖。
    with tempfile.TemporaryFile() as archive:
        api(f"artifacts/{record['artifact_id']}/zip", stdout=archive)
        archive.seek(0)
        require(hashlib.file_digest(archive, "sha256").hexdigest() == record["artifact_sha256"],
                f"{role}: artifact ZIP SHA-256 mismatch")
        with zipfile.ZipFile(archive) as package:
            for item in package.infolist():
                require(re.fullmatch(r"[a-zA-Z0-9][a-zA-Z0-9._+-]*", item.filename),
                        f"{role}: unexpected artifact path")
                with package.open(item) as src, (directory / item.filename).open("xb") as dst:
                    shutil.copyfileobj(src, dst, 1024 * 1024)

    images = list(directory.glob("*.img"))
    require(len(images) == 1, f"{role}: expected one image")
    image = images[0]
    if role == "boot":
        require(image.name == "boot_sheng_nixos.img", "unexpected boot image")
    else:
        require(image.name.startswith(f"nixos-sheng-{role}-"), f"{role}: wrong image variant")
        config = json.loads((directory / "rootfs.build.json").read_text(), object_pairs_hook=unique_fields)
        require(config == {"username": data["username"], "image_size": data["image_size"],
                           "rootfs_flake_attr": NAMES[role].removeprefix("nixos-sheng-rootfs-"),
                           "run_id": record["run_id"], "run_attempt": record["run_attempt"]},
                f"{role}: rootfs configuration or attempt mismatch")
    with image.open("rb") as src:
        require(hashlib.file_digest(src, "sha256").hexdigest() == record["sha256"],
                f"{role}: original image SHA-256 mismatch")


def summary(role):
    checksum = Path("out/kernel/boot.sha256" if role == "boot" else "out/rootfs.sha256")
    record = {"run_id": int(os.environ["GITHUB_RUN_ID"]), "run_attempt": int(os.environ["GITHUB_RUN_ATTEMPT"]),
              "artifact_id": int(os.environ["ARTIFACT_ID"]), "sha256": checksum.read_text().split()[0],
              "artifact_sha256": os.environ["ARTIFACT_DIGEST"].removeprefix("sha256:")}
    validate_record(record, role)
    print(f"#### {role} · {os.environ['GITHUB_SHA']}\n\n```json")
    print(json.dumps({role: record}, indent=2))
    print("```")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("summary", "check", "download"))
    parser.add_argument("role", nargs="?", choices=NAMES)
    args = parser.parse_args()
    if args.action == "check":
        data = approval()
        for role in NAMES:
            check_remote(data, role)
        return
    if not args.role:
        parser.error("role required")
    if args.action == "summary":
        summary(args.role)
        return

    data = approval()
    folder = "boot" if args.role == "boot" else "rootfs-" + args.role
    download(data, args.role, Path("release-artifacts") / folder)
    # 保留既有来源字段，另记审批时的附件身份和缩容前摘要。
    prefix = "boot" if args.role == "boot" else f"{args.role}_rootfs"
    for key, value in data[args.role].items():
        label = "run" if key == "run_id" else key
        print(f"{prefix}_{label}={value}")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, KeyError, TypeError, OSError, zipfile.BadZipFile, subprocess.CalledProcessError) as error:
        sys.exit(f"Release artifact check failed: {error}")

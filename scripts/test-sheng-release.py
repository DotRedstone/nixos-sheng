#!/usr/bin/env python3
"""离线运行实际发布尾段，用临时 Git 仓库和合成的 Actions API 响应验证签收门禁。"""

import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
from textwrap import dedent
import unittest
import zipfile


ROOT = Path(__file__).resolve().parents[1]
WORKFLOW = (ROOT / ".github/workflows/publish-release.yml").read_text()
PUBLISH = dedent(WORKFLOW.split("      - name: Create Combined Release\n")[1].split("        run: |\n")[1])
TAG = "v1.2.3"
ATTRS = {"boot": None, "minimal": "mobileRootfsImage", "gnome": "mobileRootfsImageGnome"}


class ReleaseTests(unittest.TestCase):
    def setUp(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        (self.root / "scripts").symlink_to(ROOT / "scripts")
        self.env = dict(PATH=f"{self.root}:{os.environ['PATH']}", HOME=tmp.name,
                        GIT_CONFIG_NOSYSTEM="1", GIT_ALLOW_PROTOCOL="file",
                        GITHUB_REF=f"refs/tags/{TAG}", GITHUB_EVENT_NAME="push", GITHUB_RUN_ATTEMPT="1",
                        GITHUB_REPOSITORY="fixture/project", RELEASE_TAG=TAG, KERNEL_VERSION="7.3.0")
        self.call("git", "init", "-q")
        self.call("git", "config", "user.name", "Fixture")
        self.call("git", "config", "user.email", "fixture@example.invalid")
        self.call("git", "remote", "add", "origin", ".")
        for msg in ("old", "approved"):
            self.call("git", "commit", "--allow-empty", "-qm", msg)
        self.sha = self.call("git", "rev-parse", "HEAD").strip()
        self.env.update(GITHUB_SHA=self.sha, RELEASE_SHA=self.sha)
        gh = self.root / "gh"
        gh.write_text("""#!/usr/bin/env bash
set -eu
echo "$*" >> calls
case "$*" in
  "api repos/fixture/project/actions/artifacts/"*/zip) cat "$(dirname "$2").zip" ;;
  "api repos/fixture/project/actions/"*) cat "$2" ;;
  "api --method POST repos/fixture/project/git/refs "*) git tag "$RELEASE_TAG" "$GITHUB_SHA" ;;
  "release create "*) echo "$*" > published ;;
  *) exit 99 ;;
esac
""")
        gh.chmod(0o755)
        self.api = self.root / "repos/fixture/project/actions"
        (self.api / "runs").mkdir(parents=True)
        (self.api / "artifacts").mkdir()
        self.data = dict(tag=TAG, sha=self.sha, username="tester", image_size="auto")
        for i, role in enumerate(ATTRS):
            self.data[role] = self.candidate(role, 101 + 10 * i)

    def call(self, *cmd, fail=False, **env):
        result = subprocess.run(cmd, cwd=self.root, env={**self.env, **env}, text=True, capture_output=True)
        self.assertEqual(result.returncode != 0, fail, (cmd, result.stderr))
        return result.stderr if fail else result.stdout

    def artifact(self, *args, **kwargs):
        return self.call(sys.executable, "scripts/sheng-release-artifacts.py", *args,
                         SHENG_RELEASE_APPROVAL=json.dumps(self.data), **kwargs)

    def candidate(self, role, run_id, content=b"image", **config):
        artifact_id = run_id + 100
        attr = ATTRS[role]
        name = f"nixos-sheng-rootfs-{attr}" if attr else "sheng-mobile-nixos-boot"
        workflow = "nixos-rootfs.yml" if attr else "kernel.yml"
        run = dict(id=run_id, run_attempt=1, head_sha=self.sha, status="completed", conclusion="success",
                   event="workflow_dispatch", path=f".github/workflows/{workflow}")
        (self.api / f"runs/{run_id}").write_text(json.dumps(run))
        metadata = self.api / f"artifacts/{artifact_id}"
        # API 的 /zip 与元数据同名，使用单独的文件保存二进制响应。
        archive = self.api / f"artifacts/{artifact_id}.zip"
        image = f"nixos-sheng-{role}-1.img" if attr else "boot_sheng_nixos.img"
        digest = hashlib.sha256(content).hexdigest()
        with zipfile.ZipFile(archive, "w") as package:
            package.writestr(image, content)
            package.writestr("rootfs.sha256" if attr else "boot.sha256", f"{digest}  {image}\n")
            if attr:
                build = dict(username="tester", image_size="auto", rootfs_flake_attr=attr,
                             run_id=run_id, run_attempt=1)
                package.writestr("rootfs.build.json", json.dumps({**build, **config}))
        checksum = hashlib.sha256(archive.read_bytes()).hexdigest()
        metadata.write_text(json.dumps(dict(id=artifact_id, expired=False, name=name, digest="sha256:" + checksum,
                                            workflow_run=dict(id=run_id, head_sha=self.sha))))
        return dict(run_id=run_id, run_attempt=1, artifact_id=artifact_id, sha256=digest, artifact_sha256=checksum)

    def test_tag_revoked_or_moved_before_publish(self):
        self.assertIn("github.event.deleted == false", WORKFLOW)
        self.call("git", "tag", TAG)
        self.call("bash", "scripts/sheng-release-tag.sh", "verify")
        self.call("git", "tag", "-d", TAG)
        self.assertIn("missing", self.call("bash", "-c", PUBLISH, fail=True))
        self.call("git", "tag", "-a", TAG, "-m", "moved", "HEAD^")
        self.assertIn("no longer points", self.call("bash", "-c", PUBLISH, fail=True))
        self.assertFalse((self.root / "calls").exists())

    def test_annotated_and_lightweight_tags(self):
        for args in ([], ["-a", "-m", "annotated"]):
            self.call("git", "tag", *args, TAG)
            self.call("bash", "-c", PUBLISH)
            command = (self.root / "published").read_text()
            self.assertIn("--verify-tag", command)
            self.assertNotIn("--target", command)
            self.assertNotIn("--prerelease", command)
            (self.root / "published").unlink()
            self.call("git", "tag", "-d", TAG)

    def test_prerelease_tag_sets_flag(self):
        rc_tag = "v0.4.0-rc.1"
        self.call("git", "tag", rc_tag)
        self.call("bash", "-c", PUBLISH, RELEASE_TAG=rc_tag, GITHUB_REF=f"refs/tags/{rc_tag}")
        command = (self.root / "published").read_text()
        self.assertIn("--verify-tag", command)
        self.assertIn("--prerelease", command)
        self.call("git", "tag", "-d", rc_tag)

    def test_creation_is_manual_and_create_only(self):
        cmd = ("bash", "scripts/sheng-release-tag.sh", "create")
        env = dict(GITHUB_EVENT_NAME="workflow_dispatch", GITHUB_REF="refs/heads/sheng", CREATE_TAG_ONLY="true")
        for flag in (dict(GITHUB_EVENT_NAME="push"), dict(GITHUB_RUN_ATTEMPT="2"),
                     dict(GITHUB_REF="refs/heads/other"), dict(CREATE_TAG_ONLY="false")):
            self.call(*cmd, fail=True, **{**env, **flag})
        self.assertFalse((self.root / "calls").exists())
        self.call(*cmd, **env)
        self.call(*cmd, fail=True, **env)
        self.assertFalse((self.root / "published").exists())

    def test_candidate_summary_round_trip(self):
        (self.root / "out/kernel").mkdir(parents=True)
        for role in ATTRS:
            record = self.data[role]
            path = "out/kernel/boot.sha256" if role == "boot" else "out/rootfs.sha256"
            (self.root / path).write_text(record["sha256"] + "  original.img\n")
            summary = self.call(sys.executable, "scripts/sheng-release-artifacts.py", "summary", role,
                                GITHUB_RUN_ID=str(record["run_id"]), ARTIFACT_ID=str(record["artifact_id"]),
                                ARTIFACT_DIGEST=record["artifact_sha256"])
            self.assertEqual(json.loads(summary.split("```json")[1].split("```")[0]), {role: record})

    def test_only_approved_ids_even_with_newer_same_sha(self):
        self.candidate("boot", 102, content=b"unapproved")
        self.artifact("check")
        (self.root / "release-artifacts").mkdir()
        for role in ATTRS:
            self.assertIn(f"artifact_id={self.data[role]['artifact_id']}", self.artifact("download", role))
        self.assertNotIn("runs/102", (self.root / "calls").read_text())
        self.assertEqual((self.root / "release-artifacts/boot/boot_sheng_nixos.img").read_bytes(), b"image")
        (self.api / "artifacts/201").unlink()
        self.artifact("check", fail=True)

    def test_missing_or_mismatched_approval(self):
        self.assertIn("missing SHENG_RELEASE_APPROVAL",
                      self.call(sys.executable, "scripts/sheng-release-artifacts.py", "check", fail=True))
        for key in ("tag", "sha", *ATTRS):
            value = self.data.pop(key)
            self.artifact("check", fail=True)
            self.data[key] = value
        for key in self.data["minimal"].copy():
            value = self.data["minimal"].pop(key)
            self.artifact("check", fail=True)
            self.data["minimal"][key] = value
        self.data["sha"] = "f" * 40
        self.assertIn("mismatch", self.artifact("check", fail=True))

    def test_rerun_expiry_or_replacement(self):
        for path, changes in [("runs/101", {"run_attempt": 2}), ("runs/101", {"head_sha": "a" * 40}),
                              ("artifacts/201", {"id": 202}), ("artifacts/201", {"expired": True}),
                              ("artifacts/201", {"workflow_run": {"id": 102, "head_sha": self.sha}})]:
            with self.subTest(changes=changes):
                file = self.api / path
                original = file.read_text()
                file.write_text(json.dumps({**json.loads(original), **changes}))
                self.artifact("check", fail=True)
                file.write_text(original)

    def test_zip_and_original_image_have_separate_digests(self):
        (self.root / "release-artifacts").mkdir()
        (self.api / "artifacts/201.zip").write_bytes(b"replaced")
        self.assertIn("ZIP SHA-256", self.artifact("download", "boot", fail=True))
        replacement = self.candidate("gnome", 121, content=b"rebuilt with a new password hash")
        self.data["gnome"]["artifact_sha256"] = replacement["artifact_sha256"]
        self.assertIn("original image", self.artifact("download", "gnome", fail=True))

    def test_mixed_rootfs_configuration_despite_matching_digests(self):
        (self.root / "release-artifacts").mkdir()
        for changes in [dict(username="other"), dict(image_size="12G"), dict(rootfs_flake_attr=ATTRS["minimal"])]:
            with self.subTest(changes=changes):
                self.data["gnome"] = self.candidate("gnome", 121, **changes)
                self.assertIn("configuration", self.artifact("download", "gnome", fail=True))
                folder = self.root / "release-artifacts/rootfs-gnome"
                for file in folder.iterdir():
                    file.unlink()
                folder.rmdir()


if __name__ == "__main__":
    unittest.main()

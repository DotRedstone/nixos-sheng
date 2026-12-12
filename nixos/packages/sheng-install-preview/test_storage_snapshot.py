import io
import json
import subprocess
import tempfile
import unittest
from dataclasses import replace
from pathlib import Path
from unittest.mock import patch

import storage_snapshot
from plan import PlanError, parse_plan
from storage_snapshot import main, observation_view, preflight_view, probe

DISK = "/dev/sdz"
PARTITIONS = ("/dev/sdz1", "/dev/sdz2")
BOOT_ID = "11111111-1111-4111-8111-111111111111"
TABLE_UUID = "22222222-2222-4222-8222-222222222222"
PART_UUIDS = ("33333333-3333-4333-8333-333333333333", "44444444-4444-4444-8444-444444444444")
GIB = 1 << 30
MIB = 1 << 20


def fixture():
    first = 4 * MIB // 512
    second = 48 * GIB // 512
    rows = [
        {"path": DISK, "pkname": None, "type": "disk", "size": 64 * GIB, "start": None,
         "maj:min": "65:144", "log-sec": 4096, "pttype": "gpt", "ptuuid": TABLE_UUID, "model": "Example 4Kn disk"},
        {"path": PARTITIONS[0], "pkname": "sdz", "type": "part", "size": 36 * GIB, "start": first,
         "maj:min": "65:145", "partuuid": PART_UUIDS[0], "partlabel": "Example data", "parttype": None},
        {"path": PARTITIONS[1], "pkname": "sdz", "type": "part", "size": 16 * GIB - 4 * MIB, "start": second,
         "maj:min": "65:146", "partuuid": PART_UUIDS[1], "partlabel": "linux", "parttype": None},
    ]
    geometry = {
        p["path"]: (p["maj:min"], p["size"], p["start"], p["partuuid"], p["partlabel"]) for p in rows[1:]
    }
    kernel = (BOOT_ID, 42, ("65:144", 64 * GIB), 4096, geometry)
    return rows, kernel


def mock_lsblk(rows):
    result = subprocess.CompletedProcess([], 0, stdout=json.dumps({"blockdevices": rows}).encode())
    return patch.object(storage_snapshot.subprocess, "run", return_value=result)


def write_fixture_view(path):
    """通过实际 CLI 入口生成用于 GTK 验收的合成快照。"""
    rows, kernel = fixture()
    with path.open("w") as output, patch("sys.stdout", output), mock_lsblk(rows), patch.object(
        storage_snapshot, "kernel_attributes", return_value=kernel
    ):
        main(["--disk", DISK])


class StorageSnapshotTest(unittest.TestCase):
    def test_cli_geometry_and_identity(self):
        with tempfile.TemporaryDirectory() as root:
            path = Path(root) / "observation.json"
            write_fixture_view(path)
            plan = parse_plan(path.read_bytes())
        self.assertEqual(plan.source, "observation")
        self.assertEqual(plan.size, 64 * GIB)
        self.assertEqual(plan.identity, {"path": DISK, "major_minor": "65:144", "boot_id": BOOT_ID,
                                         "diskseq": 42, "table_uuid": TABLE_UUID})
        self.assertEqual([r.kind for r in plan.regions], ["unknown", "allocated", "free", "allocated", "unknown"])
        self.assertEqual((plan.regions[1].start, plan.regions[1].size), (4 * MIB, 36 * GIB))
        self.assertEqual(plan.regions[3].start, 48 * GIB)
        self.assertEqual(plan.regions[3].identity["partuuid"], PART_UUIDS[1])
        self.assertFalse(any(r.effect for r in plan.regions))

    def test_reads_kernel_geometry(self):
        rows, kernel = fixture()
        with tempfile.TemporaryDirectory() as root:
            base = Path(root)
            disk = base / "sdz"
            (disk / "queue").mkdir(parents=True)
            (disk / "queue/logical_block_size").write_text("4096\n")
            (disk / "diskseq").write_text("42\n")
            (base / "boot_id").write_text(BOOT_ID + "\n")
            for index, row in enumerate(rows):
                node = disk / Path(row["path"]).name if index else disk
                if index:
                    node.mkdir()
                    (node / "partition").write_text(f"{index}\n")
                    (node / "start").write_text(f"{row['start']}\n")
                    (node / "uevent").write_text(f"DISKSEQ=42\nPARTUUID={row['partuuid']}\nPARTNAME={row['partlabel']}\n")
                (node / "dev").write_text(f"{row['maj:min']}\n")
                (node / "size").write_text(f"{row['size'] // 512}\n")
            with patch.object(storage_snapshot, "SYS_BLOCK", base), patch.object(storage_snapshot, "BOOT_ID", base / "boot_id"):
                self.assertEqual(storage_snapshot.kernel_attributes("sdz"), kernel)

    def test_unreliable_geometry_is_rejected(self):
        def overlap(rows, geometry):
            rows[2]["start"] = 16 * GIB // 512
            major, size, _, uuid, name = geometry[PARTITIONS[1]]
            geometry[PARTITIONS[1]] = (major, size, rows[2]["start"], uuid, name)

        cases = {
            "duplicate_disk": lambda rows, _: rows.append(rows[0].copy()),
            "duplicate_partition": lambda rows, _: rows.append(rows[1].copy()),
            "duplicate_device_number": lambda rows, _: rows.append(dict(rows[1], path="/dev/sdy1", pkname="sdy")),
            "unknown_capacity": lambda rows, _: rows[0].update(size=None),
            "missing_partition": lambda rows, _: rows.pop(),
            "wrong_offset": lambda rows, _: rows[1].update(start=1),
            "stale_metadata": lambda rows, _: rows[1].update(partlabel="Other data"),
            "wrong_sector_size": lambda rows, _: rows[0].update({"log-sec": 512}),
            "overlap": overlap,
        }
        for name, mutate in cases.items():
            with self.subTest(name=name):
                rows, kernel = fixture()
                mutate(rows, kernel[-1])
                with mock_lsblk(rows), patch.object(storage_snapshot, "kernel_attributes", return_value=kernel):
                    with self.assertRaises(PlanError):
                        observation_view(probe(DISK))

    def test_hotplug_or_metadata_change_during_capture(self):
        rows, kernel = fixture()
        boot_id, seq, disk, sector, geometry = kernel
        with mock_lsblk(rows), patch.object(storage_snapshot, "kernel_attributes", side_effect=[
            kernel, (boot_id, seq + 1, disk, sector, geometry)
        ]):
            with self.assertRaisesRegex(PlanError, "changed during"):
                probe(DISK)
        with patch.object(storage_snapshot, "lsblk_rows", side_effect=[rows, [dict(rows[0], ptuuid=None), *rows[1:]]]), \
                patch.object(storage_snapshot, "kernel_attributes", return_value=kernel):
            with self.assertRaisesRegex(PlanError, "changed during"):
                probe(DISK)

    def test_missing_gpt_metadata_keeps_all_gaps_unknown(self):
        rows, kernel = fixture()
        rows[0].update(pttype=None, ptuuid=None)
        with mock_lsblk(rows), patch.object(storage_snapshot, "kernel_attributes", return_value=kernel):
            plan = parse_plan(observation_view(probe(DISK)))
        self.assertEqual([r.kind for r in plan.regions], ["unknown", "allocated", "unknown", "allocated", "unknown"])

    def test_preflight_requires_the_same_layout_and_explicit_protection(self):
        rows, kernel = fixture()
        with mock_lsblk(rows), patch.object(storage_snapshot, "kernel_attributes", return_value=kernel):
            current = probe(DISK)
        approved = preflight_view(current, current, protected=[PARTITIONS[0]], replacements=[PARTITIONS[1]])
        plan = parse_plan(approved)
        self.assertEqual(plan.source, "backend")
        self.assertEqual(plan.regions[1].kind, "protected")
        self.assertEqual((plan.regions[3].kind, plan.regions[3].effect), ("linux", "replace"))
        for layout, protected, replacements in (
            (replace(current, identity=replace(current.identity, diskseq=43)), [], [PARTITIONS[1]]),
            (replace(current, partitions=()), [], [PARTITIONS[1]]),
            (current, [PARTITIONS[1]], [PARTITIONS[1]]),
            (current, [], [PARTITIONS[1], PARTITIONS[1]]),
            (current, [], ["linux"]),
        ):
            with self.subTest(protected=protected, replacements=replacements):
                with self.assertRaises(PlanError):
                    preflight_view(current, layout, protected=protected, replacements=replacements)

    def test_failed_cli_writes_no_json(self):
        stderr = io.StringIO()
        with patch("sys.stderr", stderr), patch("sys.stdout", io.StringIO()) as output:
            with self.assertRaises(SystemExit) as error:
                main(["--disk", "/dev/disk/by-id/example"])
            self.assertEqual(error.exception.code, 1)
            self.assertEqual(output.getvalue(), "")

    def test_view_rejects_forged_observation_effect_or_duplicate_identity(self):
        rows, kernel = fixture()
        with mock_lsblk(rows), patch.object(storage_snapshot, "kernel_attributes", return_value=kernel):
            data = observation_view(probe(DISK))
        for changes in ({"kind": "linux", "effect": "replace"}, {"kind": "protected"},
                        {"identity": {"path": PARTITIONS[1], "major_minor": "65:146", "partuuid": PART_UUIDS[0]}}):
            view = json.loads(data)
            view["regions"][3].update(changes)
            with self.assertRaises(PlanError):
                parse_plan(json.dumps(view).encode())

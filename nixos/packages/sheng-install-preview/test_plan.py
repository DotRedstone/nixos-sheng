import json
import os
import tempfile
import unittest
from pathlib import Path

from plan import MAX_BYTES, PlanError, load_plan, parse_plan

SAMPLE = Path(__file__).with_name("sample.json")


class PlanTest(unittest.TestCase):
    def test_sample(self):
        plan = load_plan(SAMPLE)
        self.assertEqual(plan.source, "synthetic")
        self.assertEqual(plan.size, 256 << 30)
        self.assertEqual([region.label for region in plan.regions if region.effect], ["linux"])
        self.assertIn("linux-live", [region.label for region in plan.regions if region.kind == "protected"])
        self.assertEqual(sum(region.size for region in plan.regions if region.kind == "free"), 32 << 30)

    def test_backend_plan_can_report_no_changes(self):
        data = json.loads(SAMPLE.read_bytes())
        data["source"] = "backend"
        data["regions"][7].pop("effect")
        plan = parse_plan(json.dumps(data).encode())
        self.assertEqual(plan.source, "backend")
        self.assertFalse(any(region.effect for region in plan.regions))

    def test_invalid_structure(self):
        cases = {
            "version": lambda data: data.update(version=2),
            "boolean_version": lambda data: data.update(version=True),
            "source": lambda data: data.update(source="unknown"),
            "noninteger_size": lambda data: data["disk"].update(size_bytes=True),
            "commands": lambda data: data.update(commands=["example"]),
            "empty": lambda data: data["regions"].clear(),
            "gap": lambda data: data["regions"][1].update(start_bytes=1048577),
            "overlap": lambda data: data["regions"][1].update(start_bytes=1048575),
            "empty_region": lambda data: data["regions"][1].update(size_bytes=0),
            "incomplete": lambda data: data["regions"].pop(),
            "outside_disk": lambda data: data["disk"].update(size_bytes=data["disk"]["size_bytes"] - 1),
            "protected_effect": lambda data: data["regions"][4].update(effect="replace"),
            "free_effect": lambda data: data["regions"][8].update(effect="replace"),
            "unsupported_effect": lambda data: data["regions"][7].update(effect="resize"),
            "null_effect": lambda data: data["regions"][7].update(effect=None),
            "wrong_kind_type": lambda data: data["regions"][7].update(kind={}),
            "invisible_label": lambda data: data["regions"][7].update(label="linux\u202e"),
        }
        for name, mutate in cases.items():
            with self.subTest(name=name):
                data = json.loads(SAMPLE.read_bytes())
                mutate(data)
                with self.assertRaises(PlanError):
                    parse_plan(json.dumps(data).encode())

    def test_invalid_encoding_and_duplicate_keys(self):
        for data in (b"{", b"\xff", b'{"version":1,"version":1}', b" " * (MAX_BYTES + 1)):
            with self.assertRaises(PlanError):
                parse_plan(data)

    def test_reject_special_and_missing_files(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "link").symlink_to(SAMPLE.resolve())
            os.mkfifo(root / "fifo")
            for path in (root, root / "link", root / "fifo", root / "missing"):
                with self.assertRaises(PlanError):
                    load_plan(path)


if __name__ == "__main__":
    unittest.main()

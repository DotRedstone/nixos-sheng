"""在隔离的图形会话中检查 GTK 是否正确呈现导出的磁盘快照。"""

import argparse
import tempfile
from pathlib import Path

from preview import GLib, Gtk, Preview
from test_storage_snapshot import PART_UUIDS, write_fixture_view


def descendants(widget):
    yield widget
    child = widget.get_first_child()
    while child is not None:
        yield from descendants(child)
        child = child.get_next_sibling()


def check(app, synthetic):
    widgets = list(descendants(app.window))
    labels = {widget.get_label() for widget in widgets if isinstance(widget, Gtk.Label)}
    expected = {"Disk snapshot · Read-only", "Observed disk", "Disk regions"}
    if synthetic:
        expected.update({
            "Example 4Kn disk", "Example data", f"PARTUUID {PART_UUIDS[0]}",
            "Offset 4,194,304 · Length 38,654,705,664 bytes",
            "52 GiB occupied · 12 GiB unallocated · 8 MiB unverified",
        })
    missing = expected - labels
    if missing or "Proposed changes" in labels or not app.window.get_mapped():
        raise AssertionError(f"Unexpected GTK observation view, missing labels: {sorted(missing)}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--snapshot", type=Path, help="check an existing snapshot instead of generating a fixture")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as root:
        path = args.snapshot or Path(root) / "snapshot.json"
        if args.snapshot is None:
            write_fixture_view(path)
        app = Preview(path)
        result = []

        def check_view():
            try:
                check(app, synthetic=args.snapshot is None)
                result.append(True)
            finally:
                app.quit()
            return GLib.SOURCE_REMOVE

        app.connect("activate", lambda _: GLib.idle_add(check_view))
        status = app.run([])
        return status or int(not result)


if __name__ == "__main__":
    raise SystemExit(main())

"""Sheng Live 的原生只读安装计划窗口。"""

import argparse
from pathlib import Path

import gi

gi.require_versions(
    {"Adw": "1", "Gdk": "4.0", "Graphene": "1.0", "Gsk": "4.0", "Gtk": "4.0", "Pango": "1.0"}
)
from gi.repository import Adw, Gdk, Gio, GLib, Graphene, Gsk, Gtk, Pango

from plan import PlanError, load_plan

ASSETS = Path(__file__).resolve().parent
APP_ID = "io.github.DotRedstone.ShengInstallPreview"
REGION_STYLES = {
    "protected": ("Protected", "changes-prevent-symbolic", "#536baf"),
    "linux": ("Linux", "drive-harddisk-symbolic", "#6c4ca7"),
    "allocated": ("Allocated", "drive-harddisk-symbolic", "#687a8d"),
    "free": ("Unallocated", "list-add-symbolic", "#4f9e9a"),
    "reserved": ("Reserved", "document-properties-symbolic", "#878787"),
    "unknown": ("Unverified", "dialog-question-symbolic", "#97928a"),
    "replace": ("Affected Linux", "dialog-warning-symbolic", "#d88634"),
}


def capacity(size):
    for unit, scale in (("TiB", 1 << 40), ("GiB", 1 << 30), ("MiB", 1 << 20), ("KiB", 1 << 10)):
        if size >= scale:
            value = f"{size / scale:.2f}".rstrip("0").rstrip(".")
            return f"{value} {unit}"
    return f"{size} B"


def column(spacing=0):
    return Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=spacing)


def label(text, *classes):
    widget = Gtk.Label(label=text, xalign=0, wrap=True, wrap_mode=Pango.WrapMode.WORD_CHAR)
    for name in classes:
        widget.add_css_class(name)
    return widget


def icon(name, size):
    return Gtk.Image(icon_name=name, pixel_size=size)


def button(text, callback, suggested=False):
    widget = Gtk.Button(label=text, height_request=44)
    if suggested:
        widget.add_css_class("suggested-action")
    widget.connect("clicked", callback)
    return widget


class DiskMap(Gtk.Widget):
    def __init__(self, plan):
        super().__init__(height_request=22, accessible_role=Gtk.AccessibleRole.IMG)
        self.plan = plan
        self.update_property(
            [Gtk.AccessibleProperty.LABEL],
            ["Disk layout in byte order. The regions below list all sizes and effects."],
        )

    def do_snapshot(self, snapshot):
        width, height = self.get_width(), self.get_height()
        bounds = Graphene.Rect()
        bounds.init(0, 0, width, height)
        clip = Gsk.RoundedRect()
        clip.init_from_rect(bounds, 7)
        snapshot.push_rounded_clip(clip)
        for region in self.plan.regions:
            start = width * region.start / self.plan.size
            end = width * (region.start + region.size) / self.plan.size
            color = Gdk.RGBA()
            color.parse(REGION_STYLES[region.effect or region.kind][2])
            rect = Graphene.Rect()
            rect.init(start, 0, end - start, height)
            snapshot.append_color(color, rect)
        snapshot.pop()


def region_row(region, effect=False, exact=False):
    kind = region.effect or region.kind
    description, symbol, _ = REGION_STYLES[kind]
    row = Gtk.Box(spacing=12)
    row.add_css_class("region-row")
    mark = icon(symbol, 18)
    mark.add_css_class(f"region-{kind}")
    row.append(mark)
    detail = column(3)
    detail.set_hexpand(True)
    detail.append(label(region.label, "region-title"))
    if effect:
        description = "Replace existing contents"
    detail.append(label(f"{description} · {capacity(region.size)}", "dim-label", "caption"))
    if exact:
        detail.append(label(f"Offset {region.start:,} · Length {region.size:,} bytes", "dim-label", "caption"))
    if region.identity:
        identity = region.identity
        detail.append(label(f"{identity['path']} ({identity['major_minor']})", "dim-label", "caption"))
        if identity["partuuid"]:
            detail.append(label(f"PARTUUID {identity['partuuid']}", "dim-label", "caption"))
    row.append(detail)
    return row


class Preview(Adw.Application):
    def __init__(self, initial_path):
        super().__init__(application_id=APP_ID, flags=Gio.ApplicationFlags.NON_UNIQUE)
        self.initial_path = initial_path
        self.window = None

    def do_activate(self):
        if self.window is None:
            css = Gtk.CssProvider()
            css.load_from_path(str(ASSETS / "style.css"))
            Gtk.StyleContext.add_provider_for_display(
                Gdk.Display.get_default(), css, Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION
            )
            self.window = Adw.ApplicationWindow(
                application=self, title="Install Plan", default_width=740, default_height=820
            )
            view = Adw.ToolbarView()
            header = Adw.HeaderBar()
            open_button = Gtk.Button(icon_name="document-open-symbolic", width_request=44, height_request=44)
            open_button.set_tooltip_text("Open plan file")
            open_button.update_property([Gtk.AccessibleProperty.LABEL], ["Open plan file"])
            open_button.connect("clicked", self.open_plan)
            header.pack_start(open_button)
            view.add_top_bar(header)
            self.scroller = Gtk.ScrolledWindow(hscrollbar_policy=Gtk.PolicyType.NEVER)
            view.set_content(self.scroller)
            self.window.set_content(view)
            action = Gio.SimpleAction.new("open-plan", None)
            action.connect("activate", self.open_plan)
            self.add_action(action)
            self.set_accels_for_action("app.open-plan", ["<Primary>o"])
            self.show_plan(self.initial_path)
        self.window.present()

    def open_plan(self, *_):
        dialog = Gtk.FileDialog(title="Open install plan", modal=True)
        dialog.open(self.window, None, self.opened)

    def opened(self, dialog, result):
        try:
            path = dialog.open_finish(result).get_path()
        except GLib.Error as error:
            if error.matches(Gtk.dialog_error_quark(), Gtk.DialogError.DISMISSED):
                return
            self.show_plan(error="The plan file picker could not be opened.")
            return
        if path is None:
            self.show_plan(error="Choose a local, regular JSON file.")
        else:
            self.show_plan(Path(path))

    def show_plan(self, path=None, *, error=None):
        plan = None
        if path is not None:
            try:
                plan = load_plan(path)
            except PlanError as failure:
                error = str(failure)

        body = column(23)
        body.set_margin_top(27)
        body.set_margin_bottom(32)
        body.set_margin_start(20)
        body.set_margin_end(20)
        clamp = Adw.Clamp(maximum_size=684, tightening_threshold=500, child=body)
        self.scroller.set_child(clamp)
        self.scroller.get_vadjustment().set_value(0)

        hero = column(7)
        title = Gtk.Box(spacing=11)
        mark = icon("drive-harddisk-symbolic", 23)
        mark.set_valign(Gtk.Align.CENTER)
        mark.add_css_class("hero-icon")
        title.append(mark)
        title.append(label("Install plan preview", "preview-title"))
        hero.append(title)
        hero.append(label("Inspect disk layouts and installation plans.", "dim-label"))
        body.append(hero)

        if plan is None:
            self.show_status(body, error)
            return
        self.show_layout(body, plan)

    def show_status(self, body, error):
        status = column(12)
        status.add_css_class("card")
        status.add_css_class("content-card")
        status.append(label("Plan rejected" if error else "No plan loaded", "title-2"))
        if error:
            status.append(label(error, "error"))
        status.append(label("Open a plan file or view a synthetic sample.", "dim-label"))
        status.append(label("No installation actions are available.", "dim-label"))
        actions = column(8)
        actions.set_halign(Gtk.Align.START)
        actions.append(button("Open plan…", self.open_plan, suggested=True))
        actions.append(button("View sample", lambda _: self.show_plan(ASSETS / "sample.json")))
        status.append(actions)
        body.append(status)

    def show_layout(self, body, plan):
        is_sample = plan.source == "synthetic"
        is_observation = plan.source == "observation"
        notice = column(4)
        notice.add_css_class("preview-notice")
        if is_sample:
            notice.add_css_class("sample")
        heading, message = {
            "synthetic": ("Synthetic sample", "This example contains no device data."),
            "observation": ("Disk snapshot · Read-only", "Captured layout only. Protection and proposed changes require installer preflight."),
            "backend": ("Imported plan · Read-only", "The target disk requires independent verification."),
        }[plan.source]
        notice.append(label(heading, "heading"))
        notice.append(label(message))
        body.append(notice)

        storage = column(12)
        storage.add_css_class("card")
        storage.add_css_class("content-card")
        storage.append(label("Observed disk" if is_observation else "Target disk", "heading"))
        disk = column(3)
        disk.append(label(plan.model, "title-2"))
        headline = f"{capacity(plan.size)} total"
        if not plan.identity or plan.disk != plan.identity["path"]:
            headline = f"{plan.disk} · {headline}"
        disk.append(label(headline, "dim-label"))
        if plan.identity:
            identity = plan.identity
            disk.append(label(
                f"{identity['path']} ({identity['major_minor']}) · {plan.size:,} bytes", "dim-label", "caption"
            ))
            if identity["table_uuid"]:
                disk.append(label(f"Partition table ID {identity['table_uuid']}", "dim-label", "caption"))
        storage.append(disk)
        storage.append(DiskMap(plan))
        free = sum(region.size for region in plan.regions if region.kind == "free")
        unknown = sum(region.size for region in plan.regions if region.kind == "unknown")
        summary = f"{capacity(plan.size - free - unknown)} occupied · {capacity(free)} unallocated"
        if unknown:
            summary += f" · {capacity(unknown)} unverified"
        storage.append(label(summary, "dim-label", "caption"))
        body.append(storage)

        if not is_observation:
            effects = [region for region in plan.regions if region.effect]
            affected = column(8)
            affected.append(label("Proposed changes", "title-3"))
            if effects:
                affected.append(self.rows(effects, effect=True))
            else:
                affected.append(label("This plan lists no affected regions.", "dim-label"))
            body.append(affected)

        regions = column(8)
        regions.append(label("Disk regions", "title-3"))
        regions.append(self.rows(plan.regions, exact=bool(plan.identity)))
        body.append(regions)

    @staticmethod
    def rows(regions, effect=False, exact=False):
        group = column()
        group.add_css_class("card")
        for index, region in enumerate(regions):
            if index:
                group.append(Gtk.Separator())
            group.append(region_row(region, effect, exact))
        return group


def main():
    parser = argparse.ArgumentParser(description="Show a read-only Sheng installation plan.")
    source = parser.add_mutually_exclusive_group()
    source.add_argument("--plan", type=Path, help="open a local version 1 JSON plan")
    source.add_argument("--sample", action="store_true", help="open the bundled synthetic sample")
    args = parser.parse_args()
    path = ASSETS / "sample.json" if args.sample else args.plan
    return Preview(path).run([])


if __name__ == "__main__":
    raise SystemExit(main())

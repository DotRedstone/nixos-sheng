"""只读探测块设备，并将已经核对的布局投影为 GTK 预览。"""

import argparse
import json
import re
import subprocess
import sys
from dataclasses import asdict, dataclass
from pathlib import Path

from plan import DEVICE_PATH, UUID, PlanError, byte_count, label, parse_plan, unique_object

COLUMNS = "PATH,PKNAME,TYPE,SIZE,START,MAJ:MIN,LOG-SEC,PTTYPE,PTUUID,PARTUUID,PARTLABEL,PARTTYPE,MODEL"
SYS_BLOCK = Path("/sys/class/block")
BOOT_ID = Path("/proc/sys/kernel/random/boot_id")


@dataclass(frozen=True)
class DiskIdentity:
    path: str
    major_minor: str
    boot_id: str
    diskseq: int
    table_uuid: str | None


@dataclass(frozen=True)
class PartitionIdentity:
    path: str
    major_minor: str
    partuuid: str | None


@dataclass(frozen=True)
class Partition:
    identity: PartitionIdentity
    start: int
    size: int
    label: str
    type: str | None


@dataclass(frozen=True)
class Snapshot:
    identity: DiskIdentity
    model: str
    size: int
    logical_sector: int
    table_type: str | None
    partitions: tuple[Partition, ...]


def kernel_attributes(disk_name):
    disk = SYS_BLOCK / disk_name

    def read(path, attribute):
        return (path / attribute).read_text().strip()

    def geometry(path):
        return (read(path, "dev"), int(read(path, "size")) * 512)

    # diskseq 区分同一次启动中复用设备名和设备号的两块磁盘。
    sequence = int(read(disk, "diskseq"))
    children = {}
    for path in disk.iterdir():
        if (path / "partition").exists():
            uevent = dict(line.split("=", 1) for line in read(path, "uevent").splitlines())
            if int(uevent.get("DISKSEQ", sequence)) != sequence:
                raise PlanError("A partition changed during the block device scan.")
            children[f"/dev/{path.name}"] = (
                *geometry(path), int(read(path, "start")), uevent.get("PARTUUID"), uevent.get("PARTNAME")
            )
    return (
        BOOT_ID.read_text().strip(), sequence, geometry(disk),
        int(read(disk, "queue/logical_block_size")), children,
    )


def lsblk_rows():
    # 只读 sysfs 和 udev 属性，权限不足时保留未知值。
    result = subprocess.run(
        ["lsblk", "--list", "--json", "--bytes", "--properties-by", "udev,none", "--output", COLUMNS],
        check=True, capture_output=True, timeout=10,
    )
    rows = json.loads(result.stdout, object_pairs_hook=unique_object)["blockdevices"]
    if not isinstance(rows, list) or any(not isinstance(row, dict) for row in rows):
        raise PlanError("The lsblk response does not contain a block device list.")
    return rows


def same_property(kernel, udev):
    if kernel is not None and udev is not None and kernel != udev:
        raise PlanError("Kernel and udev partition properties disagree.")
    return kernel if kernel is not None else udev


def valid_gpt_uuid(value):
    return value is not None and bool(re.fullmatch(UUID, value)) and int(value.replace("-", ""), 16) != 0


def normalize(path, rows, kernel):
    matches = [row for row in rows if row["path"] == path]
    if len(matches) != 1 or matches[0]["type"] != "disk" or matches[0]["pkname"] is not None:
        raise PlanError("The requested path must identify exactly one whole disk.")
    disk = matches[0]
    boot_id, diskseq, disk_geometry, logical_sector, partition_geometry = kernel
    size = byte_count(disk["size"], 1)
    sector = byte_count(disk["log-sec"], 512)
    if (
        sector & (sector - 1) or size % sector or sector != logical_sector
        or (disk["maj:min"], size) != disk_geometry
    ):
        raise PlanError("The disk capacity or sector size is inconsistent.")
    disk_name = Path(path).name
    partitions = []
    seen = set()
    for row in rows:
        if row["type"] != "part" or row["pkname"] != disk_name:
            continue
        part_path = row["path"]
        if part_path in seen or part_path not in partition_geometry:
            raise PlanError("The partition inventory contains a duplicate or unmatched device.")
        seen.add(part_path)
        sectors = byte_count(row["start"], 1)
        length = byte_count(row["size"], 1)
        major_minor, kernel_size, kernel_start, kernel_uuid, kernel_name = partition_geometry[part_path]
        if (row["maj:min"], length, sectors) != (major_minor, kernel_size, kernel_start):
            raise PlanError("The kernel and lsblk partition extents disagree.")
        start = sectors * 512
        if start % sector or length % sector or start + length > size:
            raise PlanError("A partition is misaligned or outside the disk.")
        partuuid = same_property(
            kernel_uuid.lower() if kernel_uuid else None,
            label(row["partuuid"]).lower() if row["partuuid"] is not None else None,
        )
        if disk["pttype"] == "gpt" and partuuid is not None and not valid_gpt_uuid(partuuid):
            raise PlanError("The partition identifier disagrees with the detected GPT layout.")
        name = same_property(kernel_name or None, row["partlabel"] or None)
        part_type = label(row["parttype"]).lower() if row["parttype"] is not None else None
        identity = PartitionIdentity(part_path, major_minor, partuuid)
        partitions.append(Partition(identity, start, length, label(name) if name else part_path, part_type))
    if seen != partition_geometry.keys():
        raise PlanError("The kernel and lsblk partition inventories disagree.")

    # 检查整份清单，防止设备号或路径和另一条记录发生冲突。
    identities = {entry.identity.path: entry.identity.major_minor for entry in partitions}
    identities[path] = disk["maj:min"]
    device_numbers = set(identities.values())
    matching_rows = sum(row["path"] in identities or row["maj:min"] in device_numbers for row in rows)
    if matching_rows != len(identities):
        raise PlanError("The block device scan contains duplicate identities.")
    table_uuid = label(disk["ptuuid"]).lower() if disk["ptuuid"] is not None else None
    if disk["pttype"] == "gpt" and table_uuid is not None and not valid_gpt_uuid(table_uuid):
        raise PlanError("The disk identifier disagrees with the detected GPT layout.")
    identity = DiskIdentity(path, disk["maj:min"], boot_id, diskseq, table_uuid)
    model = label(disk["model"].strip()) if disk["model"] and disk["model"].strip() else "Block device"
    return Snapshot(identity, model, size, sector, disk["pttype"], tuple(sorted(partitions, key=lambda p: p.start)))


def probe(path):
    if not re.fullmatch(DEVICE_PATH, path):
        raise PlanError("Use the canonical disk device path, for example /dev/sda.")
    try:
        disk_name = Path(path).name
        before = kernel_attributes(disk_name)
        first = normalize(path, lsblk_rows(), before)
        second = normalize(path, lsblk_rows(), before)
        if before != kernel_attributes(disk_name) or first != second:
            raise PlanError("The disk changed during the scan. Probe it again.")
        return first
    except PlanError:
        raise
    except (OSError, subprocess.SubprocessError, KeyError, ValueError, TypeError, RecursionError) as error:
        raise PlanError("The disk could not be read consistently with lsblk and sysfs.") from error


def _render(snapshot, source, protected=frozenset(), replacements=frozenset()):
    regions = []

    def add_region(name, start, end, kind, **details):
        regions.append({"label": name, "start_bytes": start, "size_bytes": end - start, "kind": kind, **details})

    end = 0
    for partition in snapshot.partitions:
        if partition.start < end:
            raise PlanError("The observed partitions overlap.")
        if partition.start > end:
            if end and snapshot.table_type == "gpt":
                add_region("Between GPT partitions", end, partition.start, "free")
            else:
                add_region("Unverified space", end, partition.start, "unknown")
        end = partition.start + partition.size
        # 保护与替换项目由安装后端决定，分区标签仅用于显示。
        path = partition.identity.path
        kind = "protected" if path in protected else "allocated"
        details = {"identity": asdict(partition.identity)}
        if path in replacements:
            kind = "linux"
            details["effect"] = "replace"
        add_region(partition.label, partition.start, end, kind, **details)
    if end < snapshot.size:
        add_region("Unverified space", end, snapshot.size, "unknown")

    view = {
        "version": 1,
        "source": source,
        "disk": {"model": snapshot.model, "label": snapshot.identity.path,
                 "size_bytes": snapshot.size, "identity": asdict(snapshot.identity)},
        "regions": regions,
    }
    data = json.dumps(view, ensure_ascii=False, indent=2).encode("utf-8") + b"\n"
    parse_plan(data)
    return data


def observation_view(snapshot):
    return _render(snapshot, "observation")


def preflight_view(observed, approved, *, protected, replacements):
    """由安装后端传入已预检布局及其保护、替换决定，返回展示用 JSON。"""
    if approved != observed or observed.table_type != "gpt" or not observed.partitions:
        raise PlanError("The backend preflight does not match an observed GPT layout.")
    uuids = [p.identity.partuuid for p in observed.partitions]
    uuids.append(observed.identity.table_uuid)
    if not all(map(valid_gpt_uuid, uuids)):
        raise PlanError("The backend layout requires known GPT disk and partition UUIDs.")
    paths = {p.identity.path for p in observed.partitions}
    protected_list, replacement_list = tuple(protected), tuple(replacements)
    protected, replacements = set(protected_list), set(replacement_list)
    if len(protected) != len(protected_list) or len(replacements) != len(replacement_list):
        raise PlanError("The preflight lists a partition more than once.")
    if not (protected | replacements) <= paths or protected & replacements:
        raise PlanError("The preflight refers to an unknown partition or replaces a protected one.")
    return _render(observed, "backend", protected, replacements)


def main(argv=None):
    parser = argparse.ArgumentParser(description="Export a read-only disk observation as Sheng preview JSON.")
    parser.add_argument("--disk", required=True, help="canonical whole-disk path, for example /dev/sda")
    args = parser.parse_args(argv)
    try:
        data = observation_view(probe(args.disk))
    except PlanError as error:
        parser.exit(1, f"{parser.prog}: {error}\n")
    sys.stdout.buffer.write(data)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

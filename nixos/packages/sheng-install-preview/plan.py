"""读取只用于呈现的安装计划版本 1。"""

import json
import os
import re
import stat
import unicodedata
from dataclasses import dataclass
from pathlib import Path

MAX_BYTES = 128 * 1024
MAX_REGIONS = 256
REGION_KINDS = {"protected", "linux", "allocated", "free", "reserved", "unknown"}
DEVICE_PATH = r"/dev/[a-zA-Z0-9][a-zA-Z0-9_.!-]*"
DEVICE_NUMBER = r"(?:0|[1-9][0-9]*):(?:0|[1-9][0-9]*)"
UUID = r"[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}"


class PlanError(ValueError):
    pass


@dataclass(frozen=True)
class Region:
    label: str
    start: int
    size: int
    kind: str
    effect: str | None
    identity: dict | None = None


@dataclass(frozen=True)
class Plan:
    source: str
    model: str
    disk: str
    size: int
    regions: tuple[Region, ...]
    identity: dict | None = None


def unique_object(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise PlanError("The JSON contains a duplicate field.")
        result[key] = value
    return result


def fields(value, required, optional=()):
    required = set(required)
    if not isinstance(value, dict) or not required <= value.keys() <= required.union(optional):
        raise PlanError("The plan contains missing or unknown fields.")
    return value


def label(value):
    if (
        not isinstance(value, str)
        or not 1 <= len(value) <= 80
        or value != value.strip()
        or any(unicodedata.category(char).startswith("C") for char in value)
    ):
        raise PlanError("A disk or region label is invalid.")
    return value


def byte_count(value, minimum):
    if type(value) is not int or not minimum <= value <= (1 << 63) - 1:
        raise PlanError("A byte range contains an invalid number.")
    return value


def device_identity(value, *, disk):
    extra = ("boot_id", "diskseq", "table_uuid") if disk else ("partuuid",)
    fields(value, ("path", "major_minor", *extra))
    if not re.fullmatch(DEVICE_PATH, label(value["path"])) or not re.fullmatch(
        DEVICE_NUMBER, label(value["major_minor"])
    ):
        raise PlanError("A block device identity is invalid.")
    if disk:
        if not re.fullmatch(UUID, label(value["boot_id"])):
            raise PlanError("The kernel boot ID is invalid.")
        byte_count(value["diskseq"], 1)
    uuid = value["table_uuid" if disk else "partuuid"]
    if uuid is not None:
        label(uuid)
    return value


def parse_plan(data):
    if len(data) > MAX_BYTES:
        raise PlanError("The plan exceeds the 128 KiB size limit.")
    try:
        raw = json.loads(data.decode("utf-8"), object_pairs_hook=unique_object)
    except PlanError:
        raise
    except (ValueError, RecursionError) as error:
        raise PlanError("The plan is not valid UTF-8 JSON.") from error

    if not isinstance(raw, dict) or type(raw.get("version")) is not int or raw["version"] != 1:
        raise PlanError("The plan must use view format version 1.")
    fields(raw, ("version", "source", "disk", "regions"))
    if raw["source"] not in ("synthetic", "backend", "observation"):
        raise PlanError("The plan source is unknown.")
    observation = raw["source"] == "observation"
    disk = fields(raw["disk"], ("model", "label", "size_bytes"), ("identity",))
    if observation and "identity" not in disk:
        raise PlanError("A disk observation needs a block device identity.")
    disk_identity = device_identity(disk["identity"], disk=True) if "identity" in disk else None
    size = byte_count(disk["size_bytes"], 1)
    if not isinstance(raw["regions"], list) or not 1 <= len(raw["regions"]) <= MAX_REGIONS:
        raise PlanError("The plan must contain 1 to 256 regions.")

    regions = []
    end = 0
    paths = {disk_identity["path"]} if disk_identity else set()
    device_numbers = {disk_identity["major_minor"]} if disk_identity else set()
    partuuids = set()
    for item in raw["regions"]:
        fields(item, ("label", "start_bytes", "size_bytes", "kind"), ("effect", "identity"))
        start = byte_count(item["start_bytes"], 0)
        length = byte_count(item["size_bytes"], 1)
        kind = item["kind"]
        effect = item.get("effect")
        if not isinstance(kind, str) or kind not in REGION_KINDS:
            raise PlanError("The plan contains an unknown region type.")
        if "effect" in item and (kind != "linux" or effect != "replace"):
            raise PlanError("Only Linux regions can carry a replace effect.")
        if observation and kind in ("linux", "protected"):
            raise PlanError("A disk observation cannot declare installer classifications.")
        identity = None
        is_partition = kind in ("allocated", "linux", "protected")
        if "identity" in item:
            if not is_partition or disk_identity is None:
                raise PlanError("Only a partition on an identified disk can carry an identity.")
            identity = device_identity(item["identity"], disk=False)
            partuuid = identity["partuuid"].lower() if identity["partuuid"] is not None else None
            if identity["path"] in paths or identity["major_minor"] in device_numbers or partuuid in partuuids:
                raise PlanError("Block device identities must be unique.")
            paths.add(identity["path"])
            device_numbers.add(identity["major_minor"])
            if partuuid is not None:
                partuuids.add(partuuid)
        elif disk_identity and is_partition:
            raise PlanError("An identified disk requires identities for its partitions.")
        if start != end or start + length > size:
            raise PlanError("Disk regions must be ordered, adjacent, and within the target disk.")
        end = start + length
        regions.append(Region(label(item["label"]), start, length, kind, effect, identity))
    if end != size:
        raise PlanError("The plan does not describe the entire target disk.")

    return Plan(raw["source"], label(disk["model"]), label(disk["label"]), size, tuple(regions), disk_identity)


def load_plan(path: Path):
    try:
        if not stat.S_ISREG(path.lstat().st_mode):
            raise PlanError("Choose a local, regular JSON file.")
        # 防止检查后替换成符号链接或 FIFO，读取前再核对已打开的文件。
        fd = os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)
        with os.fdopen(fd, "rb") as stream:
            if not stat.S_ISREG(os.fstat(stream.fileno()).st_mode):
                raise PlanError("Choose a local, regular JSON file.")
            return parse_plan(stream.read(MAX_BYTES + 1))
    except OSError as error:
        raise PlanError("The selected plan file could not be read.") from error

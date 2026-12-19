#!/usr/bin/env python3
"""创建只含可辨识菜单的 208 MiB FAT32 验收卷，不包含引导程序或系统。"""

import argparse
import hashlib
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory


MENU = b"""version = 1
[boot]
timeout = -1
fallback_timeout = 120
default = "exit"
[ui]
title = "Sheng 208 MiB RAM disk"
[kits]
autoload = false
[[entry]]
id = "exit"
title = "RAM disk 208 MiB - Return to firmware"
type = "action"
action = "exit"
[[entry]]
id = "reset"
title = "Restart"
type = "action"
action = "reset"
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="不存在的本地普通文件")
    output = parser.parse_args().output
    env = dict(os.environ, TZ="UTC", SOURCE_DATE_EPOCH="946684800")
    with TemporaryDirectory(dir=output.parent) as temp:
        root = Path(temp)
        volume = root / "payload.img"
        menu = root / "EFI/UniXNU/unixnu.toml"
        menu.parent.mkdir(parents=True)
        menu.write_bytes(MENU)
        for entry in (menu, menu.parent, menu.parent.parent):
            os.utime(entry, (946684800, 946684800))
        subprocess.run(["mformat", "-C", "-F", "-T", "425984", "-N", "53484e47",
                        "-v", "SHENGESP", "-i", volume, "::"], env=env, check=True)
        subprocess.run(["mcopy", "-s", "-m", "-i", volume, root / "EFI", "::/"], env=env, check=True)
        text = subprocess.check_output(["mtype", "-i", volume, "::/EFI/UniXNU/unixnu.toml"], env=env)
        if text != MENU or volume.stat().st_size != 208 * 1024**2:
            raise ValueError("验收卷长度或菜单回读不符")
        with volume.open("rb") as stream:
            digest = hashlib.file_digest(stream, "sha256").hexdigest()
        os.link(volume, output)
        print(digest, output, sep="  ")


if __name__ == "__main__":
    main()

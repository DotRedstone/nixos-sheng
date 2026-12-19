# ---
# Module: Sheng Freestanding ARM64 UEFI App Builder
# Description: Compiles and verifies zero-dependency freestanding AArch64 PE32+ UEFI applications using clang and lld-link.
# Scope: Package
# Notes:
# - Uses clang-unwrapped (-target aarch64-unknown-windows -ffreestanding) and lld-link (/subsystem:efi_application) so both x86_64-linux and aarch64-linux hosts build identical AA64 EFI binaries.
# - Outputs files strictly under EFI/sheng/ (and optional loader/entries/sheng-*.conf), never touching /EFI/BOOT/BOOTAA64.EFI.
# ---
{
  buildPackages,
  lib,
  runCommand,
}:
{
  pname,
  version ? "0.1.0",
  efiFileName,
  sources,
  includeDirs ? [ ./sheng-efi-apps/include ],
  entryPoint ? "efi_main",
  blsEntry ? null,
  extraNativeBuildInputs ? [ ],
  extraOutputs ? [ ],
  preBuild ? "",
  extraCheck ? "",
}:
let
  clang = "${buildPackages.llvmPackages.clang-unwrapped}/bin/clang";
  lldLink = "${buildPackages.llvmPackages.lld}/bin/lld-link";
  llvmReadobj = "${buildPackages.llvmPackages.llvm}/bin/llvm-readobj";
  llvmObjdump = "${buildPackages.llvmPackages.llvm}/bin/llvm-objdump";
  includeFlags = lib.concatMapStringsSep " " (dir: "-I${dir}") includeDirs;
  sourceArgs = lib.concatMapStringsSep " " (src: lib.escapeShellArg "${src}") sources;
  peVerifyScript = buildPackages.writeText "sheng-verify-efi-pe.py" ''
    import pathlib
    import struct
    import sys

    path = pathlib.Path(sys.argv[1])
    data = path.read_bytes()
    assert len(data) >= 0x100, f"{path}: image too small ({len(data)} bytes)"
    assert data[:2] == b"MZ", f"{path}: missing DOS MZ header"

    pe_off, = struct.unpack_from("<I", data, 0x3C)
    assert data[pe_off : pe_off + 4] == b"PE\0\0", f"{path}: missing PE signature"

    machine, num_sections, timestamp, _, _, opt_size, characteristics = struct.unpack_from(
        "<HHIIIHH", data, pe_off + 4
    )
    assert machine == 0xAA64, f"{path}: expected Machine=0xAA64 (ARM64), got {machine:#x}"
    assert num_sections >= 1, f"{path}: no PE sections"
    assert (characteristics & 0x0001) == 0, f"{path}: IMAGE_FILE_RELOCS_STRIPPED must not be set"

    opt_off = pe_off + 24
    opt_magic, = struct.unpack_from("<H", data, opt_off)
    assert opt_magic == 0x020B, f"{path}: expected PE32+ magic 0x020B, got {opt_magic:#x}"

    entry_rva, = struct.unpack_from("<I", data, opt_off + 16)
    assert entry_rva != 0, f"{path}: AddressOfEntryPoint is zero"

    subsystem, = struct.unpack_from("<H", data, opt_off + 68)
    assert subsystem == 10, f"{path}: expected EFI_APPLICATION subsystem (10), got {subsystem}"

    num_rva_and_sizes, = struct.unpack_from("<I", data, opt_off + 108)
    assert num_rva_and_sizes >= 6, f"{path}: too few PE data directories ({num_rva_and_sizes})"
    # DataDirectory[1] is Import Table; freestanding EFI apps must have zero DLL imports.
    import_rva, import_size = struct.unpack_from("<II", data, opt_off + 112 + 1 * 8)
    assert import_rva == 0 and import_size == 0, (
        f"{path}: unexpected PE import table (rva={import_rva:#x}, size={import_size})"
    )

    print(
        f"Verified PE32+ ARM64 EFI: {path.name} "
        f"size={len(data)} sections={num_sections} "
        f"entry_rva={entry_rva:#x} subsystem={subsystem} timestamp={timestamp}"
    )
  '';
  memfnVerifyScript = buildPackages.writeText "sheng-verify-nonrecursive-memfn.py" ''
    import re
    import subprocess
    import sys

    objdump = sys.argv[1]
    obj_files = sys.argv[2:]
    checked = set()

    for obj in obj_files:
        out = subprocess.check_output([objdump, "-dr", obj], text=True)
        cur_fn = None
        for line in out.splitlines():
            m = re.match(r"^[0-9a-fA-F]+\s+<([^>]+)>:$", line.strip())
            if m:
                cur_fn = m.group(1)
                if cur_fn in ("memcpy", "memset"):
                    checked.add(cur_fn)
                continue
            if cur_fn not in ("memcpy", "memset"):
                continue
            stripped = line.strip()
            # Reject any relocation referencing memcpy/memset inside its own body.
            if "IMAGE_REL_" in stripped and re.search(r"\b(memcpy|memset)\b", stripped):
                raise SystemExit(f"Recursive relocation in {cur_fn} ({obj}): {stripped}")
            # Reject any call (bl) or tail-branch (b) to memcpy/memset itself.
            if re.search(r"\b(bl|b)\s+.*<(memcpy|memset)>", stripped):
                raise SystemExit(f"Self-recursive branch in {cur_fn} ({obj}): {stripped}")
            if re.search(r"\bbl\s+", stripped):
                raise SystemExit(f"Unexpected call inside freestanding {cur_fn} ({obj}): {stripped}")

    assert checked == {"memcpy", "memset"}, f"expected memcpy & memset definitions, found {sorted(checked)}"
    print(f"Verified non-recursive freestanding primitives: {', '.join(sorted(checked))}")
  '';
in
runCommand "${pname}-${version}" {
  outputs = [ "out" ] ++ extraOutputs;
  nativeBuildInputs = [
    buildPackages.coreutils
    buildPackages.findutils
    buildPackages.python3
  ] ++ extraNativeBuildInputs;
  passthru = {
    inherit efiFileName entryPoint;
  };
} ''
  set -euo pipefail

  work="$TMPDIR/build"
  mkdir -p "$work" "$work/gen-include" "$out/EFI/sheng"

  ${preBuild}

  objs=()
  idx=0
  for src in ${sourceArgs}; do
    obj="$work/obj-$idx.o"
    ${clang} \
      -target aarch64-unknown-windows \
      -ffreestanding \
      -fno-stack-protector \
      -fno-stack-check \
      -mno-stack-arg-probe \
      -fshort-wchar \
      -fno-builtin \
      -mgeneral-regs-only \
      -O2 \
      -std=c11 \
      -Wall -Wextra -Werror \
      -I"$work/gen-include" \
      ${includeFlags} \
      -c "$src" \
      -o "$obj"
    objs+=("$obj")
    idx=$((idx + 1))
  done

  # Verify compiled freestanding memcpy/memset contain no self-recursive calls.
  python3 ${memfnVerifyScript} ${llvmObjdump} "''${objs[@]}"

  efi_out="$out/EFI/sheng/${efiFileName}"
  ${lldLink} \
    /subsystem:efi_application \
    /entry:${entryPoint} \
    /nodefaultlib \
    /machine:arm64 \
    /fixed:no \
    /timestamp:0 \
    /opt:ref \
    /opt:icf \
    /out:"$efi_out" \
    "''${objs[@]}"

  chmod 0644 "$efi_out"

  # Verify PE32+ AArch64 EFI headers, subsystem, entry point, and zero imports.
  python3 ${peVerifyScript} "$efi_out"
  ${llvmReadobj} --file-headers --sections "$efi_out" > "$work/readobj.txt"
  ${llvmObjdump} -d "$efi_out" > "$work/disasm.txt"
  test -s "$work/disasm.txt"

  ${lib.optionalString (blsEntry != null) ''
    mkdir -p "$out/loader/entries"
    cat > "$out/loader/entries/${blsEntry.fileName}" <<'EOF'
${blsEntry.text}EOF
    chmod 0644 "$out/loader/entries/${blsEntry.fileName}"
    grep -Fxq 'architecture aa64' "$out/loader/entries/${blsEntry.fileName}"
    grep -Fxq 'efi /EFI/sheng/${efiFileName}' "$out/loader/entries/${blsEntry.fileName}"
  ''}

  ${extraCheck}

  (
    cd "$out"
    find EFI ${lib.optionalString (blsEntry != null) "loader"} -type f -print0 \
      | sort -z \
      | xargs -0 sha256sum > manifest.sha256
  )
''

"""Validate normal, automated Lab and optional manual Lab VPKs without the SDK."""
import pathlib
import struct
import sys
import zipfile

ICONS = "cross circle square triangle l1 r1 l2 r2 dpad_left dpad_right dpad_up dpad_down l r start select select_l select_r".split()

def sfo(data):
    magic, version, keys, values, count = struct.unpack_from("<4sIIII", data)
    assert magic == b"\0PSF"
    fields = {}
    for i in range(count):
        keyoff, fmt, size, cap, valueoff = struct.unpack_from("<HHIII", data, 20 + 16*i)
        key = data[keys+keyoff:data.index(b"\0", keys+keyoff)].decode("ascii")
        val = data[values+valueoff:values+valueoff+size]
        fields[key] = struct.unpack("<I", val)[0] if fmt == 0x0404 else val.rstrip(b"\0").decode("utf-8")
    return fields

def check(path, titleid, lab, manual=False):
    with zipfile.ZipFile(path) as z:
        names = z.namelist()
        assert len(names) == len(set(names)), f"{path}: duplicate entries"
        assert z.testzip() is None, f"{path}: CRC failure"
        assert ("lab.enable" in names) == lab, f"{path}: wrong lab marker"
        assert ("lab.manual" in names) == manual and (not manual or lab), f"{path}: wrong manual marker"
        expected = {"eboot.bin", "sce_sys/param.sfo", *(f"prompts/{name}.png" for name in ICONS)}
        if lab:
            expected.add("lab.enable")
        if manual:
            expected.add("lab.manual")
        assert set(names) == expected, f"{path}: unexpected package contents {set(names) ^ expected}"
        for name in ICONS:
            data = z.read("prompts/" + name + ".png")
            assert data.startswith(b"\x89PNG\r\n\x1a\n"), name
        meta = sfo(z.read("sce_sys/param.sfo"))
        assert meta["TITLE_ID"] == titleid, meta
        assert meta["TITLE"] == ("Futurama Vita LAB" if manual else "Futurama Vita AI Lab" if lab else "Futurama Vita"), meta
        assert meta["APP_VER"] == "00.55", meta
        assert meta["ATTRIBUTE2"] == 12, meta
        eboot = z.read("eboot.bin")
        assert len(eboot) > 10000 and eboot.startswith(b"SCE\0"), f"{path}: invalid SELF header"
        print(f"{path.name}: {titleid}, {len(names)} entries, CRC OK, lab={lab}, manual={manual}")
        return eboot

if __name__ == "__main__":
    normal, lab, *manual = map(pathlib.Path, sys.argv[1:])
    executable = check(normal, "FUTU00001", False)
    assert executable == check(lab, "FUTL00001", True), "SELF mismatch"
    for path in manual:
        assert executable == check(path, "FUTL00001", True, True), "manual SELF mismatch"
    print("All packages verified.")

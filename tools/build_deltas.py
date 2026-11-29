"""Generate the small Windows binary deltas embedded in the ASI."""
import argparse
import ctypes as c
import sys
from pathlib import Path
from tempfile import TemporaryDirectory

from build_split_assets import build_menu_asset, build_countdown_asset


class Input(c.Structure):
    _fields_ = [("data", c.c_char_p), ("size", c.c_size_t), ("editable", c.c_int)]


class Output(c.Structure):
    _fields_ = [("data", c.c_void_p), ("size", c.c_size_t)]


def delta(source, target):
    api = c.WinDLL("msdelta", use_last_error=True)
    api.CreateDeltaB.argtypes = [c.c_int64] * 3 + [Input] * 5 + [
        c.c_void_p, c.c_uint32, c.POINTER(Output)]
    api.DeltaFree.argtypes = [c.c_void_p]
    result = Output()
    if not api.CreateDeltaB(1, 0, 0, Input(source, len(source), 0),
                            Input(target, len(target), 0), Input(), Input(), Input(),
                            None, 0x8003, c.byref(result)):
        raise c.WinError(c.get_last_error())
    try:
        return c.string_at(result.data, result.size)
    finally:
        api.DeltaFree(result.data)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("game", "reference", "output"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    sys.path.insert(0, str(args.reference.resolve() / "src"))
    import build_menu
    import build_lights
    args.output.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory() as tmp:
        root = Path(tmp)
        (root / "fx").mkdir()
        for name, path, transform in (
            ("menu", "FrontEnd/FrontB.lzc", build_menu_asset),
            ("countdown", "Global/InGameB.lzc", build_countdown_asset),
        ):
            source = args.game / path
            transform(source, root / name, build_menu)
            (args.output / (name + ".delta")).write_bytes(delta(
                build_menu.decompress(source.read_bytes()),
                build_menu.decompress((root / name).read_bytes())))
        for name, digest in build_lights.SOURCES.items():
            build_lights.build_shader(name, digest, args.game, root)
            file = Path("fx", name + ".efx")
            (args.output / (name + ".delta")).write_bytes(delta(
                (args.game / file).read_bytes(), (root / file).read_bytes()))

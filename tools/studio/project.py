"""One optional project descriptor for Studio and the Android compiler."""
from dataclasses import dataclass
import json
from pathlib import Path
import re

SERVICES = ("weather", "host_stats")


@dataclass(frozen=True)
class Project:
    sources: tuple
    services: tuple
    usb_button: bool

    def flags(self):
        return [f"-DFCM_APP_{name.upper()}={int(name in self.services)}" for name in SERVICES] + [
            f"-DFCM_APP_USB_BUTTON={int(self.usb_button)}"]


def new(folder):
    settings = dict(schema=1, sources=[], services=[], usb_button=True)
    (folder / "fcm.json").write_text(json.dumps(settings, indent=2) + "\n")


def load(app):
    path = app.with_name("fcm.json")
    if not path.exists():
        return Project((), SERVICES, True)
    try:
        settings = json.loads(path.read_text())
    except ValueError as error:
        raise ValueError(f"{path}: {error}") from error
    if (not isinstance(settings, dict) or type(settings.get("schema")) is not int or
            settings["schema"] != 1 or set(settings) - {"schema", "sources", "services", "usb_button"}):
        raise ValueError(f"{path}: expected schema 1 with sources, services and usb_button")
    services = settings.get("services", [])
    button = settings.get("usb_button", True)
    if (not isinstance(services, list) or any(s not in SERVICES for s in services) or
            len(set(services)) != len(services) or type(button) is not bool):
        raise ValueError(f"{path}: services can list weather and host_stats; usb_button must be boolean")
    extra = settings.get("sources", [])
    if not isinstance(extra, list):
        raise ValueError(f"{path}: sources must list additional C files")
    sources = []
    for name in extra:
        if (not isinstance(name, str) or Path(name).name != name or Path(name).suffix != ".c" or
                name == app.name or app.parent / name in sources):
            raise ValueError(f"{path}: expected distinct sibling C filenames, got {name!r}")
        sources.append(app.parent / name)
    return Project(tuple(sources), tuple(services), button)


def observatory_sources():
    """The bundled descriptor also supplies literal Make and kit filenames."""
    app = Path(__file__).resolve().parents[2] / "examples/observatory/app.c"
    names = tuple(p.name for p in load(app).sources)
    if not names or any(not re.fullmatch(r"[A-Za-z0-9_]+\.c", name) for name in names):
        raise ValueError("Expected simple Observatory source names for Make")
    return names


if __name__ == "__main__":
    try:
        print(*observatory_sources())
    except (OSError, ValueError) as error:
        raise SystemExit(str(error))

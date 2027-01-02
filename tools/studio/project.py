"""One optional project descriptor for Studio, Android and macOS."""
from dataclasses import dataclass, replace
import json
from pathlib import Path
import re
from typing import Optional

SERVICES = ("host_stats",)
HERE = Path(__file__).resolve().parent
# aapt2 generates R.java in this package, compiled with -source 8.
JAVA_RESERVED = frozenset("""
    abstract assert boolean break byte case catch char class const continue default do
    double else enum extends false final finally float for goto if implements import
    instanceof int interface long native new null package private protected public
    return short static strictfp super switch synchronized this throw throws transient
    true try void volatile while
""".split())


def parse_json(text):
    """A repeated field must not silently replace a setting or an assertion."""
    def unique(pairs):
        obj = {}
        for name, value in pairs:
            if name in obj:
                raise ValueError(f"duplicate field {name!r}")
            obj[name] = value
        return obj

    def invalid(token):
        raise ValueError(f"invalid JSON number {token}")

    return json.loads(text, object_pairs_hook=unique, parse_constant=invalid)


@dataclass(frozen=True)
class Application:
    id: str
    name: str
    version: str = "1.0.0"
    build: int = 1
    viewport: str = "fit"
    fps: int = 60
    persist: bool = False
    icon: Optional[str] = None

    def defines(self):
        return [f"-DFCM_ADAPTIVE={int(self.viewport == 'adaptive')}",
                f"-DFCM_PERSIST={int(self.persist)}", f"-DFCM_FPS={self.fps}"]


def application(data, path):
    where = f"{path}: application"
    if not isinstance(data, dict) or set(data) - set(Application.__annotations__):
        raise ValueError(f"{where} accepts {', '.join(Application.__annotations__)}")
    identifier = data.get("id")
    if (not isinstance(identifier, str) or len(identifier) > 150 or
            not re.fullmatch(r"[a-z][a-z0-9]*(?:\.[a-z][a-z0-9]*)+", identifier) or
            identifier in ("com.flynncomm.fcmcpux.studio", "com.flynncomm.fcmcpux.display")):
        raise ValueError(f"{where}.id: choose your own lowercase reverse domain, e.g. org.example.meter")
    for part in identifier.split("."):
        if part in JAVA_RESERVED:
            raise ValueError(f"{where}.id: {part!r} is a reserved Java word; choose another component")
    name = data.get("name")
    if (not isinstance(name, str) or not 1 <= len(name) <= 60 or name != name.strip()
            or not name.isprintable() or name.startswith((".", "@", "?")) or any(c in name for c in "/:\\\"")):
        raise ValueError(f"{where}.name: supply a display name of 1–60 printable characters")
    app = Application(**data)
    if not isinstance(app.version, str) or not re.fullmatch(r"[0-9]{1,4}(?:\.[0-9]{1,4}){2}", app.version):
        raise ValueError(f"{where}.version: use three numbers, e.g. 1.0.0")
    if type(app.build) is not int or not 1 <= app.build <= 2100000000:
        raise ValueError(f"{where}.build: use an integer from 1 to 2100000000")
    if type(app.fps) is not int or not 1 <= app.fps <= 120:
        raise ValueError(f"{where}.fps: use an integer from 1 to 120")
    if app.viewport not in ("fit", "adaptive") or type(app.persist) is not bool:
        raise ValueError(f"{where}: viewport must be fit or adaptive, persist must be boolean")
    if app.icon is not None and (not isinstance(app.icon, str) or Path(app.icon).name != app.icon
                                 or not app.icon.endswith(".png")):
        raise ValueError(f"{where}.icon: use a sibling PNG file, e.g. icon.png")
    return app


@dataclass(frozen=True)
class Project:
    sources: tuple
    services: tuple
    usb_button: bool
    studio_adapter: bool = False
    application: Optional[Application] = None

    def flags(self):
        return [f"-DFCM_APP_{name.upper()}={int(name in self.services)}" for name in SERVICES] + [
            f"-DFCM_APP_USB_BUTTON={int(self.usb_button)}"]

    def check_sources(self, entry):
        for path in (entry, *self.sources):
            if not path.is_file():
                raise ValueError(f"Missing project source: {path}; check fcm.json sources")


def new(folder, identity=None):
    settings = dict(schema=1, sources=[], services=[], usb_button=True)
    if identity:
        settings["application"] = identity
    (folder / "fcm.json").write_text(json.dumps(settings, indent=2) + "\n")


def create(folder, identifier, name):
    identity = None
    if identifier is not None:
        identity = dict(id=identifier, name="Meter" if name is None else name, version="1.0.0", build=1,
                        viewport="adaptive", fps=60, persist=False)
        application(identity, folder / "fcm.json")
    elif name is not None:
        raise ValueError("supply --id with --name to create a standalone application")
    folder.mkdir(parents=True)
    (folder / "app.c").write_bytes((HERE / "starter.c").read_bytes())
    new(folder, identity)
    if identity:
        (folder / ".gitignore").write_text("/build/\n/compile_commands.json\n")
        (folder / "smoke.json").write_bytes((HERE / "smoke.json").read_bytes())


def standalone(entry):
    config = load(entry)
    if config.studio_adapter:
        raise ValueError("This scene needs a project-specific host. Use the project's build command.")
    if not config.application:
        raise ValueError(f'{entry.parent / "fcm.json"}: add "application": '
                         '{"id":"org.example.meter","name":"Meter"} with your own ID')
    config.check_sources(entry)
    return replace(config, usb_button=False)


def load(app):
    path = app.with_name("fcm.json")
    if not path.exists():
        return Project((), SERVICES, True)
    try:
        settings = parse_json(path.read_text())
    except ValueError as error:
        raise ValueError(f"{path}: {error}") from error
    if not isinstance(settings, dict) or type(settings.get("schema")) is not int or settings["schema"] != 1:
        raise ValueError(f"{path}: expected an object with integer schema 1")
    extra_keys = set(settings) - {"schema", "sources", "services", "usb_button", "studio_adapter", "application"}
    if extra_keys:
        raise ValueError(f"{path}: unknown settings: {', '.join(sorted(extra_keys))}")
    services = settings.get("services", [])
    button = settings.get("usb_button", True)
    adapter = settings.get("studio_adapter", False)
    if (not isinstance(services, list) or any(s not in SERVICES for s in services) or
            len(set(services)) != len(services) or type(button) is not bool or type(adapter) is not bool):
        raise ValueError(f"{path}: services can list host_stats; usb_button and studio_adapter must be boolean")
    extra = settings.get("sources", [])
    if not isinstance(extra, list):
        raise ValueError(f"{path}: sources must list additional C files")
    sources = []
    for name in extra:
        if (not isinstance(name, str) or Path(name).name != name or Path(name).suffix != ".c" or
                name == app.name or app.parent / name in sources):
            raise ValueError(f"{path}: expected distinct sibling C filenames, got {name!r}")
        sources.append(app.parent / name)
    identity = application(settings["application"], path) if "application" in settings else None
    return Project(tuple(sources), tuple(services), button, adapter, identity)

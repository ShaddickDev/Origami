"""Remove an explicitly disabled, per-user Omagami install from Advanced."""
import json
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import time


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def run(*args):
    result = subprocess.run(args, text=True, capture_output=True, check=False)
    if result.returncode:
        raise RuntimeError(result.stderr.strip() or f"{args[0]} failed")
    return result.stdout


def check_paths(home, receipt):
    local = home / ".local"
    allowed = {
        "bin/origami", "bin/origamid", "bin/origami-bar", "bin/origami-flyout",
        "bin/origami-prism", "bin/origami-spotlight", "bin/origami-snap", "lib/origami/origami-login",
        "share/applications/origami.desktop", "share/icons/hicolor/scalable/apps/origami.svg",
        "share/dbus-1/services/io.github.shaddickdev.Origami.service",
        "share/licenses/origami/LICENSE", "share/licenses/origami/LICENSE.origami-liquid",
        "share/sddm/themes/origami/Main.qml", "share/sddm/themes/origami/theme.conf",
        "share/sddm/themes/origami/metadata.desktop",
    }
    files = set()
    for line in receipt.read_text().splitlines():
        path = Path(line)
        rel = str(path.relative_to(local))
        require(rel in allowed or rel.startswith("share/origami/"), f"Unexpected installation entry: {path}")
        require(path.resolve() == path and ".." not in path.parts, f"Unsafe installation path: {path}")
        if path.exists():
            require(path.is_file() and os.access(path.parent, os.W_OK), f"Cannot remove {path}")
        files.add(path)
    require({local / "bin/origami", local / "bin/origamid"} <= files, "Incomplete Origami installation record.")
    return files


def stop_helpers(files):
    # Target only the recorded executable paths, never a process-name pattern.
    binaries = {str(p) for p in files if p.parent.name == "bin"}
    def running():
        for proc in Path("/proc").glob("[0-9]*"):
            try:
                pid = int(proc.name)
                if pid != os.getppid() and proc.stat().st_uid == os.getuid():
                    if os.readlink(proc / "exe").removesuffix(" (deleted)") in binaries:
                        yield pid
            except (FileNotFoundError, PermissionError, ProcessLookupError):
                continue
    for pid in running():
        try:
            fd = os.pidfd_open(pid)
            try:
                if pid in running():
                    signal.pidfd_send_signal(fd, signal.SIGTERM)
            finally:
                os.close(fd)
        except ProcessLookupError:
            pass
    for _ in range(40):
        if not list(running()):
            return
        time.sleep(0.05)
    raise RuntimeError("An Origami process is still running. Close it and retry.")


def remove(keep, preview=False):
    home = Path.home()
    state = Path(os.environ.get("XDG_STATE_HOME") or home / ".local/state")
    app = state / "origami"
    records = state / "origami-omagami"
    marker = app / "disabled.json"
    plugin = home / ".config/omarchy/plugins/omagami"
    receipt = records / "files"
    daemon = home / ".local/bin/origamid"
    for path in (app, records, plugin, marker, receipt, records / "plugin"):
        require(path.resolve() == path, f"Unexpected linked path: {path}")
    require(marker.is_file(), "Disable Origami before removing it.")
    require(not any(m["enabled"] for m in json.loads((app / "modules.json").read_text())["modules"]),
            "Some modules are still enabled. Finish disabling Origami first.")
    require(Path((records / "plugin").read_text().strip()) == plugin and
            json.loads((plugin / "manifest.json").read_text())["id"] == "omagami",
            "The Omagami installation record does not match this plugin.")
    require(shutil.which("gio") and shutil.which("omarchy"), "Omarchy and gio are required for safe removal.")
    files = check_paths(home, receipt)
    flags = ["--keep-themes", "--keep-wallpapers"] if keep else []
    plan = run(daemon, "uninstall", "--dry-run", *flags)
    require(not Path("/etc/sddm.conf.d/50-origami.conf").exists(),
            "Restore the login screen before removing Origami.")
    if preview:
        print(plan)
        print(f"Validated {len(files)} recorded files and {plugin}")
        return
    stop_helpers(files)
    # The legacy leave hook runs on service teardown. Hide its receipt while
    # this process owns cleanup so it cannot race or bypass a failed restore.
    pending = records / "files.removing"
    require(not pending.exists(), "A previous removal is still pending.")
    staged = plugin.with_name(".omagami-removing")
    require(not staged.exists() and not staged.is_symlink(), "A previous plugin backup is still pending.")
    receipt.rename(pending)
    try:
        run("omarchy", "plugin", "disable", "omagami")
        plugin.rename(staged)
        run(daemon, "uninstall", *flags)
    except BaseException:
        if staged.exists() and not plugin.exists():
            staged.rename(plugin)
        pending.rename(receipt)
        raise
    # Preserve the checkout even if the filesystem does not implement Trash.
    result = subprocess.run(["gio", "trash", "--", str(staged)], capture_output=True)
    if result.returncode:
        print(f"Source backup kept at {staged}", file=sys.stderr)
    for path in sorted(files, key=lambda p: p == daemon):
        path.unlink(missing_ok=True)
    for folder in sorted({p.parent for p in files}, key=lambda p: -len(p.parts)):
        while folder != home / ".local":
            try:
                folder.rmdir()
            except OSError:
                break
            folder = folder.parent
    for path in (pending, records / "plugin", records / "leave"):
        path.unlink(missing_ok=True)
    try:
        records.rmdir()
    except OSError:
        pass
    subprocess.run(["omarchy", "shell", "shell", "rescanPlugins"], check=False)


if __name__ == "__main__":
    try:
        require(sys.argv[1:] in (["--keep-art"], ["--remove-art"], ["--dry-run"]), "Choose how to handle themes and wallpapers.")
        remove(sys.argv[1] != "--remove-art", sys.argv[1] == "--dry-run")
    except (OSError, ValueError, KeyError, RuntimeError) as error:
        sys.exit(str(error))

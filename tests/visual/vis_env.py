"""VIS-01 environment: prerequisites, skip/require policy, native DLL preflight, capture-tool build, Aether capture.

Exit codes of run_visual.py (see README.md):
  0 pass, 1 comparison failure, 2 setup/ABI/harness error, 3 render did not settle, 77 skip (missing prerequisite).
"""
from __future__ import annotations

import ctypes
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
TOOL_PROJECT = REPO / "bindings" / "dotnet" / "tools" / "AetherUI.Validator.VisCapture" / "AetherUI.Validator.VisCapture.csproj"
ABI_CONTRACT_CS = REPO / "bindings" / "dotnet" / "src" / "AetherUI.Core.Native.Interop" / "NativeAbiContract.cs"
ABI_HEADER = REPO / "native" / "include" / "aether" / "aether.h"
INSTALLED_DLL = REPO / "artifacts" / "native" / "win-x64" / "bin" / "aether_core.dll"


class Skip(Exception):
    """A prerequisite of the environment is missing (exit 77 unless AETHER_VISUAL_REQUIRE=1)."""


class SetupError(Exception):
    """The harness or the environment is broken (exit 2)."""

    def __init__(self, message: str, code: int = 2):
        super().__init__(message)
        self.code = code


def require_mode() -> bool:
    return os.environ.get("AETHER_VISUAL_REQUIRE", "") == "1"


def skip_or_fail(reason: str):
    """Skip policy: 77 only when the prerequisite is absent; AETHER_VISUAL_REQUIRE=1 turns it into a failure."""
    if require_mode():
        raise SetupError(f"AETHER_VISUAL_REQUIRE=1 and a prerequisite is missing: {reason}")
    raise Skip(reason)


def import_imaging():
    """numpy and Pillow. Under `python -I` the per-user site is disabled; Pillow is commonly installed there,
    so add exactly that one directory when the plain import fails (never the cwd or the script directory)."""
    def attempt():
        import numpy  # noqa: F401
        import PIL.Image  # noqa: F401
    try:
        attempt()
        return
    except ImportError:
        pass
    try:
        import site
        user = site.getusersitepackages()
        if user and Path(user).is_dir() and user not in sys.path:
            sys.path.append(user)
        attempt()
    except ImportError as ex:
        skip_or_fail(f"python packages numpy/Pillow not importable ({ex})")


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


# ---------------------------------------------------------------------------------------------- Chrome / dotnet

def find_chrome(explicit: str | None) -> Path | None:
    """CHROME_PATH (an explicit value that does not exist means 'no Chrome', no fallback), then standard locations."""
    pick = explicit or os.environ.get("CHROME_PATH")
    if pick:
        p = Path(pick)
        return p if p.is_file() else None
    for var, rel in (("ProgramFiles", r"Google\Chrome\Application\chrome.exe"),
                     ("ProgramFiles(x86)", r"Google\Chrome\Application\chrome.exe"),
                     ("LOCALAPPDATA", r"Google\Chrome\Application\chrome.exe")):
        base = os.environ.get(var)
        if base and (Path(base) / rel).is_file():
            return Path(base) / rel
    return None


def chrome_version(chrome: Path) -> str:
    versions = [d.name for d in chrome.parent.iterdir() if d.is_dir() and re.fullmatch(r"\d+\.\d+\.\d+\.\d+", d.name)]
    if versions:
        return max(versions, key=lambda v: tuple(int(x) for x in v.split(".")))
    return "unknown"


def find_dotnet() -> tuple[str, str]:
    exe = shutil.which("dotnet")
    if not exe:
        skip_or_fail("dotnet SDK not found on PATH")
    out = REPO / "artifacts" / "visual" / "dotnet-version.txt"
    out.parent.mkdir(parents=True, exist_ok=True)
    with open(out, "wb") as f:
        try:
            # run from the repo root so global.json selects the pinned SDK
            rc = subprocess.run([exe, "--version"], stdout=f, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL,
                                cwd=str(REPO), timeout=120).returncode
        except subprocess.TimeoutExpired:
            rc = -1
    text = out.read_text("utf-8", "replace").strip()
    if rc != 0 or not re.match(r"^\d+\.", text):
        skip_or_fail(f"dotnet SDK (net10.0) not usable: {text[:200]}")
    if int(text.split(".")[0]) < 10:
        skip_or_fail(f".NET SDK 10 or newer required, found {text}")
    return exe, text


# ---------------------------------------------------------------------------------------------- native DLL preflight

def expected_abi() -> dict:
    """Versions the binding and the header were written against."""
    cs = ABI_CONTRACT_CS.read_text("utf-8")
    m = re.search(r"ExpectedMajor\s*=\s*(\d+),\s*ExpectedMinor\s*=\s*(\d+),\s*ExpectedPatch\s*=\s*(\d+)", cs)
    if not m:
        raise SetupError(f"cannot parse ExpectedMajor/Minor/Patch from {ABI_CONTRACT_CS}")
    binding = tuple(int(x) for x in m.groups())
    h = ABI_HEADER.read_text("utf-8")
    hv = tuple(int(re.search(rf"#define AETHER_ABI_VERSION_{k} (\d+)u", h).group(1)) for k in ("MAJOR", "MINOR", "PATCH"))
    return {"binding": binding, "header": hv}


def abi_preflight(dll: Path) -> dict:
    """Load the DLL under test with ctypes and compare aether_abi_version() with the binding contract and aether.h.
    Mismatch or load failure is a SetupError (exit 2), never a skip."""
    if not dll.is_file():
        raise SetupError(f"native DLL under test does not exist: {dll}")
    info = {"path": str(dll), "sha256": sha256(dll), "mtime": time.strftime("%Y-%m-%d %H:%M:%S", time.localtime(dll.stat().st_mtime))}
    exp = expected_abi()
    try:
        lib = ctypes.WinDLL(str(dll))
        fn = lib.aether_abi_version
        fn.restype = ctypes.c_uint32
        raw = fn()
    except (OSError, AttributeError) as ex:
        raise SetupError(f"cannot load {dll} or find aether_abi_version ({ex}). If this is a missing dependency, install the "
                         f"Visual C++ Redistributable (MSVCP140, VCRUNTIME140)") from ex
    got = ((raw >> 24) & 0xFF, (raw >> 16) & 0xFF, raw & 0xFFFF)
    info["abi"] = ".".join(map(str, got))
    if got != exp["binding"] or got != exp["header"]:
        raise SetupError(
            f"ABI mismatch: native DLL reports {info['abi']} but the .NET binding expects {'.'.join(map(str, exp['binding']))} "
            f"and native/include/aether/aether.h declares {'.'.join(map(str, exp['header']))}.\n"
            f"  DLL: {info['path']}  sha256={info['sha256'][:16]}  mtime={info['mtime']}\n"
            f"  Rebuild the native library and/or re-run build.cmd install, or pass --native-dll with a matching build.")
    return info


# ---------------------------------------------------------------------------------------------- tool build and run

def run_logged(cmd: list[str], log: Path, timeout: float, cwd: Path | None = None, env: dict | None = None) -> int:
    """Run a command with output redirected to a file (never a pipe) and a hard timeout; the process tree is killed on timeout."""
    log.parent.mkdir(parents=True, exist_ok=True)
    with open(log, "wb") as out:
        p = subprocess.Popen(cmd, stdout=out, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL,
                             cwd=str(cwd) if cwd else None, env=env)
        try:
            return p.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            kill_tree(p.pid)
            try:
                p.wait(timeout=20)
            except subprocess.TimeoutExpired:
                pass
            return -9


def kill_tree(pid: int) -> None:
    """Kill one process tree by PID. Never by image name."""
    subprocess.run(["taskkill", "/T", "/F", "/PID", str(pid)], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                   stdin=subprocess.DEVNULL, timeout=60, check=False)


def _binding_sources() -> list[Path]:
    """P0-11: every managed source the capture tool compiles in (UiDocumentHost and friends live in AetherUI.Core), so a change there
    rebuilds the tool instead of leaving a stale one for --prebuilt shards. Sorted, bin/obj skipped."""
    src = REPO / "bindings" / "dotnet" / "src"
    out: list[Path] = []
    for proj in ("AetherUI.Core", "AetherUI.Core.Native.Interop", "AetherUI.Windows"):
        for p in sorted((src / proj).rglob("*.cs")):
            if not {"bin", "obj"} & set(p.relative_to(src).parts):
                out.append(p)
    return out


def tool_sources_hash() -> str:
    h = hashlib.sha256()
    for p in _binding_sources():
        h.update(p.relative_to(REPO).as_posix().encode())
        h.update(p.read_bytes())
    for p in sorted(TOOL_PROJECT.parent.glob("*.cs")) + [TOOL_PROJECT, REPO / "bindings" / "dotnet" / "tools" / "AetherUI.Validator" / "RawHtmlFileComponent.cs",
                                                          REPO / "bindings" / "dotnet" / "src" / "AetherUI.Windows" / "Properties" / "AssemblyInfo.cs"]:
        h.update(p.name.encode())
        h.update(p.read_bytes())
    return h.hexdigest()


def use_prebuilt_tool(dll: Path, work: Path, dll_info: dict) -> Path:
    """Read-only variant of build_tool for parallel shards (VIS-02): the tool was built once by `--build-tool-only` (ctest fixture
    aether.visual-build). Nothing in <work>/bin is written, so concurrent shards cannot race on dotnet's obj dirs or on the DLL copy."""
    out_dir = work / "bin"
    exe = out_dir / "AetherUI.Validator.VisCapture.exe"
    stamp_file = work / "bin.stamp"
    stamp = json.dumps({"dll": dll_info["sha256"], "src": tool_sources_hash()})
    if not (exe.is_file() and stamp_file.is_file()):
        skip_or_fail(f"--prebuilt: capture tool not built in {out_dir} (the aether.visual-build setup did not run or was skipped)")
    if stamp_file.read_text() != stamp:
        raise SetupError(f"--prebuilt: {out_dir} was built from other sources or another DLL than {dll}; run --build-tool-only first")
    if sha256(out_dir / "aether_core.dll") != dll_info["sha256"]:
        raise SetupError(f"--prebuilt: {out_dir / 'aether_core.dll'} is not the DLL under test")
    return exe


def build_tool(dotnet: str, dll: Path, work: Path, dll_info: dict) -> Path:
    """Build the capture tool into a private directory against the DLL under test and force-copy that DLL next to it."""
    out_dir = work / "bin"
    exe = out_dir / "AetherUI.Validator.VisCapture.exe"
    stamp_file = work / "bin.stamp"
    stamp = json.dumps({"dll": dll_info["sha256"], "src": tool_sources_hash()})
    if not (exe.is_file() and stamp_file.is_file() and stamp_file.read_text() == stamp):
        if out_dir.exists():
            shutil.rmtree(out_dir, ignore_errors=True)
        out_dir.mkdir(parents=True, exist_ok=True)
        cmd = [dotnet, "build", str(TOOL_PROJECT), "-c", "Release", "-o", str(out_dir), "--no-incremental", "-nologo", "-v", "q",
               f"-p:AetherNativeLibraryPath={dll}"]
        log = work / "dotnet-build.log"
        rc = run_logged(cmd, log, timeout=900, cwd=REPO)
        if rc != 0 or not exe.is_file():
            tail = log.read_text("utf-8", "replace")[-1500:] if log.exists() else ""
            if re.search(r"NU1\d\d\d|Unable to load the service index|could not be resolved", tail):
                raise SetupError(f"dotnet restore failed (offline machine without a NuGet cache?). Log: {log}\n{tail}")
            raise SetupError(f"building the capture tool failed (rc={rc}). Log: {log}\n{tail}")
    shutil.copyfile(dll, out_dir / "aether_core.dll")  # unconditional: PreserveNewest must never decide which DLL is tested
    if sha256(out_dir / "aether_core.dll") != dll_info["sha256"]:
        raise SetupError("copied native DLL hash differs from the DLL under test")
    stamp_file.write_text(stamp)
    return exe


def run_tool_json(cmd: list[str], work: Path, tag: str, timeout: float = 120) -> tuple[int, dict]:
    log = work / "logs" / f"{tag}.stdout.txt"
    rc = run_logged(cmd, log, timeout=timeout)
    text = log.read_text("utf-8", "replace").strip() if log.exists() else ""
    data = {}
    for line in reversed(text.splitlines()):
        line = line.strip()
        if line.startswith("{"):
            try:
                data = json.loads(line)
                break
            except json.JSONDecodeError:
                continue
    if rc == -9:
        raise SetupError(f"capture tool timed out after {timeout}s ({tag})")
    if not data and rc != 0:
        data = {"ok": False, "code": rc, "error": text[-800:] or f"exit code {rc:#x}"}
    return rc, data


def tool_abi_check(exe: Path, work: Path, dll_info: dict, tag: str = "print-abi") -> dict:
    rc, data = run_tool_json([str(exe), "--print-abi"], work, tag)
    if rc != 0 or not data.get("ok"):
        raise SetupError(f"capture tool ABI/DLL check failed (exit {rc}): {data.get('error')}\n  abi: {data.get('abi')}", 2)
    module = (data.get("abi") or {}).get("module")
    if not module or Path(module).resolve() != (exe.parent / "aether_core.dll").resolve():
        raise SetupError(f"capture tool loaded aether_core.dll from {module}, expected {exe.parent / 'aether_core.dll'}")
    return data


def aether_capture(exe: Path, html: Path, w: int, h: int, out_png: Path, out_json: Path, work: Path, tag: str,
                   scroll: dict | None = None, points: list | None = None, dpr: float = 1, classic: bool = False, edit: dict | None = None) -> dict:
    """DPI-01: w,h are PHYSICAL pixels (the capture tool renders at dpi 1 and the engine scales by `dpr`); dpr is appended only when != 1,
    so the command line of every pre-existing fixture is unchanged."""
    out_png.parent.mkdir(parents=True, exist_ok=True)
    for p in (out_png, out_json):
        p.unlink(missing_ok=True)
    cmd = [str(exe), "--html", str(html), "--width", str(w), "--height", str(h), "--out-png", str(out_png), "--out-json", str(out_json)]
    if dpr != 1:
        cmd += ["--dpr", repr(float(dpr))]
    if classic:  # SCROLL-GUTTER: opt into the classic (layout-taking) scrollbar model
        cmd += ["--scrollbars", "classic"]
    if scroll:
        cmd += ["--scroll", ";".join(f"{k}={v[0]},{v[1]}" for k, v in scroll.items())]
    if points:
        cmd += ["--points", ";".join(f"{p[0]},{p[1]}" for p in points)]
    if edit:  # TEXT-EDIT P1: focus the control and replay its operations (S:a,b | T:text | B:n | D:n, ';' separated)
        ops = []
        for op in edit.get("ops", []):
            if "selection" in op:
                ops.append(f"S:{op['selection'][0]},{op['selection'][1]}")
            if "type" in op:
                ops.append("T:" + op["type"])
            if op.get("backspace"):
                ops.append(f"B:{op['backspace']}")
            if op.get("delete"):
                ops.append(f"D:{op['delete']}")
        cmd += ["--edit", edit["id"]]
        if ops:
            cmd += ["--edit-ops", ";".join(ops)]
    rc, data = run_tool_json(cmd, work, tag)
    if rc == 5:
        raise SetupError(f"capture tool: ABI mismatch or native load failure: {data.get('error')}")
    if rc == 3:
        raise SetupError(f"render did not settle for {tag}: {data.get('error')}", 3)
    if rc != 0 or not out_json.is_file():
        raise SetupError(f"capture tool failed for {tag} (exit {rc}): {data.get('error')}")
    return json.loads(out_json.read_text("utf-8"))

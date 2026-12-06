#!/usr/bin/env python3
"""Package a CMake-installed LingChuang CAD Windows build and its Qt runtime."""
from argparse import ArgumentParser
from collections import deque
from hashlib import file_digest
from pathlib import Path
import re
import shutil
import subprocess

WINDOWS_LIBRARIES = {
    "advapi32.dll", "authz.dll", "bcrypt.dll", "comctl32.dll", "comdlg32.dll",
    "crypt32.dll", "d3d9.dll", "d3d11.dll", "d3d12.dll", "dbghelp.dll", "dnsapi.dll", "dwrite.dll",
    "dwmapi.dll", "dxgi.dll", "gdi32.dll", "hid.dll", "imm32.dll",
    "iphlpapi.dll", "kernel32.dll", "mpr.dll", "msvcrt.dll", "netapi32.dll",
    "ncrypt.dll", "ntdll.dll", "ole32.dll", "oleaut32.dll", "opengl32.dll",
    "powrprof.dll", "propsys.dll", "psapi.dll", "rpcrt4.dll", "secur32.dll",
    "setupapi.dll", "shcore.dll", "shell32.dll", "shlwapi.dll", "ucrtbase.dll", "user32.dll",
    "userenv.dll", "usp10.dll", "uxtheme.dll", "version.dll", "winhttp.dll",
    "winmm.dll", "winspool.drv", "wintrust.dll", "wtsapi32.dll", "ws2_32.dll",
}
QT_PLUGINS = (
    "platforms/qwindows.dll", "styles/qmodernwindowsstyle.dll",
    "iconengines/qsvgicon.dll", "imageformats/qico.dll", "imageformats/qjpeg.dll",
    "imageformats/qsvg.dll", "imageformats/qwebp.dll", "imageformats/qtiff.dll",
)
MINGW_RUNTIME = ("libstdc++-6.dll", "libgcc_s_seh-1.dll", "libwinpthread-1.dll")


def imported_dlls(objdump: str, binary: Path) -> list[str]:
    metadata = subprocess.check_output([objdump, "-p", binary], text=True)
    if "pei-x86-64" not in metadata:
        raise ValueError(f"Expected Windows x64 binary: {binary}")
    return re.findall(r"DLL Name:\s+(\S+)", metadata)


def compiler_runtime(compiler: str) -> dict[str, Path]:
    compiler_path = shutil.which(compiler)
    if compiler_path is None:
        raise FileNotFoundError(f"MinGW compiler not found: {compiler}")
    compiler_bin = Path(compiler_path).resolve().parent
    sysroot = subprocess.check_output(
        [compiler_path, "-print-sysroot"], text=True, encoding="utf-8"
    ).strip()
    search_dirs = [compiler_bin]
    if sysroot:
        search_dirs.extend([Path(sysroot) / "bin", Path(sysroot) / "lib"])

    runtime = {}
    for name in MINGW_RUNTIME:
        reported_path = subprocess.check_output(
            [compiler_path, f"-print-file-name={name}"], text=True, encoding="utf-8"
        ).strip()
        reported = Path(reported_path)
        candidates = [directory / name for directory in search_dirs]
        if reported.is_absolute():
            candidates.insert(0, reported)
        path = next((candidate for candidate in candidates if candidate.is_file()), None)
        if path is None:
            raise FileNotFoundError(f"{compiler_path} could not supply {name}")
        runtime[name] = path
    return runtime


def windows_crt(objdump: str, binary: Path) -> str:
    imports = {name.lower() for name in imported_dlls(objdump, binary)}
    if "ucrtbase.dll" in imports or any(name.startswith("api-ms-win-crt-") for name in imports):
        return "UCRT"
    if "msvcrt.dll" in imports:
        return "MSVCRT"
    return ""


def package_runtime(stage: Path, qt: Path, compiler: str, objdump: str, output: Path) -> None:
    build_bin = stage / "bin"
    executable, = (binary for binary in build_bin.glob("*.exe")
                   if binary.stem.lower() in {"librecad", "lingchuangcad"})
    if output.exists():
        raise FileExistsError(f"Choose a new output directory: {output}")

    available = {path.name.lower(): path for path in (qt / "bin").glob("*.dll")}
    runtime = compiler_runtime(compiler)
    qt_crt = windows_crt(objdump, qt / "bin" / "Qt6Core.dll")
    for binary in (executable, *runtime.values()):
        crt = windows_crt(objdump, binary)
        if qt_crt and crt and crt != qt_crt:
            raise ValueError(f"{binary.name} uses {crt}, but the Qt kit uses {qt_crt}")
    available.update(runtime)

    shutil.copytree(build_bin, output)
    program = output / "LingChuangCAD.exe"
    if executable.name != program.name:
        (output / executable.name).rename(program)
    (output / "qt.conf").write_text("[Paths]\nPrefix = .\nPlugins = .\n", encoding="ascii")

    for relative in QT_PLUGINS:
        source = qt / "plugins" / relative
        if source.is_file():
            target = output / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(source, target)
    if not (output / "platforms/qwindows.dll").is_file():
        raise FileNotFoundError("Qt runtime does not contain the Windows platform plugin")

    if not (output / "iconengines/lc_svgiconengine.dll").is_file():
        raise FileNotFoundError("CMake install did not stage the LibreCAD icon engine")

    queue = deque([program, *output.rglob("*.dll")])
    packed_names = {path.name.lower() for path in queue}
    while queue:
        binary = queue.popleft()
        for dependency in imported_dlls(objdump, binary):
            name = dependency.lower()
            if name in packed_names or name in WINDOWS_LIBRARIES or name.startswith(("api-ms-", "ext-ms-")):
                continue
            source = available.get(name)
            if not source:
                raise FileNotFoundError(f"{binary.name} imports a DLL unavailable in the Qt kit: {dependency}")
            target = output / source.name
            shutil.copy2(source, target)
            packed_names.add(name)
            queue.append(target)

    root = Path(__file__).resolve().parents[1]
    notices = output / "licenses"
    shutil.copytree(root / "licenses", notices)
    shutil.copy2(root / "LICENSE", notices / "LibreCAD-LICENSE.txt")
    if (qt / "LICENSES").is_dir():
        shutil.copytree(qt / "LICENSES", notices / "Qt")
    archive = Path(shutil.make_archive(str(output), "zip", output.parent, output.name))
    with archive.open("rb") as archive_file:
        digest = file_digest(archive_file, "sha256").hexdigest()
    archive.with_suffix(".zip.sha256").write_text(f"{digest}  {archive.name}\n", encoding="utf-8")
    print(f"{archive}\nSHA-256 {digest}")


if __name__ == "__main__":
    arguments = ArgumentParser(description=__doc__)
    arguments.add_argument("--stage", type=Path, required=True)
    arguments.add_argument("--qt-kit", type=Path, required=True)
    arguments.add_argument("--compiler", default="x86_64-w64-mingw32-g++")
    arguments.add_argument("--objdump", default="x86_64-w64-mingw32-objdump")
    arguments.add_argument("--output", type=Path, required=True)
    values = arguments.parse_args()
    package_runtime(values.stage, values.qt_kit, values.compiler, values.objdump, values.output)

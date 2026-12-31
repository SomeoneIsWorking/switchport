"""Publishes the .NET parts (package reader, shader translator) as native libraries.

For Linux they go to build/managed/lib, for a Mac (--runtime osx-arm64, on a Mac) to build/managed/osx-arm64. For
Windows (--runtime win-x64, on Linux too) they go to build/managed/win-x64; that needs
lld-link and Microsoft's libraries: `xwin --accept-license splat --output ~/.local/share/xwin`, whose licence is Microsoft's.
"""

import argparse
import os
import pathlib
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
LIBRARIES = ("packages", "shaders")
WINDOWS = "win-x64"
WINDOWS_LIBRARIES = ("crt/lib/x86_64", "sdk/lib/um/x86_64", "sdk/lib/ucrt/x86_64")
# .NET supports neither another system's linker nor its lookup of Visual Studio on Linux; lld-link takes no source link file.
WINDOWS_OPTIONS = ("DisableUnsupportedError=true", "IlcUseEnvironmentalTools=true", "CppLinker=lld-link", "CppLibCreator=llvm-lib",
                   "EnableSourceLink=false", "DebugType=none")


def windows_environment(xwin: pathlib.Path) -> dict[str, str]:
    folders = [xwin / name for name in WINDOWS_LIBRARIES]
    if missing := [str(folder) for folder in folders if not folder.is_dir()]:
        raise SystemExit(f"missing: {', '.join(missing)}; --help says how to get Microsoft's libraries")
    if shutil.which("lld-link") is None:
        raise SystemExit("missing: lld-link, part of LLVM's lld")
    return os.environ | {"LIB": ";".join(map(str, folders))}


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("library", nargs="*", choices=[*LIBRARIES, []], help="only these (default: all)")
    parser.add_argument("--runtime", default="linux-x64", help=".NET runtime identifier")
    parser.add_argument("--xwin", type=pathlib.Path, default=pathlib.Path.home() / ".local/share/xwin",
                        help="for Windows: the folder xwin wrote (default ~/.local/share/xwin)")
    arguments = parser.parse_args()
    windows = arguments.runtime == WINDOWS
    environment = windows_environment(arguments.xwin) if windows else None
    output = ROOT / "build/managed" / ("lib" if arguments.runtime == "linux-x64" else arguments.runtime)
    for name in arguments.library or LIBRARIES:
        command = ["dotnet", "publish", ROOT / "managed" / name, "-c", "Release", "-r", arguments.runtime, "-v", "q", "-o", output]
        command += [f"-p:{option}" for option in WINDOWS_OPTIONS] if windows else []
        status = subprocess.run(command, check=False, env=environment).returncode
        if status:
            return status
    return 0


if __name__ == "__main__":
    sys.exit(main())

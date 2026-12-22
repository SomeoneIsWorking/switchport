"""Publishes the .NET parts (package reader, shader translator) as native libraries in build/managed/lib."""

import argparse
import pathlib
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
LIBRARIES = ("packages", "shaders")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("library", nargs="*", choices=[*LIBRARIES, []], help="only these (default: all)")
    parser.add_argument("--runtime", default="linux-x64", help=".NET runtime identifier")
    arguments = parser.parse_args()
    for name in arguments.library or LIBRARIES:
        command = ["dotnet", "publish", str(ROOT / "managed" / name), "-c", "Release", "-r", arguments.runtime, "-v", "q"]
        command += ["-o", str(ROOT / "build/managed/lib")]
        status = subprocess.run(command, check=False).returncode
        if status:
            return status
    return 0


if __name__ == "__main__":
    sys.exit(main())

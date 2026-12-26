"""Builds the graphics card trial as an Android app: build/card-trial/card-trial.apk.

Needs an Android SDK with an NDK, a JDK, and the android-port, Lucent and Vulkan-Headers checkouts.
"""

from __future__ import annotations

import argparse
import os
import subprocess
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
APP = ROOT / "android" / "card-trial"
ABI = "arm64-v8a"
MIN_API = 33


def run(*command: str | Path, env: dict[str, str] | None = None) -> None:
    subprocess.run([str(part) for part in command], check=True, env=env)


def newest(folder: Path, pattern: str) -> Path:
    def number(path: Path) -> list[int]:
        return [int(part) for part in path.name.removeprefix("android-").split(".")]

    found = sorted(folder.glob(pattern), key=number)
    if not found:
        raise SystemExit(f"nothing in {folder}; install it with the Android SDK's sdkmanager")
    return found[-1]


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk", type=Path, required=True, help="the Android SDK")
    parser.add_argument("--android-port", type=Path, default=ROOT.parent / "android-port", help="the android-port checkout")
    parser.add_argument("--lucent", type=Path, required=True, help="the Lucent checkout")
    parser.add_argument("--vulkan-headers", type=Path, required=True,
                        help="a Vulkan-Headers checkout, 1.4 or later")
    parser.add_argument("--keystore", type=Path, default=Path.home() / ".android" / "debug.keystore",
                        help="Android's usual debug key, which signs the app")
    parser.add_argument("--jobs", type=int, default=4)
    arguments = parser.parse_args()

    sys.path.insert(0, str(arguments.android_port / "tools"))
    from android_java import select_java_home
    from android_package import stage_stripped_library, verify_apk_signature

    ndk = newest(arguments.sdk / "ndk", "*")
    tools = newest(arguments.sdk / "build-tools", "*")
    platform = newest(arguments.sdk / "platforms", "android-*") / "android.jar"
    java = select_java_home()
    environment = dict(os.environ, JAVA_HOME=str(java))
    build = ROOT / "build" / "card-trial"
    native = build / "native"
    run("cmake", "-S", APP, "-B", native, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=RelWithDebInfo",
        f"-DCMAKE_TOOLCHAIN_FILE={arguments.android_port / 'cmake/android.toolchain.cmake'}", f"-DANDROID_PORT_NDK={ndk}",
        f"-DANDROID_ABI={ABI}", f"-DANDROID_PLATFORM=android-{MIN_API}", "-DANDROID_STL=c++_static",
        f"-DSWITCHPORT_LUCENT_DIR={arguments.lucent}",
        f"-DSWITCHPORT_VULKAN_HEADERS={arguments.vulkan_headers}")
    run("cmake", "--build", native, "--target", "cardtrial", "-j", str(arguments.jobs))
    library = build / "lib" / ABI / "libcardtrial.so"
    stage_stripped_library(native / "libcardtrial.so", library, ndk)

    classes = build / "classes"
    classes.mkdir(parents=True, exist_ok=True)
    run(java / "bin" / "javac", "-Xlint:-options", "--release", "17", "-classpath", platform, "-d", classes,
        *sorted((APP / "java").rglob("*.java")))
    run(tools / "d8", "--release", "--min-api", str(MIN_API), "--lib", platform, "--output", build,
        *sorted(classes.rglob("*.class")), env=environment)
    plain = build / "unaligned.apk"
    # Debuggable, so that `adb shell run-as` reads the report's file.
    run(tools / "aapt2", "link", "--debug-mode", "-I", platform, "--manifest", APP / "AndroidManifest.xml", "-o", plain)
    with zipfile.ZipFile(plain, "a") as package:
        package.write(build / "classes.dex", "classes.dex", zipfile.ZIP_DEFLATED)
        # Android maps the library out of the package, so it stays as it is.
        package.write(library, f"lib/{ABI}/{library.name}", zipfile.ZIP_STORED)
    apk = build / "card-trial.apk"
    run(tools / "zipalign", "-f", "-P", "16", "4", plain, apk)
    run(tools / "apksigner", "sign", "--ks", arguments.keystore, "--ks-pass", "pass:android", apk, env=environment)
    verify_apk_signature(apk, arguments.sdk, tools.name, MIN_API)
    print(apk)


if __name__ == "__main__":
    main()

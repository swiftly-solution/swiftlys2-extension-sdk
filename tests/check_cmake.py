"""Build consumers from an SDK subdirectory and a relocated CMake installation."""

import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

EXPECTED_INSTALLED_HEADERS = (
    "swiftlys2/sw_extension.h",
    "swiftlys2/types.hpp",
    "swiftlys2/result.hpp",
    "swiftlys2/memory.hpp",
    "swiftlys2/schema.hpp",
    "swiftlys2/shared.hpp",
    "swiftlys2/event.hpp",
    "swiftlys2/entity.hpp",
    "swiftlys2/misc.hpp",
    "swiftlys2/sdk.hpp",
)

S2SDK_INCLUDE_SUBDIRS = (
    "public",
    "public/tier0",
    "public/tier1",
    "public/entity2",
    "game/shared",
)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cmake", default=shutil.which("cmake"))
    args = parser.parse_args()
    if not args.cmake:
        raise SystemExit("CMake 3.20+ is required.")
    root = Path(__file__).resolve().parents[1]
    s2sdk_dir = root / "vendor/s2sdk"
    if not (s2sdk_dir / "public/entityhandle.h").is_file():
        raise SystemExit(
            f"Missing alliedmodders/s2sdk submodule at {s2sdk_dir}. "
            "Run: git submodule update --init vendor/s2sdk"
        )
    ctest = str(Path(args.cmake).with_name("ctest" + Path(args.cmake).suffix))
    if not Path(ctest).exists():
        ctest = shutil.which("ctest")

    def run(*arguments):
        subprocess.run([args.cmake, *map(str, arguments)], check=True)

    with tempfile.TemporaryDirectory(prefix="swiftlys2-extension-sdk-cmake-") as temporary:
        work = Path(temporary)

        def build_consumer(name, language, prefix=None, use_am_s2sdk=False):
            project = work / name
            project.mkdir()
            target = "consumer-" + language.lower() + ("-am-s2sdk" if use_am_s2sdk else "")
            source = project / ("main.c" if language == "C" else "main.cpp")
            shutil.copy2(root / ("examples/c/main.c" if language == "C" else "examples/cpp/main.cpp"), source)
            interface = "c" if language == "C" else "cpp"
            if prefix:
                dependency = "find_package(SwiftlyS2ExtensionSDK 0.1 CONFIG REQUIRED)"
            else:
                sdk = project / "swiftlys2-extension-sdk"
                sdk.mkdir()
                for directory in ("c", "cpp", "cmake"):
                    shutil.copytree(root / directory, sdk / directory)
                shutil.copy2(root / "CMakeLists.txt", sdk / "CMakeLists.txt")
                dependency = "add_subdirectory(swiftlys2-extension-sdk)"
            am_s2sdk_lines = ""
            if use_am_s2sdk:
                include_args = "\n    ".join(
                    f'"{(s2sdk_dir / subdir).as_posix()}"' for subdir in S2SDK_INCLUDE_SUBDIRS
                )
                am_s2sdk_lines = (
                    f"target_compile_definitions({target} PRIVATE USE_AM_S2SDK=1 X64BITS PLATFORM_64BITS)\n"
                    "if(MSVC)\n"
                    f"    target_compile_definitions({target} PRIVATE COMPILER_MSVC COMPILER_MSVC64 WIN32 WIN64 _ITERATOR_DEBUG_LEVEL=0)\n"
                    "else()\n"
                    f"    target_compile_definitions({target} PRIVATE COMPILER_GCC LINUX _LINUX POSIX GNUC _GLIBCXX_USE_CXX11_ABI=0)\n"
                    "endif()\n"
                    f"target_include_directories({target} PRIVATE\n    {include_args})\n"
                )
            (project / "CMakeLists.txt").write_text(
                "cmake_minimum_required(VERSION 3.20)\n"
                f"project(Consumer LANGUAGES {language})\n"
                f"{dependency}\n"
                # Adding the SDK to an extension must not enable its examples or tests.
                "if(TARGET example-c OR TARGET example-cpp OR TARGET sdk-tests"
                " OR TARGET sdk-tests-am-s2sdk)\n"
                '    message(FATAL_ERROR "SDK examples or tests were enabled in a consumer")\n'
                "endif()\n"
                f'add_library({target} MODULE "{source.as_posix()}")\n'
                f"target_link_libraries({target} PRIVATE swiftlys2::{interface})\n"
                f"{am_s2sdk_lines}"
                f'set_target_properties({target} PROPERTIES PREFIX "" C_EXTENSIONS OFF CXX_EXTENSIONS OFF)\n'
            )
            build = project / "build"
            options = [f"-DCMAKE_PREFIX_PATH={prefix}"] if prefix else []
            run("-S", project, "-B", build, "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON", *options)
            run("--build", build, "--config", "Debug", "--parallel", "2")
            suffix = ".dll" if os.name == "nt" else ".so"
            if not list(build.rglob(target + suffix)):
                raise AssertionError("Expected host-compatible extension filename was not generated.")
            database = build / "compile_commands.json"
            if database.exists():
                commands = json.loads(database.read_text())
                arguments = " ".join(entry.get("command") or " ".join(entry.get("arguments", []))
                                     for entry in commands)
                if prefix and str(root / "cpp/include") in arguments:
                    raise AssertionError("Installed package still refers to checkout headers.")

        for language in ("C", "CXX"):
            build_consumer("checkout-" + language.lower(), language)
        build_consumer("checkout-cxx-am-s2sdk", "CXX", use_am_s2sdk=True)

        package_build = work / "package-build"
        prefix = work / "install"
        run("-S", root, "-B", package_build, f"-DCMAKE_INSTALL_PREFIX={prefix}",
            "-DSWIFTLYS2_EXTENSION_SDK_BUILD_EXAMPLES=OFF", "-DSWIFTLYS2_EXTENSION_SDK_BUILD_TESTS=OFF")
        run("--install", package_build)
        # Moving the prefix verifies that exported header paths are relocatable.
        relocated = work / "relocated"
        prefix.rename(relocated)
        include_root = relocated / "include"
        for rel_header in EXPECTED_INSTALLED_HEADERS:
            if not (include_root / rel_header).is_file():
                raise AssertionError(f"Installed package is missing header: {rel_header}")
        # Ensure vendor/s2sdk is never installed into the SDK package prefix.
        if (relocated / "vendor").exists() or any(
            list(relocated.rglob(name))
            for name in ("entityhandle.h", "playerslot.h", "steamclientpublic.h")
        ):
            raise AssertionError("vendor/s2sdk files must not be installed into CMAKE_INSTALL_PREFIX.")
        for language in ("C", "CXX"):
            build_consumer("installed-" + language.lower(), language, relocated)
        build_consumer("installed-cxx-am-s2sdk", "CXX", relocated, use_am_s2sdk=True)

        # Verify top-level SDK build compiles and passes both sdk-tests and sdk-tests-am-s2sdk.
        top_build = work / "top-level-tests"
        run("-S", root, "-B", top_build,
            "-DSWIFTLYS2_EXTENSION_SDK_BUILD_EXAMPLES=OFF",
            "-DSWIFTLYS2_EXTENSION_SDK_BUILD_TESTS=ON")
        run("--build", top_build, "--target", "sdk-tests", "sdk-tests-am-s2sdk",
            "--config", "Debug", "--parallel", "2")
        if ctest:
            subprocess.run([ctest, "--test-dir", str(top_build), "-C", "Debug",
                            "-R", "^sdk-contracts(-am-s2sdk)?$", "--output-on-failure"], check=True)

    print("CMake subdirectory integration, relocated installation, USE_AM_S2SDK, sdk-tests and C++23 passed.")


if __name__ == "__main__":
    main()

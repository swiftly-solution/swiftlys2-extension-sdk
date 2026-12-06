"""Build C and C++ extensions with the SDK in a project subdirectory."""

import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

EXPECTED_CPP_HEADERS = (
    "types.hpp",
    "result.hpp",
    "memory.hpp",
    "schema.hpp",
    "shared.hpp",
    "event.hpp",
    "entity.hpp",
    "misc.hpp",
    "sdk.hpp",
)

S2SDK_INCLUDE_SUBDIRS = (
    "public",
    "public/tier0",
    "public/tier1",
    "public/entity2",
    "game/shared",
)


def link_or_copy_s2sdk(src: Path, dst: Path):
    dst.parent.mkdir(parents=True, exist_ok=True)
    try:
        os.symlink(src, dst, target_is_directory=True)
    except OSError:
        dst.mkdir(parents=True, exist_ok=True)
        for rel in ("public", "game/shared"):
            shutil.copytree(src / rel, dst / rel)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--xmake", default=shutil.which("xmake"))
    args = parser.parse_args()
    if not args.xmake:
        raise SystemExit("Xmake 3.1+ is required.")
    root = Path(__file__).resolve().parents[1]
    s2sdk_dir = root / "vendor/s2sdk"
    if not (s2sdk_dir / "public/entityhandle.h").is_file():
        raise SystemExit(
            f"Missing alliedmodders/s2sdk submodule at {s2sdk_dir}. "
            "Run: git submodule update --init vendor/s2sdk"
        )

    with tempfile.TemporaryDirectory(prefix="swiftlys2-extension-sdk-xmake-") as temporary:
        work = Path(temporary)
        project = work / "consumer"
        project.mkdir()
        sdk = project / "swiftlys2-extension-sdk"
        sdk.mkdir()
        for directory in ("c", "cpp"):
            shutil.copytree(root / directory, sdk / directory)
        for header in EXPECTED_CPP_HEADERS:
            if not (sdk / "cpp/include/swiftlys2" / header).is_file():
                raise AssertionError(f"Expected C++ SDK header missing: {header}")
        shutil.copy2(root / "xmake.lua", sdk / "xmake.lua")
        shutil.copy2(root / "examples/c/main.c", project / "main.c")
        shutil.copy2(root / "examples/cpp/main.cpp", project / "main.cpp")
        (project / "unrelated.cpp").write_text(
            "#ifdef _MSVC_LANG\n"
            'static_assert(_MSVC_LANG == 201703L, "Consumer standard was changed");\n'
            "#else\n"
            'static_assert(__cplusplus == 201703L, "Consumer standard was changed");\n'
            "#endif\n"
            "int main() {}\n"
        )
        s2sdk_includes_lua = ", ".join(
            f'"{(s2sdk_dir / subdir).as_posix()}"' for subdir in S2SDK_INCLUDE_SUBDIRS
        )
        (project / "xmake.lua").write_text(
            'set_project("consumer")\n'
            'set_languages("cxx17")\n'
            'includes("swiftlys2-extension-sdk")\n'
            'target("unrelated")\n'
            '    set_kind("binary")\n'
            '    add_files("unrelated.cpp")\n'
            'target("consumer-c")\n'
            '    set_kind("shared")\n'
            '    set_filename("consumer-c" .. (is_plat("windows") and ".dll" or ".so"))\n'
            '    add_files("main.c")\n'
            '    add_deps("swiftlys2-c")\n'
            'target("consumer-cpp")\n'
            '    set_kind("shared")\n'
            '    set_filename("consumer-cpp" .. (is_plat("windows") and ".dll" or ".so"))\n'
            '    add_files("main.cpp")\n'
            '    add_deps("swiftlys2-cpp")\n'
            'target("consumer-cpp-am-s2sdk")\n'
            '    set_kind("shared")\n'
            '    set_filename("consumer-cpp-am-s2sdk" .. (is_plat("windows") and ".dll" or ".so"))\n'
            '    add_files("main.cpp")\n'
            '    add_deps("swiftlys2-cpp")\n'
            '    add_defines("USE_AM_S2SDK=1", "X64BITS", "PLATFORM_64BITS")\n'
            '    if is_plat("windows") then\n'
            '        add_defines("COMPILER_MSVC", "COMPILER_MSVC64", "WIN32", "WIN64", "_ITERATOR_DEBUG_LEVEL=0")\n'
            '    else\n'
            '        add_defines("COMPILER_GCC", "LINUX", "_LINUX", "POSIX", "GNUC", "_GLIBCXX_USE_CXX11_ABI=0")\n'
            '    end\n'
            f'    add_includedirs({s2sdk_includes_lua})\n'
        )
        env = os.environ.copy()
        env["XMAKE_GLOBALDIR"] = str(work / "global")

        def run(*arguments, cwd=project, capture=False):
            return subprocess.run([args.xmake, *arguments], cwd=cwd, env=env,
                                  check=True, text=True, capture_output=capture)

        run("f", "-y")
        targets = run("show", "-l", "targets", capture=True).stdout
        if any(name in targets for name in ("example-c", "example-cpp", "sdk-tests", "sdk-tests-am-s2sdk")):
            raise AssertionError("SDK examples or tests were enabled in a consumer.")
        run("-y")
        run("project", "-k", "compile_commands", "--lsp=cpptools")
        commands = json.loads((project / "compile_commands.json").read_text())
        if not commands:
            raise AssertionError("Compilation database is empty.")
        for entry in commands:
            arguments = entry.get("command") or " ".join(entry.get("arguments", []))
            if Path(entry["file"]).name == "main.cpp":
                if not any(flag in arguments for flag in
                           ("-std=c++23", "-std=gnu++23", "/std:c++latest",
                            "/std:c++23", "/std:c++23preview")):
                    raise AssertionError("The C++ SDK did not propagate C++23.")
            if Path(entry["file"]).name == "unrelated.cpp":
                if (str(sdk / "c/include") in arguments or str(sdk / "cpp/include") in arguments
                        or "-Werror" in arguments or "/WX" in arguments):
                    raise AssertionError("SDK settings leaked into an unrelated target.")
        suffix = ".dll" if os.name == "nt" else ".so"
        for target in ("consumer-c", "consumer-cpp", "consumer-cpp-am-s2sdk"):
            if not list((project / "build").rglob(target + suffix)):
                raise AssertionError(f"Expected {target} extension library was not generated.")

        # Verify standalone top-level SDK xmake build & test execution (sdk-tests + sdk-tests-am-s2sdk).
        standalone = work / "standalone"
        standalone.mkdir()
        for directory in ("c", "cpp", "examples", "tests"):
            shutil.copytree(root / directory, standalone / directory)
        link_or_copy_s2sdk(s2sdk_dir, standalone / "vendor/s2sdk")
        shutil.copy2(root / "xmake.lua", standalone / "xmake.lua")
        run("f", "-y", cwd=standalone)
        top_targets = run("show", "-l", "targets", capture=True, cwd=standalone).stdout
        for required in ("sdk-tests", "sdk-tests-am-s2sdk"):
            if required not in top_targets:
                raise AssertionError(f"Standalone xmake project is missing target: {required}")
        run("build", "-y", "sdk-tests", "sdk-tests-am-s2sdk", cwd=standalone)
        run("test", "-y", cwd=standalone)

    print("Xmake subdirectory integration, USE_AM_S2SDK, sdk-tests, C++23 and target isolation passed.")


if __name__ == "__main__":
    main()

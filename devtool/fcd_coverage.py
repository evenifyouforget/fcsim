"""Measure code coverage of all three .fcd implementations (C, Rust, Python).

Usage:
    python devtool/fcd_coverage.py [--only c|rust|python]

Outputs summaries to stdout and coverage_profiles/fcd/*_summary.txt,
detailed annotated listings to coverage_profiles/fcd/*_show.txt, and
HTML reports under coverage_html/fcd_{c,rust,python}/.
"""

from __future__ import annotations

import argparse
import importlib.util
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PROF_ROOT = ROOT / "coverage_profiles" / "fcd"
HTML_ROOT = ROOT / "coverage_html"
TEST_FILES = ("test/test_design_file.py", "test/test_design_file_but_evil.py")


def _run(
    cmd: list[str | Path],
    *,
    cwd: Path = ROOT,
    env: dict[str, str] | None = None,
    capture: bool = False,
) -> subprocess.CompletedProcess[str]:
    str_cmd = [str(c) for c in cmd]
    return subprocess.run(
        str_cmd,
        cwd=cwd,
        env=env,
        check=True,
        capture_output=capture,
        text=True,
    )


def _find_clang_llvm_tool(name: str) -> str:
    result = subprocess.run(
        ["clang", "--version"], capture_output=True, text=True, check=True
    )
    m = re.search(r"version (\d+)", result.stdout)
    if m:
        versioned = f"{name}-{m.group(1)}"
        if shutil.which(versioned):
            return versioned
    if shutil.which(name):
        return name
    for v in range(25, 13, -1):
        versioned = f"{name}-{v}"
        if shutil.which(versioned):
            return versioned
    raise RuntimeError(f"Could not find {name} or any versioned variant")


def _find_rust_llvm_tool(name: str) -> Path:
    libdir = Path(
        _run(["rustc", "--print", "target-libdir"], capture=True).stdout.strip()
    )
    tool = libdir.parent / "bin" / name
    if not tool.exists():
        raise RuntimeError(
            f"Missing {tool}; install with: rustup component add llvm-tools"
        )
    return tool


def _clean_dir(path: Path) -> None:
    shutil.rmtree(path, ignore_errors=True)
    path.mkdir(parents=True, exist_ok=True)


def measure_c() -> None:
    print("\n=== Measuring C coverage (src/design_file.c, src/fcd_tool.cpp) ===")
    _run(["scons", "fcd_tool_cov", "arena_test_cov"])

    prof_dir = PROF_ROOT / "c"
    _clean_dir(prof_dir)
    html_dir = HTML_ROOT / "fcd_c"
    _clean_dir(html_dir)

    tool_cov = ROOT / "fcd_tool_cov"
    arena_cov = ROOT / "arena_test_cov"
    env = {
        **os.environ,
        "FCD_TOOL": str(tool_cov),
        "LLVM_PROFILE_FILE": str(prof_dir / "%8m.profraw"),
    }

    scenarios = _run([arena_cov, "--list"], capture=True).stdout.split()
    for scenario in scenarios:
        _run([arena_cov, scenario], env=env, capture=True)

    _run([sys.executable, "-m", "pytest", *TEST_FILES, "-n", "auto", "-q"], env=env)

    profraws = sorted(prof_dir.glob("*.profraw"))
    if not profraws:
        raise RuntimeError(f"No .profraw files produced under {prof_dir}")
    profdata = prof_dir / "merged.profdata"
    llvm_profdata = _find_clang_llvm_tool("llvm-profdata")
    llvm_cov = _find_clang_llvm_tool("llvm-cov")

    _run([llvm_profdata, "merge", "-sparse", *profraws, "-o", profdata])

    # VariantDir("build/fcd_cov/", ".", True) compiles copies under build/fcd_cov/.
    cov_root = ROOT / "build" / "fcd_cov"
    sources = [cov_root / "src" / "design_file.c", cov_root / "src" / "fcd_tool.cpp"]
    common_args = [
        llvm_cov,
        None,
        tool_cov,
        f"-object={arena_cov}",
        f"-instr-profile={profdata}",
    ]

    summary = _run(
        [common_args[0], "report", *common_args[2:], *sources], capture=True
    ).stdout
    (PROF_ROOT / "c_summary.txt").write_text(summary)
    print(summary)

    show = _run(
        [common_args[0], "show", *common_args[2:], "--show-branches=count", *sources],
        capture=True,
    ).stdout
    (PROF_ROOT / "c_show.txt").write_text(show)

    _run(
        [
            common_args[0],
            "show",
            *common_args[2:],
            "--show-branches=count",
            "-format=html",
            f"-output-dir={html_dir}",
            *sources,
        ]
    )


def measure_rust() -> None:
    print("\n=== Measuring Rust coverage (fclib-rust/src/*.rs) ===")
    llvm_profdata = _find_rust_llvm_tool("llvm-profdata")
    llvm_cov = _find_rust_llvm_tool("llvm-cov")

    rust_dir = ROOT / "fclib-rust"
    prof_dir = PROF_ROOT / "rust"
    _clean_dir(prof_dir)
    html_dir = HTML_ROOT / "fcd_rust"
    _clean_dir(html_dir)
    target_dir = PROF_ROOT / "rust-target"
    target_dir.mkdir(parents=True, exist_ok=True)

    rust_env = {
        **os.environ,
        "CARGO_TARGET_DIR": str(target_dir),
        "RUSTFLAGS": "-C instrument-coverage",
        "LLVM_PROFILE_FILE": str(prof_dir / "%8m.profraw"),
    }

    build_msgs = _run(
        ["cargo", "build", "--message-format=json"],
        cwd=rust_dir,
        env=rust_env,
        capture=True,
    ).stdout
    test_msgs = _run(
        ["cargo", "test", "--no-run", "--message-format=json"],
        cwd=rust_dir,
        env=rust_env,
        capture=True,
    ).stdout

    rust_bin: Path | None = None
    rust_tests: list[Path] = []
    for line in build_msgs.splitlines() + test_msgs.splitlines():
        if not line.startswith("{"):
            continue
        msg = json.loads(line)
        exe = msg.get("executable")
        if not exe:
            continue
        exe_path = Path(exe)
        if msg.get("profile", {}).get("test"):
            if exe_path not in rust_tests:
                rust_tests.append(exe_path)
        elif "bin" in msg.get("target", {}).get("kind", []):
            rust_bin = exe_path

    if rust_bin is None or not rust_bin.exists():
        raise RuntimeError("Could not locate instrumented fclib-rust binary")

    for test_exe in rust_tests:
        _run([test_exe], cwd=rust_dir, env=rust_env)

    pytest_env = {
        **rust_env,
        "FCD_RUST_BIN": str(rust_bin),
    }
    _run(
        [sys.executable, "-m", "pytest", *TEST_FILES, "-n", "auto", "-q"], env=pytest_env
    )

    profraws = sorted(prof_dir.glob("*.profraw"))
    if not profraws:
        raise RuntimeError(f"No .profraw files produced under {prof_dir}")
    profdata = prof_dir / "merged.profdata"
    _run([llvm_profdata, "merge", "-sparse", *profraws, "-o", profdata])

    sources = sorted((rust_dir / "src").glob("*.rs"))
    obj_args = [rust_bin, *(f"-object={t}" for t in rust_tests)]
    summary = _run(
        [llvm_cov, "report", *obj_args, f"-instr-profile={profdata}", *sources],
        capture=True,
    ).stdout
    (PROF_ROOT / "rust_summary.txt").write_text(summary)
    print(summary)

    show = _run(
        [llvm_cov, "show", *obj_args, f"-instr-profile={profdata}", *sources],
        capture=True,
    ).stdout
    (PROF_ROOT / "rust_show.txt").write_text(show)

    _run(
        [
            llvm_cov,
            "show",
            *obj_args,
            f"-instr-profile={profdata}",
            "-format=html",
            f"-output-dir={html_dir}",
            *sources,
        ]
    )


def measure_python() -> None:
    print("\n=== Measuring Python coverage (test/fcd_ref.py) ===")
    if importlib.util.find_spec("coverage") is None:
        raise RuntimeError(
            "Python package 'coverage' is not installed; install it into this Python environment"
        )

    prof_dir = PROF_ROOT / "py"
    _clean_dir(prof_dir)
    html_dir = HTML_ROOT / "fcd_python"
    _clean_dir(html_dir)
    cov_data = prof_dir / ".coverage"

    # 1. Subprocess calls to test/fcd_ref.py across the xdist suite.
    sub_env = {**os.environ, "FCD_PY_COV_DATA": str(cov_data)}
    _run(
        [sys.executable, "-m", "pytest", *TEST_FILES, "-n", "auto", "-q"], env=sub_env
    )

    # 2. Direct in-process fcd_ref.parse() calls in the two fast unit tests.
    _run(
        [
            sys.executable,
            "-m",
            "coverage",
            "run",
            "--branch",
            "--parallel-mode",
            f"--data-file={cov_data}",
            "-m",
            "pytest",
            *TEST_FILES,
            "-k",
            "test_mutations_actually_reject_some_files or test_evil_fuzzer_hits_valid_and_invalid_nonempty_designs or test_fcd_ref_non_ascii_int",
            "-q",
        ]
    )

    shards = sorted(prof_dir.glob(".coverage.*"))
    if not shards and not cov_data.exists():
        raise RuntimeError(f"No Python coverage data written under {prof_dir}")

    _run(
        [
            sys.executable,
            "-m",
            "coverage",
            "combine",
            f"--data-file={cov_data}",
            *[str(s) for s in shards],
        ]
    )

    summary = _run(
        [
            sys.executable,
            "-m",
            "coverage",
            "report",
            f"--data-file={cov_data}",
            "--include=*/test/fcd_ref.py",
            "--show-missing",
        ],
        capture=True,
    ).stdout
    (PROF_ROOT / "py_summary.txt").write_text(summary)
    print(summary)

    _run(
        [
            sys.executable,
            "-m",
            "coverage",
            "html",
            f"--data-file={cov_data}",
            "--include=*/test/fcd_ref.py",
            "-d",
            str(html_dir),
        ]
    )


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--only",
        choices=("c", "rust", "python"),
        help="Measure only one implementation instead of all three.",
    )
    args = parser.parse_args()

    PROF_ROOT.mkdir(parents=True, exist_ok=True)
    targets = (args.only,) if args.only else ("c", "rust", "python")
    runners = {"c": measure_c, "rust": measure_rust, "python": measure_python}
    for name in targets:
        runners[name]()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

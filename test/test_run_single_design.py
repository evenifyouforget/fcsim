import os
import subprocess
from pathlib import Path

import pytest

BINARY = Path(__file__).parent.parent / "run_single_design"
# the same with the x87 FSIN/FCOS emulation for large angles (#13, #191)
FSIN_EMU_BINARY = Path(__file__).parent.parent / "run_single_design_fsin_emu"
BINARIES = [BINARY, FSIN_EMU_BINARY]

# Each case: (description, stdin_str, expected_solve_tick, expected_end_tick)
# max_ticks, num_blocks, [type_id, index, x, y, w, h, angle, joint1, joint2], build_area(x,y,w,h), goal_area(x,y,w,h)
CASES = [
    (
        "goal_rect_inside_goal_area",
        "10 1  4 1 0 0 20 20 0 -1 -1  0 0 10000 10000  0 0 10000 10000",
        1,
        1,
    ),
    (
        "goal_rect_outside_goal_area",
        "10 1  4 1 5000 0 20 20 0 -1 -1  0 0 10000 10000  0 0 400 400",
        -1,
        10,
    ),
    (
        "goal_rect_too_big_for_goal_area",
        "10 1  4 1 0 0 200 200 0 -1 -1  0 0 10000 10000  0 0 1 1",
        -1,
        10,
    ),
]


def pytest_generate_tests(metafunc):
    if "case" in metafunc.fixturenames:
        metafunc.parametrize("case", CASES, ids=[c[0] for c in CASES])
    if "binary" in metafunc.fixturenames:
        metafunc.parametrize("binary", BINARIES, ids=[b.name for b in BINARIES])


def test_run_single_design(case, binary):
    description, stdin_str, expected_solve_tick, expected_end_tick = case
    result = subprocess.run(
        [str(binary)],
        input=stdin_str,
        capture_output=True,
        text=True,
        timeout=10,
    )
    assert result.returncode == 0, (
        f"{binary.name} exited with code {result.returncode}\n"
        f"stderr: {result.stderr}"
    )
    lines = result.stdout.strip().splitlines()
    assert len(lines) == 2, f"Expected 2 output lines, got: {result.stdout!r}"
    solve_tick, end_tick = int(lines[0]), int(lines[1])
    assert (
        solve_tick == expected_solve_tick
    ), f"solve_tick: expected {expected_solve_tick}, got {solve_tick}"
    assert (
        end_tick == expected_end_tick
    ), f"end_tick: expected {expected_end_tick}, got {end_tick}"


# D12729104 from ftlib: its first block has an angle of 90444, past where the
# original game switches to the x87 fsin, so the fsin emulation build gives a
# different answer from run_single_design. The design is chaotic, so the exact
# ticks depend on the platform (aarch64 with and without fused multiply-add and
# the x86 CI runner all differ), and only that the two binaries disagree is
# checked. The original game's tick, 2829, is what the emulation build gives
# without FMA on aarch64.
LARGE_ANGLE_STDIN = (
    "3829 8 "
    "5 1 138.14999999999995 144.95000000000005 40.0 40.0 90444.07037058652 -1 -1 "
    "8 2 357.15 152.9 40.0 40.0 0.0 -1 -1 "
    "10 3 316.075 198.25 165.73410180165098 8.0 0.05856094965141881 -1 -1 "
    "9 4 377.975 168.0 81.62574655095044 4.0 -2.1062783737541664 3 2 "
    "9 5 295.25 173.15 130.25624745093805 4.0 2.8254259207420755 2 3 "
    "10 6 216.55 169.45 20.0 8.0 0.0 -1 -1 "
    "9 7 220.9 136.15 20.0 4.0 0.0 -1 -1 "
    "1 1007 37.64999999999998 3773.8 7135.6 7135.6 0.0 -1 -1 "
    "15.5 -90.85 1879.2 899.7 "
    "150.7 693.65 3962.2 997.2"
)


def test_large_angle_uses_fsin_emulation_only_in_its_binary():
    results = {}
    for program in BINARIES:
        result = subprocess.run(
            [str(program)],
            input=LARGE_ANGLE_STDIN,
            capture_output=True,
            text=True,
            timeout=20,
        )
        assert result.returncode == 0, result.stderr
        solve_tick, end_tick = result.stdout.split()
        assert solve_tick == end_tick and int(solve_tick) > 0, result.stdout
        results[program.name] = solve_tick
    assert results["run_single_design"] != results["run_single_design_fsin_emu"], (
        f"both binaries gave {results}: the fsin emulation isn't in the new one"
    )


def _run(stdin_str, env):
    return subprocess.run(
        [str(BINARY)],
        input=stdin_str,
        capture_output=True,
        text=True,
        timeout=10,
        env=env,
    )


def test_tick_trace_is_opt_in():
    # 10 ticks of one block, never solves
    stdin_str = CASES[1][1]
    env = {k: v for k, v in os.environ.items() if k != "FCSIM_TRACE"}
    quiet = _run(stdin_str, env)
    traced = _run(stdin_str, {**env, "FCSIM_TRACE": "1"})
    assert quiet.returncode == 0 and traced.returncode == 0
    # the trace only goes to stderr, results are unaffected
    assert quiet.stdout == traced.stdout
    assert "Tick " not in quiet.stderr
    tick_lines = [
        line for line in traced.stderr.splitlines() if line.startswith("Tick ")
    ]
    assert tick_lines == [f"Tick {t}" for t in range(10)]


XML_BINARY = Path(__file__).parent.parent / "run_single_design_xml"

GOAL_RECT_XML = """<?xml version="1.0"?><retrieveLevel><level>
{level_blocks}
<playerBlocks><JointedDynamicRectangle id="0"><rotation>0</rotation>
<position><x>0</x><y>0</y></position><width>20</width><height>20</height>
<goalBlock>true</goalBlock><joints/></JointedDynamicRectangle></playerBlocks>
<start><position><x>0</x><y>0</y></position><width>400</width><height>400</height></start>
<end><position><x>0</x><y>0</y></position><width>400</width><height>400</height></end>
</level></retrieveLevel>"""

# XML that leaves parts of the level unset (#183): (description, stdin, solve, end)
XML_CASES = [
    ("not_xml", "hello", -1, 5),
    ("empty_input", "", -1, 5),
    (
        "self_closing_level_blocks",
        GOAL_RECT_XML.format(level_blocks="<levelBlocks/>"),
        1,
        1,
    ),
    ("no_level_blocks", GOAL_RECT_XML.format(level_blocks=""), 1, 1),
    ("truncated", GOAL_RECT_XML.format(level_blocks="")[:300], -1, 5),
]


def test_run_single_design_xml_incomplete_level():
    for description, stdin_str, solve, end in XML_CASES:
        result = subprocess.run(
            [str(XML_BINARY), "5"],
            input=stdin_str,
            capture_output=True,
            text=True,
            timeout=10,
        )
        assert result.returncode == 0, f"{description}: exit {result.returncode}"
        assert result.stdout.split() == [str(solve), str(end)], description

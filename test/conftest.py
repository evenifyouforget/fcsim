import fcntl
import os
import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).parent.parent
RUST_DIR = ROOT / "fclib-rust"


@pytest.fixture(scope="session")
def build_rust_binary(
    tmp_path_factory: pytest.TempPathFactory, request: pytest.FixtureRequest
) -> Path:
    override = os.environ.get("FCD_RUST_BIN")
    if override:
        return Path(override).resolve()

    basetemp = tmp_path_factory.getbasetemp()
    shared_tmp = basetemp.parent if hasattr(request.config, "workerinput") else basetemp
    lock_path = shared_tmp / "fclib-rust-build.lock"
    done_path = shared_tmp / "fclib-rust-build.ok"

    with open(lock_path, "w") as lock_file:
        fcntl.flock(lock_file, fcntl.LOCK_EX)
        if not done_path.exists():
            proc = subprocess.run(
                ["cargo", "build", "--release"],
                cwd=RUST_DIR,
            )
            assert proc.returncode == 0
            done_path.write_text("ok\n")
    return RUST_DIR / "target" / "release" / "fclib-rust"

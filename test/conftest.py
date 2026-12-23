import subprocess
from pathlib import Path
import pytest

ROOT = Path(__file__).parent.parent
RUST_DIR = ROOT / "fclib-rust"


@pytest.fixture(scope="session", autouse=True)
def build_rust_binary(request):
    proc = subprocess.run(
        ["cargo", "build", "--release"],
        cwd=RUST_DIR,
    )
    assert proc.returncode == 0

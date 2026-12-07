#!/usr/bin/env bash
# Install system depencences by running
cat requirements.system | xargs sudo apt install -y
# Additional dependencies for npm
sudo npm install --global prettier
# Additional dependencies for rust
# TODO switch to nightly. needed for const generics
curl https://sh.rustup.rs -sSf | sh -s -- -y
# Many OS's forbid touching the global python, so we use venv
python3 -m venv .venv
source .venv/bin/activate
python3 -m pip install ruff prek scons pytest pytest-xdist

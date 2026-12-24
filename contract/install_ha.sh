#!/bin/sh
# Install Home Assistant core, pytest-homeassistant and the integration requirements
# for one Home Assistant version, all under core's own constraints file.
# Usage: sh install_ha.sh <version>      (run from any directory; used by the Dockerfile and CI)
set -eu

version="$1"
here="$(cd "$(dirname "$0")" && pwd)"

# Core first, without dependencies: its wheel carries package_constraints.txt, and
# without those pins pip resolves newer transitive packages that the test fixtures
# of pytest-homeassistant cannot patch (seen: habluetooth 10 instead of 7.2.1).
pip install --no-deps "homeassistant==${version}"
constraints="$(python -c 'import importlib.util as u; print(u.find_spec("homeassistant").submodule_search_locations[0])')/package_constraints.txt"

pip install -c "${constraints}" "homeassistant==${version}" -r "${here}/requirements-ha-${version}.txt"
python "${here}/ha_requirements.py" mqtt recorder > /tmp/hakit-integration-requirements.txt
pip install -c "${constraints}" -r /tmp/hakit-integration-requirements.txt

FROM python:3.14-slim@sha256:6d1ef73b35eb9aa9e2e268517bc82e2e8ec7a74dbac397b46c70b020331084d0

ARG HA_VERSION=2026.12.3
ENV PIP_DISABLE_PIP_VERSION_CHECK=1 PIP_ROOT_USER_ACTION=ignore PIP_NO_CACHE_DIR=1 PYTHONDONTWRITEBYTECODE=1

COPY install_ha.sh ha_requirements.py requirements-ha-${HA_VERSION}.txt /opt/hakit-contract/
RUN sh /opt/hakit-contract/install_ha.sh "${HA_VERSION}"

# git: tools/check_secrets.py lists the tracked files of the mounted project with it.
RUN apt-get update && apt-get install -y --no-install-recommends git \
    && rm -rf /var/lib/apt/lists/* && git config --system --add safe.directory '*'

COPY pyproject.toml /opt/hakit-contract/
COPY hakit_contract /opt/hakit-contract/hakit_contract
RUN pip install --no-deps /opt/hakit-contract && pip check

# Home Assistant must be imported before any plugin imports httpx (respx does). Pytest loads plugins in
# directory order, which differs between machines, so this one is named to go first.
ENV PYTEST_ADDOPTS="-p pytest_homeassistant"

WORKDIR /work

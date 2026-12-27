# HA-Device-Kit

Shared rules, firmware library, test fakes, contract-test harness, CI and templates for a small
fleet of home-made Home Assistant devices (MQTT device discovery). Public repository: no
personal data, no network names, no addresses, no credentials, ever.

Read in this order: `docs/RULES.md` (the rule set, "rule N.M"), `docs/INTERFACES.md` (every
public name), `docs/EXPERIMENTS.md` (what Home Assistant really does and how it was proven),
`docs/ADOPTING.md` and `docs/MIGRATION-CHECKLIST.md` (how a device adopts the kit).

Work with the `superpowers` plugin, here and in every project on the kit (rule 11.7): invoke the skill that
fits before starting. The owner's instructions and the rules in this repository come before the plugin.

## Layout

| Path | What |
|---|---|
| `src/hakit/` | header-only C++17 library; pure except `esp/platform.h` |
| `src/hakit/testing/` | fakes for host tests (clock, broker, PubSubClient, flash, RTC, golden files) |
| `test/` | Unity tests, run on the host (`native`) |
| `examples/mains_minimal/` | a complete class M device; its logic runs in `test/test_scenario_mains` |
| `contract/hakit_contract/` | Python: contract loader, lint, standard tests, replay, pytest plugin |
| `contract/experiments/`, `contract/tests/` | experiments against Home Assistant core; tests of the harness itself |
| `testbed/` | isolated Home Assistant + Mosquitto for the migration rehearsal |
| `tools/` | `check_secrets.py`, `check_version.py`, `check_template.py`, `flash_image.py` (OTA upload of a prebuilt image, e.g. a rollback) |
| `templates/` | files a project copies |
| `.github/workflows/` | `ci.yml` (this repository), `device-ci.yml` (reusable, called by projects) |

## Commands

If `pio` is not on PATH: `~/.platformio/penv/Scripts/pio.exe`. CI installs PlatformIO 6.2.0. Windows is also blind to what a 64-bit `long` and gcc 13 with `-Werror`
find: before a release run the native tests on Linux too, with 6.2.0 in a virtual environment and
`PLATFORMIO_CORE_DIR` set to a folder of its own (the shared `~/.platformio` stays as it is). Native tests
run with the repository root as the working directory.

```powershell
pio test -e native                                   # layers 1 and 2
pio test -e native -f test_mqtt_link                 # one suite
pio run -e example_d1_mini -e example_esp32 -e example_d1_mini_pubsubclient2 -e example_esp32_pubsubclient2
$env:HAKIT_UPDATE_GOLDEN=1; pio test -e native -f test_discovery -f test_scenario_mains; Remove-Item Env:HAKIT_UPDATE_GOLDEN

docker build -t hakit-contract:dev contract                                             # Home Assistant 2026.12.3
docker build -t hakit-contract:dev-2026.12.2 --build-arg HA_VERSION=2026.12.2 contract
docker run --rm -v "${PWD}:/work" -w /work hakit-contract:dev pytest contract/experiments contract/tests examples/mains_minimal/contract -q
docker run --rm -v "${PWD}:/work" -w /work hakit-contract:dev python -m hakit_contract.lint examples/mains_minimal/contract

python tools/check_secrets.py .
python tools/check_version.py --tag v1.0.0 --kit
python tools/check_template.py --show
```

The image holds an installed copy of `contract/hakit_contract`: after editing the package,
rebuild the image or mount the source over it.

## Invariants

- **The public interface is frozen per major version.** Everything in `docs/INTERFACES.md`. A
  change there is a change for every project on the kit.
- **`test/test_discovery/expected_m.json` and `expected_b.json` define what the macros emit.** A
  macro change that alters them for unchanged input is a major change.
- **No board header outside `src/hakit/esp/`.** Everything else compiles on the host and takes
  time as a `uint32_t` argument; all time comparisons are by subtraction (rollover-safe).
- **No heap, no `String`, no exceptions** in the library (the fakes under `testing/` may use the
  standard library).
- **Test first.** A behaviour change starts with a failing test. A claim about Home Assistant is
  settled by an experiment in `contract/experiments/` and recorded in `docs/EXPERIMENTS.md`; a
  statement that was only read in source code is labelled "code-read, not run".
- **Broker login: one login per device, the user name equals the slug** (rule 10.8). There is no
  shared device user and no `MQTT_USER` setting. The device needs write access to `<slug>/#`
  (including its own `/set` topics, which it clears on connect) and to its discovery topic, and
  read access to `<slug>/#` and `homeassistant/status`.
- **No secrets.** Example values are `***`. Never open or print a `platformio_override.ini`,
  `secrets.h`, `credentials.h`, `.env` or `.vscode/c_cpp_properties.json` of any project.
- **The testbed network stays `internal`.** Nothing in this repository contacts a real device, a
  real broker or a real Home Assistant. `hakit_contract.replay` refuses every host except
  `mosquitto`, `localhost` and `127.0.0.1`.
- English in code, comments and documents. Conventional commits.

## Versioning and release

- Semantic versioning. **Major:** a removed or changed public name or signature, a change in what
  a macro emits for unchanged input, a breaking change of the `expected.yaml` schema, a raised
  minimum Home Assistant version. **Minor:** additions. **Patch:** fixes that change no golden
  file of any project.
- The version lives in `library.json`, `src/hakit/version.h` and `contract/pyproject.toml`;
  `tools/check_version.py --kit` keeps them equal. The tag in `templates/` and in
  `device-ci.yml` (`kit_ref` default) follows.
- `CHANGELOG.md` in Keep a Changelog format; a major release has a **Migration** section.
- Release: update the versions and the changelog; `chore: release vX.Y.Z`;
  `git push origin main` and wait for a green CI run; only then
  `git tag -a vX.Y.Z -m "vX.Y.Z"`, `git push origin vX.Y.Z` and wait for the tag's CI run; `gh release create vX.Y.Z --notes-file <changelog section>`. No binaries. A published tag
  is never moved or reused. Pushing and publishing are the owner's decision.
- A new Home Assistant version: add `contract/requirements-ha-<version>.txt`
  (`contract/ha_requirements.py`), add it to both CI matrices, run every layer.

## Findings worth remembering

- `pip install pytest-homeassistant` alone is not a working environment; use
  `contract/install_ha.sh <version>` (constraints file plus integration requirements).
- A pytest plugin must not import Home Assistant at import time.
- `respx` imports `httpx`, and Home Assistant refuses to start after that. Plugins load in directory order,
  so it fails on some machines only: `PYTEST_ADDOPTS="-p pytest_homeassistant"` (Dockerfile, both workflows).
- The contract harness injects messages behind a mocked client: nothing about SUBSCRIBE timing can
  be tested there. That is what the testbed probe is for (EXPERIMENTS b4).
- Home Assistant applies `def_ent_id` again whenever a deleted registry entry is restored: the
  `HA_OID_` overrides are permanent (e9). `migrate_discovery` is never used.
- PubSubClient (both versions) returns false after a short socket write while still connected,
  with half a packet on the wire: the port closes the socket. A packet refused up front for its
  size (nothing written) leaves the connection open.
- PubSubClient3 3.3.2 streams a publish through its buffer (only 7 + topic must fit); 2.8.0 needs
  the whole packet in the buffer. Both drop incoming packets larger than the buffer silently.
- Arduino-ESP32 2.0.17: `WiFiClient::availableForWrite()` always returns 0, `setTimeout()` takes
  seconds, a write can block about 10 s.
- ESP8266: the TCP send buffer is 1072 bytes in the default lwIP variant.
- `static const char[] PROGMEM` is not usable in a constant expression: build-time checks of the
  payload run on the string literal.
- Git Bash rewrites `/work/...` arguments of `docker run`; use PowerShell or `MSYS_NO_PATHCONV=1`.
- `unistd.h` declares `link()`: do not name a global `link`.

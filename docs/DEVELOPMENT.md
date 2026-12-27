# Development

## Running the tests

```powershell
pio test -e native                                  # unit and scenario tests on the host
pio run -e example_d1_mini -e example_esp32         # compile checks, nothing is flashed
pio run -e example_d1_mini_pubsubclient2 -e example_esp32_pubsubclient2

docker build -t hakit-contract:dev contract         # Home Assistant core in a container
docker run --rm -v "${PWD}:/work" -w /work hakit-contract:dev pytest contract/experiments contract/tests examples/mains_minimal/contract -q
docker run --rm -v "${PWD}:/work" -w /work hakit-contract:dev python -m hakit_contract.lint examples/mains_minimal/contract

python tools/check_secrets.py .                     # no credentials in tracked files
python tools/check_version.py --tag v1.0.0 --kit    # the three version numbers agree
python tools/check_template.py --show               # how the template resolves its override file
```

## The contract harness

A project keeps a folder `contract/` with `discovery.json` (written by its native golden test),
`expected.yaml` (what Home Assistant must make of it) and a two-line `test_contract.py`. The
standard tests announce the payload to real Home Assistant core code and check the entities,
their metadata, state samples, availability, expiry, controls, events and removal; the lint
checks the payload against the rule set. A rule that does not apply to a device is waived in
`lint_waivers.yaml` with a reason, and a waiver that matches nothing fails. Schema and commands:
`docs/INTERFACES.md`, section 4.

Golden files (`*.json`) are compared byte by byte and kept with LF line ends; a file ends with
one line feed. `HAKIT_UPDATE_GOLDEN=1` rewrites them, `HAKIT_PROJECT_DIR` sets the directory
relative paths start from (default: the working directory, which is the project root under
`pio test`). A project's native environment needs `-DUNITY_INCLUDE_DOUBLE` for assertions on
`double` values.

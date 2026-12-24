# Changelog

All notable changes to this project are documented in this file.
The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Added

- Contract-test environment (`contract/`) on `pytest-homeassistant` and the experiments that settle
  the Home Assistant claims of the rule set (`docs/EXPERIMENTS.md`).
- The English rule set (`docs/RULES.md`).
- PlatformIO library skeleton and the first pure headers: `version.h`, `pgm.h`, `crc32.h`,
  `ids.h`, `config_check.h`, `parse.h`, `json_state.h`, with native unit tests.

<!-- Template of a project's README.md, rule 11.8 of docs/RULES.md. Replace every {...}, keep the order of
     the sections and delete all comments. What is marked "Optional" is left out when there is nothing to
     say; do not write "none". -->
# {Device name}
[![ESP8266](https://img.shields.io/badge/ESP-8266-000000.svg?longCache=true&style=flat&colorA=AA101F)](https://www.espressif.com/en/products/socs/esp8266) [![Build with PlatformIO](https://img.shields.io/badge/Build%20with-PlatformIO-orange)](https://platformio.org/) [![License: MIT](https://img.shields.io/badge/License-MIT-brightgreen.svg)](https://opensource.org/licenses/MIT)

{What it is and what it does, the board and the main parts: two or three sentences.}

<!-- Optional. One picture, about 1000 px wide, without EXIF and GPS data. -->
![{What the picture shows}](docs/images/{device}.jpg)

## Features
- **{Feature}**: {one line}.

## Quick start
<!-- Optional: a danger to people or hardware comes first, in bold: before the step it belongs to. -->
1. Install [PlatformIO](https://platformio.org/).
2. Copy `platformio_override.ini.example` to `platformio_override.ini` and fill in every `***`. The file is git-ignored because it holds passwords.
3. Create the broker login `{slug}` with the password you set. Home Assistant must be {version} or newer.
4. Build and flash over USB: `pio run -e {USB environment} -t upload`.
5. {What the user sees when it works.}

Later updates can go over the air: `pio run -e {OTA environment} -t upload`. The upload listens on TCP port 41000 of the computer; let the router and the firewall through to it.

All settings: [docs/settings.md](docs/settings.md).

## Home Assistant
<!-- Optional: not for a project without entities. -->
The device announces itself through MQTT discovery; no YAML is needed.

| Entity | Key | Meaning |
|---|---|---|
| {Name} | `{key}` | {Meaning, unit, range} |

Topics, messages and automations: [docs/home-assistant.md](docs/home-assistant.md).

## Known issues
<!-- Optional. The symptom in bold, then what to do. A cause nobody has confirmed is called unconfirmed. -->
- **{Symptom}.** {What to do}, see [Troubleshooting](docs/troubleshooting.md).

## Documentation
<!-- Only the pages that exist. -->
| Page | What is in it |
|---|---|
| [Hardware](docs/hardware.md) | {Wiring, parts, photos} |
| [Settings](docs/settings.md) | {Build-time settings, WiFi, updates, recovery} |
| [Home Assistant](docs/home-assistant.md) | {Topics, messages, automations, upgrading} |
| [Troubleshooting](docs/troubleshooting.md) | {What to check when something does not work} |
| [Development](docs/development.md) | {Tests, code layout, hardware checklist} |
| [Changelog](CHANGELOG.md) | What changed in each version |

## Dependencies
Installed by PlatformIO, pinned in `platformio.ini`: {names with versions}.

## Credits
<!-- Optional: only for work of others: link, author, license, and what was taken. -->
[{Title}]({link}) by {author}, licensed under {license}: {what was taken}.

## Copyright
Copyright (c) {year} Sen Morgan. Licensed under the MIT license, see [LICENSE](LICENSE).

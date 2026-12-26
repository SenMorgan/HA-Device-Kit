"""tools/check_secrets.py and tools/check_version.py.

The forbidden lines are assembled from pieces so that this file passes the check it tests.
"""

from __future__ import annotations

import hashlib
from pathlib import Path
import subprocess
import sys

import pytest

TOOLS = Path(__file__).parents[2] / "tools"
PW = "PASS" + "WORD"
SECRET = "hunter" + "2-very-secret"


def run(tool: str, *args: str, cwd: Path | None = None) -> subprocess.CompletedProcess:
    return subprocess.run([sys.executable, str(TOOLS / tool), *args], capture_output=True, text=True, check=False, cwd=cwd)


def git(repo: Path, *args: str) -> None:
    subprocess.run(["git", "-c", "user.name=t", "-c", "user.email=t@example.invalid", *args],
                   cwd=repo, check=True, capture_output=True)


@pytest.fixture
def tmp_git_repo(tmp_path: Path) -> Path:
    git(tmp_path, "init", "-q")
    (tmp_path / "README.md").write_text("hello\n", encoding="utf-8")
    git(tmp_path, "add", "README.md")
    return tmp_path


def track(repo: Path, name: str, text: str) -> None:
    path = repo / name
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")
    git(repo, "add", "-f", name)


GOOD = [
    f"build_flags = '-DWIFI_{PW}=\"***\"' '-DMQTT_{PW}=\"\"' -DMQTT_PORT=1883",
    f"    '-DOTA_{PW}=\"${{override.ota_password}}\"'",
    "upload_flags = --port=8266 --host_port=41000 --auth=${override.ota_password}",
    "upload_flags = --auth=***",
    "ota_password = ***",
    "wifi_ssid =",
    f"#define WIFI_{PW} \"***\"",
    f"#ifndef MQTT_{PW}",
    f"HAKIT_REQUIRE_STRING(WIFI_{PW});",
    f"const char* password = options.password;   // code that only names the setting",
    f"WiFi.begin(WIFI_SSID, WIFI_{PW});",
    "'-DWIFI_SSID=\"***\"'",
    f"api_password: !secret api_{PW.lower()}",
]


def test_placeholder_and_empty_values_pass(tmp_git_repo):
    track(tmp_git_repo, "platformio.ini", "\n".join(GOOD) + "\n")
    track(tmp_git_repo, "platformio_override.ini.example", "[override]\nota_password = ***\nbuild_flags =\n    '-DWIFI_SSID=\"***\"'\n")
    track(tmp_git_repo, "src/main.cpp", "\n".join(GOOD) + "\n")
    result = run("check_secrets.py", str(tmp_git_repo))
    assert result.returncode == 0, result.stdout + result.stderr


BAD = [
    ("platformio.ini", f"build_flags = '-DWIFI_{PW}=\"{SECRET}\"'"),
    ("platformio.ini", f"build_flags = -DMQTT_{PW}=\\\"{SECRET}\\\""),
    ("platformio.ini", f"build_flags = -D OTA_{PW}={SECRET}"),
    ("platformio.ini", f"build_flags = '-DWIFI_{PW}_2=\"{SECRET}\"'"),
    ("platformio.ini", f"build_flags = '-DWIFI_SSID=\"{SECRET}\"'"),
    ("platformio.ini", f"upload_flags = --port=8266 --auth={SECRET}"),
    ("platformio.ini", f"upload_flags =\n    --auth\n    {SECRET}"),
    ("platformio.ini", f"ota_password = {SECRET}"),
    ("platformio_override.ini.example", f"[override]\nwifi_ssid = {SECRET}"),
    ("include/config.h", f"#define MQTT_{PW} \"{SECRET}\""),
    ("include/config.h", f"#  define WIFI_SSID   \"{SECRET}\""),
    ("device.yaml", f"wifi:\n  password: \"{SECRET}\""),
    ("device.yaml", f"ota:\n  - platform: esphome\n    password: {SECRET}"),
]


@pytest.mark.parametrize("name,text", BAD, ids=[f"{n}-{i}" for i, (n, _) in enumerate(BAD)])
def test_real_value_fails_without_printing_it(tmp_git_repo, name, text):
    track(tmp_git_repo, name, text + "\n")
    result = run("check_secrets.py", str(tmp_git_repo))
    assert result.returncode == 1, result.stdout + result.stderr
    assert name in result.stdout
    assert SECRET not in result.stdout + result.stderr


@pytest.mark.parametrize("name", ["platformio_override.ini", "include/secrets.h", "lib/x/credentials.h", ".env",
                                  ".vscode/c_cpp_properties.json", ".vscode/launch.json"])
def test_tracked_secret_file_fails(tmp_git_repo, name):
    track(tmp_git_repo, name, "anything\n")
    result = run("check_secrets.py", str(tmp_git_repo))
    assert result.returncode == 1
    assert name in result.stdout


def test_untracked_override_file_is_ignored(tmp_git_repo):
    (tmp_git_repo / "platformio_override.ini").write_text(f"ota_password = {SECRET}\n", encoding="utf-8")
    (tmp_git_repo / ".vscode").mkdir()
    (tmp_git_repo / ".vscode" / "c_cpp_properties.json").write_text(f'"WIFI_{PW}=\\"{SECRET}\\""', encoding="utf-8")
    result = run("check_secrets.py", str(tmp_git_repo))
    assert result.returncode == 0, result.stdout + result.stderr
    # ... and it is never opened: the tool reads tracked files only.


def test_default_root_is_the_current_directory(tmp_git_repo):
    track(tmp_git_repo, "platformio.ini", f"upload_flags = --auth={SECRET}\n")
    assert run("check_secrets.py", cwd=tmp_git_repo).returncode == 1


def test_binary_files_are_skipped(tmp_git_repo):
    path = tmp_git_repo / "image.bin"
    path.write_bytes(b"\x00\xff\xfe" + f"-DWIFI_{PW}=x".encode() + bytes(range(256)))
    git(tmp_git_repo, "add", "image.bin")
    assert run("check_secrets.py", str(tmp_git_repo)).returncode == 0


def test_outside_a_git_repository_is_an_error(tmp_path):
    result = run("check_secrets.py", str(tmp_path))
    assert result.returncode == 2


def test_the_kit_itself_is_clean():
    result = run("check_secrets.py", str(TOOLS.parent))
    assert result.returncode == 0, result.stdout


# ---- check_version -----------------------------------------------------------------------------

def make_kit(root: Path, library: str, header: str, package: str) -> None:
    (root / "src" / "hakit").mkdir(parents=True)
    (root / "contract").mkdir()
    (root / "library.json").write_text(f'{{"name": "HA-Device-Kit", "version": "{library}"}}', encoding="utf-8")
    (root / "src" / "hakit" / "version.h").write_text(f'#pragma once\n#define HAKIT_VERSION "{header}"\n', encoding="utf-8")
    (root / "contract" / "pyproject.toml").write_text(f'[project]\nname = "hakit-contract"\nversion = "{package}"\n',
                                                     encoding="utf-8")


def test_version_match_and_mismatch(tmp_path):
    make_kit(tmp_path, "1.2.3", "1.2.3", "1.2.3")
    assert run("check_version.py", "--tag", "v1.2.3", "--kit", "--root", str(tmp_path)).returncode == 0
    wrong_tag = run("check_version.py", "--tag", "v1.2.4", "--kit", "--root", str(tmp_path))
    assert wrong_tag.returncode == 1 and "1.2.4" in wrong_tag.stdout

    for number, versions in enumerate((("1.2.4", "1.2.3", "1.2.3"), ("1.2.3", "1.2.4", "1.2.3"), ("1.2.3", "1.2.3", "1.2.4"))):
        root = tmp_path / str(number)
        root.mkdir()
        make_kit(root, *versions)
        result = run("check_version.py", "--tag", "v1.2.3", "--kit", "--root", str(root))
        assert result.returncode == 1, versions


def test_version_of_a_project_define(tmp_path):
    (tmp_path / "lib" / "defs").mkdir(parents=True)
    (tmp_path / "lib" / "defs" / "def.h").write_text('#define HAKIT_SLUG "x"\n#define HAKIT_FW_VERSION    "2.0.0"\n', encoding="utf-8")
    ok = run("check_version.py", "--tag", "v2.0.0", "--define", "HAKIT_FW_VERSION", "--file", "lib/defs/def.h",
             "--root", str(tmp_path))
    assert ok.returncode == 0, ok.stdout + ok.stderr
    assert run("check_version.py", "--tag", "v2.0.1", "--define", "HAKIT_FW_VERSION", "--file", "lib/defs/def.h",
               "--root", str(tmp_path)).returncode == 1
    assert run("check_version.py", "--tag", "v2.0.0", "--define", "NO_SUCH", "--file", "lib/defs/def.h",
               "--root", str(tmp_path)).returncode == 1
    assert run("check_version.py", "--tag", "2.0.0", "--define", "HAKIT_FW_VERSION", "--file", "lib/defs/def.h",
               "--root", str(tmp_path)).returncode == 1      # a tag is vX.Y.Z
    assert run("check_version.py", "--tag", "refs/tags/v2.0.0", "--define", "HAKIT_FW_VERSION", "--file",
               "lib/defs/def.h", "--root", str(tmp_path)).returncode == 0   # what GitHub passes as the ref


# Review findings: forms the check used to miss.
MISSED = {
    "commented-ini": ("platformio.ini", f";    '-DWIFI_{PW}_2=\"{SECRET}\"'"),
    "commented-option": ("platformio_override.ini.example", f"; ota_password = {SECRET}"),
    "commented-yaml": ("device.yaml", f"wifi:\n  # password: \"{SECRET}\""),
    "commented-define": ("include/config.h", f"// #define MQTT_{PW} \"{SECRET}\""),
    "commented-auth": ("platformio.ini", f"; upload_flags = --auth={SECRET}"),
    "mqtt-pass": ("platformio.ini", f"build_flags = -DMQTT_PASS={SECRET}"),
    "api-token": ("device.yaml", f"api_token: {SECRET}"),
    "api-token-define": ("include/config.h", f"#define API_TOKEN \"{SECRET}\""),
    "cpp-assignment": ("src/main.cpp", f"const char* wifiPassword = \"{SECRET}\";"),
    "cpp-array": ("src/main.cpp", f"static const char mqtt_pass[] = \"{SECRET}\";"),
    "cpp-member": ("include/config.h", f"    config.apiToken = \"{SECRET}\";"),
    "define-in-parentheses": ("include/config.h", f"#define OTA_{PW} (\"{SECRET}\")"),
    "cpp-braces": ("src/main.cpp", f"const char mqtt_pass[] = {{\"{SECRET}\"}};"),
    "cpp-braces-only": ("src/main.cpp", f"const char mqtt_pass[]{{\"{SECRET}\"}};"),
    "cpp-parentheses": ("src/main.cpp", f"String wifiPassword = (\"{SECRET}\");"),
    "define-continued": ("include/config.h", f"#define OTA_{PW} \\\n    \"{SECRET}\""),
    "stars-then-value": ("platformio.ini", f"ota_password = ***{SECRET}"),
    "stars-then-value-flag": ("platformio.ini", f"build_flags = '-DWIFI_{PW}=\"***{SECRET}\"'"),
}


@pytest.mark.parametrize("name,text", MISSED.values(), ids=MISSED.keys())
def test_formerly_missed_value_fails(tmp_git_repo, name, text):
    track(tmp_git_repo, name, text + "\n")
    result = run("check_secrets.py", str(tmp_git_repo))
    assert result.returncode == 1, result.stdout + result.stderr
    assert name in result.stdout
    assert SECRET not in result.stdout + result.stderr


@pytest.mark.parametrize("name", ["c_cpp_properties.json", "lib/x/c_cpp_properties.json"])
def test_tracked_cpp_properties_fails_in_any_folder(tmp_git_repo, name):
    track(tmp_git_repo, name, "{}\n")
    result = run("check_secrets.py", str(tmp_git_repo))
    assert result.returncode == 1
    assert name in result.stdout


STILL_CLEAN = [
    ("platformio.ini", f"; password: set it in the git-ignored override file"),
    ("platformio.ini", f";    '-DWIFI_{PW}_2=\"***\"'"),
    ("device.yaml", "# token: !secret api_token"),
    ("platformio.ini", f"ota_password = ***   ; replace me"),
    (".github/workflows/x.yml", "  GH_TOKEN: ${{ secrets.GITHUB_TOKEN }}"),
    ("src/main.cpp", "const char* wifiPassword = \"***\";"),
    ("src/main.cpp", "#define OTA_" + PW + " (\"***\")\nconst char mqtt_pass[] = {\"***\"};\nconst char ap_pass[]{\"\"};"),
    ("src/main.cpp", "if (password == \"\") return;\nconst char* token = nullptr;"),
    ("src/main.cpp", "const char* bypass = \"off\"; int passed = 1;"),
]


@pytest.mark.parametrize("name,text", STILL_CLEAN, ids=[f"{n}-{i}" for i, (n, _) in enumerate(STILL_CLEAN)])
def test_new_forms_without_a_value_pass(tmp_git_repo, name, text):
    track(tmp_git_repo, name, text + "\n")
    result = run("check_secrets.py", str(tmp_git_repo))
    assert result.returncode == 0, result.stdout + result.stderr


def test_the_kit_versions_agree():
    result = run("check_version.py", "--tag", "v1.0.0", "--kit", "--root", str(TOOLS.parent))
    assert result.returncode == 0, result.stdout


NOT_SECRETS = [
    ("platformio.ini", "; one value goes into the define and into --auth for the upload."),
    ("tools/helper.py", 'problems.append("--auth does not carry the override value")'),
    ("tools/helper.py", 'if f"--auth={OTA}" not in upload:'),
    ("tools/helper.py", "if not any(f'-DOTA_" + PW + "=\"{OTA}\"' in flag for flag in flags):"),
    ("tools/helper.py", "for added in (EXTRA, '-DWIFI_SSID=\"***\"'):"),
    ("tests/test_x.py", "track(repo, 'x.example', \"build_flags =\\n    '-DWIFI_SSID=\\\"***\\\"'\\n\")"),
    ("README.md", "Pass the password with `--auth=${override.ota_password}`, never as a literal."),
]


@pytest.mark.parametrize("name,text", NOT_SECRETS, ids=[f"{n}-{i}" for i, (n, _) in enumerate(NOT_SECRETS)])
def test_prose_and_code_about_settings_pass(tmp_git_repo, name, text):
    track(tmp_git_repo, name, text + "\n")
    result = run("check_secrets.py", str(tmp_git_repo))
    assert result.returncode == 0, result.stdout + result.stderr


def test_the_kit_itself_is_clean():
    result = run("check_secrets.py", str(TOOLS.parent))
    assert result.returncode == 0, result.stdout + result.stderr


# --- .check-secrets-allow ---

ALLOW = ".check-secrets-allow"


def portal(repo: Path, allow: str, setting: str = f"AP_{PW}") -> subprocess.CompletedProcess:
    track(repo, "include/secrets.h.example", f'#define {setting} "{SECRET}"\n')
    track(repo, ALLOW, allow)
    return run("check_secrets.py", str(repo))


def digest(value: str) -> str:
    return hashlib.sha256(value.encode()).hexdigest()[:12]


def test_waiver_with_a_reason_passes_and_is_reported(tmp_git_repo):
    result = portal(tmp_git_repo, "# public values\n"
                                  f"include/secrets.h.example AP_{PW} {digest(SECRET)}  # default of the setup portal\n")
    assert result.returncode == 0, result.stdout
    assert "waived: default of the setup portal" in result.stdout
    assert SECRET not in result.stdout + result.stderr


def test_waiver_is_bound_to_the_value(tmp_git_repo):
    """The value changes to a real one later, or the file gets a second one: both are findings."""
    allow = f"include/secrets.h.example AP_{PW} {digest('12345678')}  # default of the setup portal\n"
    result = portal(tmp_git_repo, allow)
    assert result.returncode == 1
    assert f"a literal value for AP_{PW}" in result.stdout

    track(tmp_git_repo, "include/secrets.h.example", f'#define AP_{PW} "12345678"\n')
    assert run("check_secrets.py", str(tmp_git_repo)).returncode == 0
    track(tmp_git_repo, "include/secrets.h.example", f'#define AP_{PW} "12345678"\n#define AP_{PW} "{SECRET}"\n')
    result = run("check_secrets.py", str(tmp_git_repo))
    assert result.returncode == 1
    assert "secrets.h.example:2: a literal value" in result.stdout
    assert SECRET not in result.stdout + result.stderr


def test_waiver_without_a_digest_says_what_to_write(tmp_git_repo):
    result = portal(tmp_git_repo, f"include/secrets.h.example AP_{PW}  # default of the setup portal\n")
    assert result.returncode == 1
    assert digest(SECRET) in result.stdout
    assert SECRET not in result.stdout + result.stderr


@pytest.mark.parametrize("allow", [
    f"include/secrets.h.example AP_{PW} {digest(SECRET)}\n",                    # no reason
    f"include/secrets.h.example AP_{PW} {digest(SECRET)} #\n",
    f"other.h AP_{PW} {digest(SECRET)}  # another file\n",
    f"include/secrets.h.example AP_SSID {digest(SECRET)}  # another setting\n",
    f"* AP_{PW} {digest(SECRET)}  # no wildcards\n",
])
def test_waiver_that_does_not_match_exactly_fails(tmp_git_repo, allow):
    result = portal(tmp_git_repo, allow)
    assert result.returncode == 1
    assert f"a literal value for AP_{PW}" in result.stdout
    assert SECRET not in result.stdout + result.stderr


@pytest.mark.parametrize("setting", [f"MQTT_{PW}", f"OTA_{PW}", f"WIFI_{PW}", f"BROKER_{PW}", "HA_TOKEN", f"DEVICE_OTA_{PW}",
                                     f"deviceOta{PW.title()}"])
def test_credentials_of_the_network_cannot_be_waived(tmp_git_repo, setting):
    result = portal(tmp_git_repo, f"include/secrets.h.example {setting} {digest(SECRET)}  # please\n", setting)
    assert result.returncode == 1
    assert "cannot be waived" in result.stdout


def test_a_name_that_only_contains_the_letters_can_be_waived(tmp_git_repo):
    result = portal(tmp_git_repo, f"include/secrets.h.example QUOTA_TOKEN {digest(SECRET)}  # public\n", "QUOTA_TOKEN")
    assert result.returncode == 0, result.stdout


def test_waiver_does_not_admit_a_forbidden_file(tmp_git_repo):
    track(tmp_git_repo, "include/secrets.h", f'#define AP_{PW} "{SECRET}"\n')
    track(tmp_git_repo, ALLOW, f"include/secrets.h AP_{PW} {digest(SECRET)}  # no\n")
    result = run("check_secrets.py", str(tmp_git_repo))
    assert result.returncode == 1
    assert "must not be tracked" in result.stdout


def test_stale_waiver_is_a_finding(tmp_git_repo):
    track(tmp_git_repo, ALLOW, f"README.md AP_{PW} {digest(SECRET)}  # gone\n")
    result = run("check_secrets.py", str(tmp_git_repo))
    assert result.returncode == 1
    assert "waives nothing" in result.stdout


def test_untracked_waiver_file_has_no_effect(tmp_git_repo):
    track(tmp_git_repo, "include/secrets.h.example", f'#define AP_{PW} "{SECRET}"\n')
    (tmp_git_repo / ALLOW).write_text(f"include/secrets.h.example AP_{PW} {digest(SECRET)}  # default\n", encoding="utf-8")
    assert run("check_secrets.py", str(tmp_git_repo)).returncode == 1

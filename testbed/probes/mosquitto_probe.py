#!/usr/bin/env python3
"""Two questions that only a real broker can answer (docs/EXPERIMENTS.md, b4 and "fakes").

Run inside the testbed, against an EMPTY Home Assistant configuration:

    docker compose -f testbed/docker-compose.yml up -d
    docker compose -f testbed/docker-compose.yml --profile tools run --rm tools python /kit/testbed/probes/mosquitto_probe.py

1. First state after a first-ever discovery. A synthetic device publishes its discovery and,
   after a delay, its state, on one connection, QoS 0, like a firmware does. Is the state shown
   by Home Assistant? Repeated per delay with a new device each time. The same for a changed
   discovery of a known device (an update).
2. Session take-over. A second client connects with the client id of a connected one. Does
   Mosquitto publish the will of the first?

The script onboards the empty Home Assistant itself (a throw-away user) and adds the MQTT
integration for broker "mosquitto". It refuses any other broker host.
"""

from __future__ import annotations

import json
import socket
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

import paho.mqtt.client as mqtt

HA = "http://homeassistant:8123"
BROKER = "mosquitto"
DELAYS = (0.0, 0.01, 0.05, 0.1, 0.2, 0.3, 0.5, 0.75, 1.0, 2.0)
REPEATS = 5


def http(method: str, path: str, body: dict | None = None, token: str | None = None, form: bool = False):
    data = None
    headers = {}
    if body is not None:
        if form:
            data = urllib.parse.urlencode(body).encode()
            headers["Content-Type"] = "application/x-www-form-urlencoded"
        else:
            data = json.dumps(body).encode()
            headers["Content-Type"] = "application/json"
    if token:
        headers["Authorization"] = f"Bearer {token}"
    request = urllib.request.Request(HA + path, data=data, headers=headers, method=method)
    with urllib.request.urlopen(request, timeout=30) as response:
        text = response.read().decode()
    return json.loads(text) if text else None


def wait_for_home_assistant() -> None:
    for _ in range(180):
        try:
            http("GET", "/api/onboarding")
            return
        except (urllib.error.URLError, ConnectionError, socket.timeout, json.JSONDecodeError):
            time.sleep(2)
    raise SystemExit("Home Assistant did not come up")


USER = {"username": "probe", "password": "probe-only-in-the-testbed"}


def onboard() -> str:
    """Create the throw-away user (or log in as it on a second run) and add the MQTT integration."""
    client_id = HA + "/"
    try:
        code = http("POST", "/api/onboarding/users", {"client_id": client_id, "name": "Probe", "language": "en", **USER})["auth_code"]
    except urllib.error.HTTPError:
        try:
            flow = http("POST", "/auth/login_flow", {"client_id": client_id, "handler": ["homeassistant", None],
                                                     "redirect_uri": client_id})
            code = http("POST", f"/auth/login_flow/{flow['flow_id']}", {"client_id": client_id, **USER})["result"]
        except (urllib.error.HTTPError, KeyError):
            raise SystemExit("cannot log in: this probe needs an EMPTY Home Assistant configuration, not a copy")
    token = http("POST", "/auth/token", {"grant_type": "authorization_code", "code": code, "client_id": client_id},
                 form=True)["access_token"]
    entries = http("GET", "/api/config/config_entries/entry", token=token)
    if not any(entry["domain"] == "mqtt" for entry in entries):
        flow = http("POST", "/api/config/config_entries/flow", {"handler": "mqtt"}, token)
        result = http("POST", f"/api/config/config_entries/flow/{flow['flow_id']}", {
            "broker": BROKER, "port": 1883, "protocol": "5",
            "other_settings": {"set_client_cert": False, "set_ca_cert": "off", "transport": "tcp"}}, token)
        if result.get("type") != "create_entry":
            raise SystemExit(f"could not add the MQTT integration: {result}")
        time.sleep(5)
    return token


def state_of(token: str, entity_id: str) -> str | None:
    try:
        return http("GET", f"/api/states/{entity_id}", token=token)["state"]
    except urllib.error.HTTPError as error:
        if error.code == 404:
            return None
        raise


def device_client(client_id: str, will: tuple[str, str] | None = None) -> mqtt.Client:
    client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=client_id, protocol=mqtt.MQTTv311)
    if will:
        client.will_set(will[0], will[1], qos=1, retain=True)
    client.connect(BROKER, 1883, keepalive=60)
    client.loop_start()
    time.sleep(0.2)
    return client


def discovery(device_id: str, slug: str, sw: str, with_availability: bool) -> str:
    config = {
        "dev": {"ids": device_id, "name": device_id, "mf": "probe", "mdl": "probe", "sw": sw},
        "o": {"name": slug, "sw": sw, "url": "https://example.invalid/probe"},
        "stat_t": f"{slug}/state",
        "cmps": {"temperature": {
            "p": "sensor", "uniq_id": f"{device_id}_temperature", "def_ent_id": f"sensor.{device_id}_temperature",
            "val_tpl": "{{ value_json.temperature }}", "exp_aft": 900, "dev_cla": "temperature",
            "unit_of_meas": "°C", "stat_cla": "measurement"}},
    }
    if with_availability:
        config["avty_t"] = f"{slug}/availability"
    return json.dumps(config, separators=(",", ":"), ensure_ascii=False)


def first_state_trials(token: str, with_availability: bool, label: str) -> dict[float, int]:
    """Per delay: in how many of REPEATS runs Home Assistant showed the state."""
    taken: dict[float, int] = {}
    serial = int(time.time()) % 100000
    for delay in DELAYS:
        taken[delay] = 0
        for run in range(REPEATS):
            serial += 1
            device_id = f"probe_{label}_{serial}"
            slug = device_id.replace("_", "-")
            client = device_client(slug)
            client.publish(f"homeassistant/device/{device_id}/config", discovery(device_id, slug, "1", with_availability),
                           qos=0, retain=True)
            if with_availability:
                client.publish(f"{slug}/availability", "online", qos=0, retain=True)
            if delay:
                time.sleep(delay)
            client.publish(f"{slug}/state", json.dumps({"temperature": 20 + run}), qos=0)
            time.sleep(2.5)
            if state_of(token, f"sensor.{device_id}_temperature") == str(20 + run):
                taken[delay] += 1
            client.publish(f"homeassistant/device/{device_id}/config", "", qos=0, retain=True)
            if with_availability:
                client.publish(f"{slug}/availability", "", qos=0, retain=True)
            time.sleep(0.2)
            client.disconnect()
            client.loop_stop()
        print(f"  {label}: delay {delay * 1000:6.0f} ms -> state taken in {taken[delay]} of {REPEATS} runs", flush=True)
    return taken


def update_trials(token: str) -> int:
    """A known device announces a changed discovery and sends its state in the same burst."""
    device_id = f"probe_update_{int(time.time()) % 100000}"
    slug = device_id.replace("_", "-")
    entity = f"sensor.{device_id}_temperature"
    client = device_client(slug)
    client.publish(f"homeassistant/device/{device_id}/config", discovery(device_id, slug, "1", False), qos=0, retain=True)
    time.sleep(3)
    client.publish(f"{slug}/state", json.dumps({"temperature": 1}), qos=0)
    time.sleep(2)
    assert state_of(token, entity) == "1", "the probe device did not come up"
    taken = 0
    for run in range(REPEATS):
        client.publish(f"homeassistant/device/{device_id}/config", discovery(device_id, slug, f"2.{run}", False),
                       qos=0, retain=True)
        client.publish(f"{slug}/state", json.dumps({"temperature": 30 + run}), qos=0)
        time.sleep(2.5)
        if state_of(token, entity) == str(30 + run):
            taken += 1
    client.publish(f"homeassistant/device/{device_id}/config", "", qos=0, retain=True)
    time.sleep(0.3)
    client.disconnect()
    client.loop_stop()
    print(f"  update: changed discovery + state at once -> state taken in {taken} of {REPEATS} runs", flush=True)
    return taken


def take_over() -> dict[str, list[str]]:
    """What a subscriber sees on the will topic in three ways of losing a client."""
    seen: list[str] = []
    watcher = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id="probe-watcher", protocol=mqtt.MQTTv311)
    watcher.on_message = lambda _c, _u, message: seen.append(message.payload.decode())
    watcher.connect(BROKER, 1883)
    watcher.subscribe("probe-takeover/availability", qos=1)
    watcher.loop_start()
    time.sleep(0.5)
    results: dict[str, list[str]] = {}

    # 1. The same client id connects again while the first connection is still open.
    first = device_client("probe-takeover", ("probe-takeover/availability", "offline-first"))
    first.loop_stop()                  # its socket stays open, but it will not reconnect when it is thrown out
    second = device_client("probe-takeover", ("probe-takeover/availability", "offline-second"))
    time.sleep(1.5)
    results["take-over"] = list(seen)

    # 2. A clean DISCONNECT.
    seen.clear()
    second.disconnect()
    second.loop_stop()
    time.sleep(1.5)
    results["clean disconnect"] = list(seen)

    # 3. The socket is closed without DISCONNECT.
    seen.clear()
    third = device_client("probe-takeover", ("probe-takeover/availability", "offline-third"))
    third.loop_stop()
    third.socket().close()
    time.sleep(1.5)
    results["socket closed"] = list(seen)

    watcher.publish("probe-takeover/availability", "", qos=1, retain=True).wait_for_publish(5)
    watcher.disconnect()
    watcher.loop_stop()
    for name, payloads in results.items():
        print(f"  {name}: will messages seen: {payloads}", flush=True)
    return results


def option(name: str) -> str | None:
    """Value of --name=value on the command line."""
    for argument in sys.argv[1:]:
        if argument.startswith(f"--{name}="):
            return argument.split("=", 1)[1]
    return None


def main() -> int:
    global DELAYS, REPEATS
    if option("delays"):               # seconds, e.g. --delays=0.5,0.75,1
        DELAYS = tuple(float(value) for value in option("delays").split(","))
    if option("repeats"):
        REPEATS = int(option("repeats"))
    if socket.gethostbyname(BROKER).startswith("127."):
        raise SystemExit("run this inside the testbed network")
    print("Session take-over on Mosquitto", flush=True)
    take_over()
    if "--broker-only" in sys.argv:
        return 0
    print("Waiting for Home Assistant", flush=True)
    wait_for_home_assistant()
    token = onboard()
    print(http("GET", "/api/config", token=token)["version"], "is running", flush=True)
    print("First state after a first-ever discovery, class B (no availability topic)", flush=True)
    first_state_trials(token, False, "b")
    print("First state after a first-ever discovery, class M (discovery, online, state)", flush=True)
    first_state_trials(token, True, "m")
    print("Changed discovery of a known device", flush=True)
    update_trials(token)
    return 0


if __name__ == "__main__":
    sys.exit(main())

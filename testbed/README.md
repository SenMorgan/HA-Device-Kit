# Testbed: Home Assistant and Mosquitto with no way out

For the rehearsal of a migration (docs/MIGRATION-CHECKLIST.md, section 3) on a copy of the
real configuration, and for measurements that need a real broker.

| Service | Image | Reachable from |
|---|---|---|
| `homeassistant` | `ghcr.io/home-assistant/home-assistant:2026.12.3` | the testbed network only |
| `mosquitto` | `eclipse-mosquitto:2.0.23`, anonymous, port 1883 | the testbed network only |
| `proxy` | `alpine/socat`, pinned by digest | `http://127.0.0.1:8123` on this PC, forwards to Home Assistant |
| `tools` | `hakit-contract` (profile `tools`) | the testbed network only |

**The testbed network is `internal`: no route to the LAN, to the internet or to this PC.** This
is a safety requirement, not a convenience. A copy of a production configuration holds the
automations and the addresses of the real installation; if it could reach the real broker it
would act on real devices. Never add a network, a published port or `network_mode` to
`homeassistant` or `mosquitto`.

Consequences of the isolation: integrations that need the cloud or LAN devices show errors in
the copy, and add-ons, HACS downloads and updates do not work. That is expected.

## Check the isolation (once, and after every change of the compose file)

```powershell
docker build -t hakit-contract:dev contract
New-Item -ItemType Directory -Force testbed/ha-config | Out-Null      # an empty configuration
docker compose -f testbed/docker-compose.yml up -d
docker compose -f testbed/docker-compose.yml exec homeassistant python -c "import socket; socket.create_connection(('1.1.1.1', 443), 3)"
curl.exe -s -o NUL -w "%{http_code}" http://127.0.0.1:8123
docker compose -f testbed/docker-compose.yml --profile tools down -v
Remove-Item -Recurse -Force testbed/ha-config
```

Expected: the `python` line ends with `OSError: [Errno 101] Network unreachable`, `curl` prints
`200` or `302`.

## The rehearsal

Done by the owner or with the owner present, before the first real device and again for a
device whose entities differ in kind from those already migrated.

1. **Take a full Home Assistant backup** and unpack it **outside any repository**. The
   configuration folder is the one that holds `configuration.yaml` and `.storage/` (inside
   `homeassistant.tar.gz` of the backup, under `data/`).
2. **Make the copy:**

   ```powershell
   python testbed/prepare_copy.py C:\path\to\unpacked\config testbed/ha-config
   ```

   The script only reads the source. It rewrites the MQTT integration entry to broker
   `mosquitto`, port 1883, without credentials and TLS, and refuses a target outside `testbed/`
   or one that is not empty. `testbed/ha-config/` is git-ignored and never leaves this PC.
3. **Start:** `docker compose -f testbed/docker-compose.yml up -d`, open
   `http://127.0.0.1:8123`, log in with the existing account.
4. **Confirm** under Settings > Devices & services > MQTT > Configure that the broker is
   `mosquitto`. The MQTT devices are listed but unavailable or stale: the testbed broker is empty.
5. **Bring the old device to life.** The project keeps a messages file written from its current
   firmware (checklist §1): the old discovery topics with their payloads and one state per topic.

   ```powershell
   $env:HAKIT_PROJECT = "C:\path\to\the\project"
   docker compose -f testbed/docker-compose.yml --profile tools run --rm tools python -m hakit_contract.replay --messages /work/contract/old_firmware.yaml --host mosquitto
   ```

   The old entities now show values, with the history of the copy behind them.
6. **Perform checklist §3**, with `replay` in place of flashing:
   - step 4, remove the old device: delete it in the UI, or publish empty retained payloads with
     a second messages file;
   - step 6, start the new firmware:

     ```powershell
     docker compose -f testbed/docker-compose.yml --profile tools run --rm tools python -m hakit_contract.replay /work/contract --host mosquitto
     ```

   Also rehearse the mistake once: play the old messages again after the removal and see `_2`
   appear, then repair it as step 7 says.
7. **Check** every entity id against `expected.yaml`, then the history graph and Developer tools >
   Statistics for each migrated entity: one continuous line, no issue listed. Statistics are
   compiled every five minutes and every hour: wait for at least one five-minute boundary.
8. **Write down** what differed from the checklist and correct the device's plan.
9. **Tear down and delete the copy:**

   ```powershell
   docker compose -f testbed/docker-compose.yml --profile tools down -v
   Remove-Item -Recurse -Force testbed/ha-config
   Remove-Item Env:HAKIT_PROJECT
   ```

`replay` accepts only `mosquitto`, `localhost` and `127.0.0.1` as the host.

## Probes

`testbed/probes/mosquitto_probe.py` measures two things on an **empty** configuration (it
creates a throw-away user and adds the MQTT integration itself): whether the first state after
a first-ever discovery is taken, per delay, and whether Mosquitto publishes the will of a
session that is taken over. Results: docs/EXPERIMENTS.md, b4 and "What the firmware-side fakes
do not model".

```powershell
docker compose -f testbed/docker-compose.yml --profile tools run --rm tools python /kit/testbed/probes/mosquitto_probe.py
#   --broker-only            only the take-over part (no Home Assistant needed)
#   --delays=0,0.1,0.5,1     seconds
#   --repeats=5
```

In Git Bash prefix the command with `MSYS_NO_PATHCONV=1`, otherwise `/kit/...` is rewritten to a
Windows path.

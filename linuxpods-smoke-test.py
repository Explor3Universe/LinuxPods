#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later

"""Exercise the packaged CLI and daemon on an isolated session bus, without hardware."""

import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time


def run(command, env, expected=0):
    result = subprocess.run(command, env=env, capture_output=True, text=True, timeout=10)
    if result.returncode != expected:
        raise RuntimeError(f"{command}: exit {result.returncode}\n{result.stdout}{result.stderr}")
    return result


def main():
    binaries = Path(sys.argv[1]).resolve()
    cli = str(binaries / "linuxpods")
    daemon = str(binaries / "linuxpods-daemon")
    if not os.environ.get("DBUS_SESSION_BUS_ADDRESS"):
        raise RuntimeError("Run this check with dbus-run-session")

    with tempfile.TemporaryDirectory(prefix="linuxpods-check-") as directory:
        home = Path(directory)
        runtime = home / "runtime"
        runtime.mkdir(mode=0o700)
        env = dict(os.environ, HOME=str(home), XDG_RUNTIME_DIR=str(runtime),
                   XDG_CONFIG_HOME=str(home / "config"), XDG_DATA_HOME=str(home / "data"),
                   XDG_CACHE_HOME=str(home / "cache"))
        # Never connect the test daemon to a host Bluetooth or audio service.
        env["DBUS_SYSTEM_BUS_ADDRESS"] = f"unix:path={home}/no-system-bus"
        env["PULSE_SERVER"] = f"unix:{home}/no-pulse-server"

        help_output = run([cli, "--help"], env).stdout
        assert "noise:anc" in help_output and "ca:off" in help_output
        assert run([cli, "-h"], env).stdout == help_output
        assert "Usage:" in run([cli], env, expected=1).stderr
        assert "unknown command" in run([cli, "noise:acn"], env, expected=2).stderr
        # No reachable session bus here: otherwise the CLI would D-Bus-activate
        # an installed /usr/bin/linuxpods-daemon outside this sandbox.
        no_bus = dict(env, DBUS_SESSION_BUS_ADDRESS=f"unix:path={home}/no-session-bus")
        assert "Could not connect" in run([cli, "noise:anc"], no_bus, expected=1).stderr

        with (home / "daemon.log").open("w+") as log:
            process = subprocess.Popen([daemon], env=env, stdout=log, stderr=log)
            try:
                query = ["gdbus", "call", "--session", "--dest", "io.github.Explor3Universe.LinuxPods",
                         "--object-path", "/io/github/Explor3Universe/LinuxPods",
                         "--method", "org.freedesktop.DBus.Properties.Get",
                         "io.github.Explor3Universe.LinuxPods.Manager", "Connected"]
                owner_query = ["gdbus", "call", "--session", "--dest", "org.freedesktop.DBus",
                               "--object-path", "/org/freedesktop/DBus",
                               "--method", "org.freedesktop.DBus.NameHasOwner",
                               "io.github.Explor3Universe.LinuxPods"]
                deadline = time.monotonic() + 10
                while time.monotonic() < deadline:
                    if process.poll() is not None:
                        raise RuntimeError("daemon exited during startup")
                    # Checking the bus itself cannot auto-activate a second daemon.
                    result = run(owner_query, env)
                    if result.stdout.strip() == "(true,)" and (runtime / "linuxpods-daemon").exists():
                        break
                    time.sleep(0.1)
                else:
                    raise RuntimeError("daemon did not expose its D-Bus interface and CLI socket")
                assert run(query, env).stdout.strip() == "(<false>,)"
                # Without AirPods the daemon must reject device commands and
                # must not pretend the setting changed.
                ca_query = query[:-1] + ["ConversationalAwareness"]
                for command in ("ca:on", "noise:anc"):
                    stderr = run([cli, command], env, expected=1).stderr
                    assert "not connected" in stderr, stderr
                assert run(ca_query, env).stdout.strip() == "(<false>,)"
                # D-Bus API used by the Plasma widget: GetAll plus validated setters.
                call = query[:query.index("--method")]
                iface = "io.github.Explor3Universe.LinuxPods.Manager"
                everything = run(call + ["--method", "org.freedesktop.DBus.Properties.GetAll", iface], env).stdout
                assert "'Connected': <false>" in everything and "'LeftBatteryLevel': <byte 0x00>" in everything, everything
                run(call + ["--method", iface + ".SetRetryAttempts", "99"], env)
                assert run(query[:-1] + ["RetryAttempts"], env).stdout.strip() == "(<10>,)"
                run(call + ["--method", iface + ".SetEarDetectionBehavior", "2"], env)
                run(call + ["--method", iface + ".SetEarDetectionBehavior", "7"], env)
                assert run(query[:-1] + ["EarDetectionBehavior"], env).stdout.strip() == "(<2>,)"
                status = json.loads(run([cli, "status", "--json"], env).stdout)
                assert status["connected"] is False and status["left"]["available"] is False
                assert "not connected" in run([cli, "status"], env).stdout
                # A second daemon must notice the first one and exit cleanly.
                second = subprocess.run([daemon], env=env, capture_output=True, text=True, timeout=10)
                assert second.returncode == 0, second.stdout + second.stderr
                assert process.poll() is None
                assert run(query, env).stdout.strip() == "(<false>,)"
            except Exception:
                log.seek(0)
                sys.stderr.write(log.read())
                raise
            finally:
                process.terminate()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()
    print("PASS: CLI help/usage errors, missing daemon, daemon startup, single instance, "
          "D-Bus state, CLI replies and status")


if __name__ == "__main__":
    main()

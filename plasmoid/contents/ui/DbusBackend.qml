// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import org.kde.plasma.plasma5support as P5Support

Item {
    id: backend

    // ── Connection ──────────────────────────────────────────────────
    readonly property bool connected: _get("Connected", false)
    readonly property string deviceName: _get("DeviceName", "")

    // ── Battery ─────────────────────────────────────────────────────
    readonly property int leftLevel: _get("LeftBatteryLevel", 0)
    readonly property bool leftCharging: _get("LeftBatteryCharging", false)
    readonly property bool leftAvailable: _get("LeftBatteryAvailable", false)
    readonly property int rightLevel: _get("RightBatteryLevel", 0)
    readonly property bool rightCharging: _get("RightBatteryCharging", false)
    readonly property bool rightAvailable: _get("RightBatteryAvailable", false)
    readonly property int caseLevel: _get("CaseBatteryLevel", 0)
    readonly property bool caseCharging: _get("CaseBatteryCharging", false)
    readonly property bool caseAvailable: _get("CaseBatteryAvailable", false)
    readonly property int headsetLevel: _get("HeadsetBatteryLevel", 0)
    readonly property bool headsetCharging: _get("HeadsetBatteryCharging", false)
    readonly property bool headsetAvailable: _get("HeadsetBatteryAvailable", false)

    // Unix time (s) at which the AirPods last confirmed the levels, 0 if never.
    readonly property real batteryUpdated: _get("BatteryUpdated", 0)

    // ── Ear detection ───────────────────────────────────────────────
    readonly property bool leftInEar: _get("LeftPodInEar", false)
    readonly property bool rightInEar: _get("RightPodInEar", false)
    // Older daemons don't tell, but a bud that charges is in the case.
    readonly property bool leftInCase: _get("LeftPodInCase", leftCharging)
    readonly property bool rightInCase: _get("RightPodInCase", rightCharging)

    // ── Noise control ───────────────────────────────────────────────
    readonly property int noiseMode: _get("NoiseControlMode", 0)
    readonly property int adaptiveLevel: _get("AdaptiveNoiseLevel", 50)

    // ── Toggles ─────────────────────────────────────────────────────
    readonly property bool oneBudANC: _get("OneBudANCMode", false)

    // ── Settings ────────────────────────────────────────────────────
    readonly property int earBehavior: _get("EarDetectionBehavior", 0)
    readonly property bool notifications: _get("NotificationsEnabled", true)
    readonly property bool autoStart: _get("AutoStartEnabled", false)
    readonly property int retries: _get("RetryAttempts", 3)

    // ── Convenience ─────────────────────────────────────────────────
    readonly property bool available: _ok
    // Not connected here, but the levels are known: AirPods broadcast them
    // while they play from a phone or lie in the open case.
    readonly property bool background: available && !connected && batteryUpdated > 0
        && (leftAvailable || rightAvailable || caseAvailable || headsetAvailable)
    // Minutes since the levels were last confirmed, while not connected; -1 if
    // that is in the future, because the clock was changed.
    property int age: 0
    readonly property bool fresh: connected || (background && age >= 0 && age < 10)
    function _updateAge() {
        const seconds = Date.now() / 1000 - batteryUpdated;
        age = !background ? 0 : seconds < -60 ? -1 : Math.max(0, Math.floor(seconds / 60));
    }
    onBackgroundChanged: _updateAge()
    onBatteryUpdatedChanged: _updateAge()
    readonly property int minBattery: {
        if (leftAvailable && rightAvailable)
            return Math.min(leftLevel, rightLevel);
        if (leftAvailable) return leftLevel;
        if (rightAvailable) return rightLevel;
        if (headsetAvailable) return headsetLevel;
        return 0;
    }
    // Charging state of the component minBattery refers to.
    readonly property bool minCharging: {
        if (leftAvailable && rightAvailable)
            return leftLevel <= rightLevel ? leftCharging : rightCharging;
        if (leftAvailable) return leftCharging;
        if (rightAvailable) return rightCharging;
        if (headsetAvailable) return headsetCharging;
        return false;
    }

    // ── Commands (gdbus uses plain values, NOT dbus-send int32: syntax) ──
    function setNoise(m)    { _call("SetNoiseControlMode", m); }
    function setAdaptive(l) { _call("SetAdaptiveNoiseLevel", l); }
    function set1Bud(b)     { _call("SetOneBudANCMode", b); }
    function setEarBeh(i)   { _call("SetEarDetectionBehavior", i); }
    function setNotif(b)    { _call("SetNotificationsEnabled", b); }
    function setAutoSt(b)   { _call("SetAutoStartEnabled", b); }
    function setRetry(n)    { _call("SetRetryAttempts", n); }

    // ═══════════════════════════════════════════════════════════════
    property var _d: ({})
    property bool _ok: false
    function _get(k, fb) { return (k in _d) ? _d[k] : fb; }

    readonly property string _base: "gdbus call --session"
        + " -d io.github.Explor3Universe.LinuxPods"
        + " -o /io/github/Explor3Universe/LinuxPods"
        + " -m io.github.Explor3Universe.LinuxPods.Manager."

    readonly property string _pollCmd: "gdbus call --session"
        + " -d io.github.Explor3Universe.LinuxPods"
        + " -o /io/github/Explor3Universe/LinuxPods"
        + " -m org.freedesktop.DBus.Properties.GetAll"
        + " io.github.Explor3Universe.LinuxPods.Manager"

    // Source names must stay the same between runs. The data source keeps
    // one entry per name it has ever seen and never drops it, so a unique
    // name per call (a counter suffix) made every poll a little slower than
    // the one before and grew plasmashell's memory for as long as it ran.
    // A source is disconnected when its result arrives; connecting it again
    // runs the command again. While a run is still in flight, connectSource()
    // is a no-op, so slow replies cannot pile up either.

    // Every call is a process of its own, so two of them could overtake each
    // other and leave the AirPods in the mode clicked first. Run them one by
    // one; of the calls still waiting only the newest per method counts.
    property var _queue: []
    property string _running: ""
    function _call(method, arg) {
        _queue = _queue.filter(c => c.method !== method).concat([{ method: method, arg: arg }]);
        _next();
    }
    function _next() {
        if (_running !== "" || _queue.length === 0)
            return;
        const c = _queue[0];
        _queue = _queue.slice(1);
        _running = _base + c.method + " " + c.arg;
        cmdWatchdog.restart();
        _start(cmdDs, _running);
    }

    // For a moment after a run the data source still remembers it: connecting
    // the same name then runs nothing and repeats the old result, from within
    // connectSource(). Such a result is dropped and the run tried again.
    property bool _starting: false
    function _start(source, name) {
        _starting = true;
        source.connectSource(name);
        _starting = false;
    }
    Timer {
        id: cmdRetry
        interval: 30
        onTriggered: backend._start(cmdDs, backend._running)
    }
    // The data source says nothing if a process could not be started at all;
    // gdbus itself gives up after 25 s.
    Timer {
        id: cmdWatchdog
        interval: 35000
        onTriggered: {
            cmdRetry.stop();
            cmdDs.disconnectSource(backend._running);
            backend._running = "";
            backend._next();
        }
    }
    Timer {
        id: pollWatchdog
        interval: 35000
        onTriggered: {
            pollRetry.stop();
            pollDs.disconnectSource(backend._pollCmd);
            backend._polling = false;
        }
    }
    Timer {
        id: pollRetry
        interval: 30
        onTriggered: backend._start(pollDs, backend._pollCmd)
    }

    property bool _polling: false
    property bool _outdated: false // a command ended while the poll was under way
    function _poll() {
        if (_polling)
            return;
        _polling = true;
        pollWatchdog.restart();
        _start(pollDs, _pollCmd);
    }
    function _refresh() {
        if (_polling)
            _outdated = true;
        else
            _poll();
    }

    P5Support.DataSource {
        id: pollDs
        engine: "executable"
        connectedSources: []
        onNewData: function(src, data) {
            disconnectSource(src);
            if (backend._starting) {
                pollRetry.restart();
                return;
            }
            pollWatchdog.stop();
            backend._polling = false;
            let out = data["stdout"] || "";
            let code = data["exit code"];
            const failed = code !== undefined && code !== 0;
            if (failed) {
                // Daemon gone: drop the old values, otherwise the popup keeps
                // showing "Connected" and stale battery levels.
                backend._ok = false;
                backend._d = ({});
            }
            if (backend._outdated) {
                backend._outdated = false;
                backend._poll();
                return;
            }
            if (failed)
                return;
            let newData = backend._parse(out);
            // Only replace _d if values actually changed (avoids re-firing all bindings)
            let changed = Object.keys(newData).length !== Object.keys(backend._d).length;
            if (!changed) {
                for (let k in newData) {
                    if (backend._d[k] !== newData[k]) { changed = true; break; }
                }
            }
            if (changed) backend._d = newData;
            backend._ok = Object.keys(newData).length > 0;
        }
    }

    P5Support.DataSource {
        id: cmdDs
        engine: "executable"
        connectedSources: []
        onNewData: function(src, data) {
            disconnectSource(src);
            if (backend._starting) {
                cmdRetry.restart();
                return;
            }
            cmdWatchdog.stop();
            let stderr = data["stderr"] || "";
            if (stderr) console.log("[LinuxPods] CMD ERROR: " + stderr);
            backend._running = "";
            backend._next();
            if (backend._running === "")
                backend._refresh();
        }
    }

    // Parse `gdbus call ... GetAll` output, i.e. GVariant text such as
    //   ({'Connected': <true>, 'DeviceName': <"Nick's AirPods">, 'LeftBatteryLevel': <byte 0x55>},)
    // Strings may use '...' or "..." with backslash escapes and may contain
    // ':', ',', '<' or '>', so this scans quotes instead of using a regex.
    function _unquote(q) {
        let out = "";
        for (let i = 1; i < q.length - 1; i++) {
            let c = q[i];
            if (c === "\\" && i + 1 < q.length - 1) {
                i++;
                c = q[i];
                if (c === "n") c = "\n";
                else if (c === "t") c = "\t";
            }
            out += c;
        }
        return out;
    }

    function _value(v) {
        if (v === "true") return true;
        if (v === "false") return false;
        if (v.length >= 2 && (v[0] === "'" || v[0] === '"')) return _unquote(v);
        let m = v.match(/^(?:byte|int16|uint16|int32|uint32|int64|uint64|double)\s+(.+)$/);
        if (m) v = m[1];
        if (/^0x[0-9a-fA-F]+$/.test(v)) return parseInt(v, 16);
        let n = Number(v);
        return isNaN(n) ? v : n;
    }

    function _parse(text) {
        let r = {};
        let i = 0;
        const n = text.length;
        // Returns the quoted token starting at text[i] and moves i past it.
        function quoted() {
            const q = text[i];
            const start = i;
            i++;
            while (i < n && text[i] !== q) {
                if (text[i] === "\\") i++;
                i++;
            }
            i++;
            return text.substring(start, i);
        }
        while (i < n) {
            const c = text[i];
            if (c !== "'" && c !== '"') { i++; continue; }
            const key = _unquote(quoted());
            while (i < n && (text[i] === " " || text[i] === ":")) i++;
            if (text[i] !== "<") continue;
            i++;
            const vs = i;
            let depth = 1;
            while (i < n) {
                const ch = text[i];
                if (ch === "'" || ch === '"') { quoted(); continue; }
                if (ch === "<") depth++;
                else if (ch === ">" && --depth === 0) break;
                i++;
            }
            r[key] = _value(text.substring(vs, i).trim());
            i++;
        }
        return r;
    }

    Timer {
        interval: 2000
        running: true
        repeat: true
        triggeredOnStart: true
        onTriggered: {
            backend._poll();
            backend._updateAge();
        }
    }
}

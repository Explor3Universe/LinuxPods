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

    // ── Ear detection ───────────────────────────────────────────────
    readonly property bool leftInEar: _get("LeftPodInEar", false)
    readonly property bool rightInEar: _get("RightPodInEar", false)

    // ── Noise control ───────────────────────────────────────────────
    readonly property int noiseMode: _get("NoiseControlMode", 0)
    readonly property int adaptiveLevel: _get("AdaptiveNoiseLevel", 50)

    // ── Toggles ─────────────────────────────────────────────────────
    readonly property bool conversationalAwareness: _get("ConversationalAwareness", false)
    readonly property bool hearingAid: _get("HearingAidEnabled", false)
    readonly property bool oneBudANC: _get("OneBudANCMode", false)

    // ── Settings ────────────────────────────────────────────────────
    readonly property int earBehavior: _get("EarDetectionBehavior", 0)
    readonly property bool notifications: _get("NotificationsEnabled", true)
    readonly property bool autoStart: _get("AutoStartEnabled", false)
    readonly property int retries: _get("RetryAttempts", 3)
    readonly property bool crossDevice: _get("CrossDeviceEnabled", false)

    // ── Convenience ─────────────────────────────────────────────────
    readonly property bool available: _ok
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
    function setCA(b)       { _call("SetConversationalAwareness", b); }
    function setHA(b)       { _call("SetHearingAidEnabled", b); }
    function set1Bud(b)     { _call("SetOneBudANCMode", b); }
    function setEarBeh(i)   { _call("SetEarDetectionBehavior", i); }
    function setNotif(b)    { _call("SetNotificationsEnabled", b); }
    function setAutoSt(b)   { _call("SetAutoStartEnabled", b); }
    function setRetry(n)    { _call("SetRetryAttempts", n); }
    function setCross(b)    { _call("SetCrossDeviceEnabled", b); }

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
    function _call(method, arg) {
        cmdDs.connectSource(_base + method + " " + arg);
    }

    function _poll() {
        pollDs.connectSource(_pollCmd);
    }

    P5Support.DataSource {
        id: pollDs
        engine: "executable"
        connectedSources: []
        onNewData: function(src, data) {
            disconnectSource(src);
            let out = data["stdout"] || "";
            let code = data["exit code"];
            if (code !== undefined && code !== 0) {
                // Daemon gone: drop the old values, otherwise the popup keeps
                // showing "Connected" and stale battery levels.
                backend._ok = false;
                backend._d = ({});
                return;
            }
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
            let stderr = data["stderr"] || "";
            if (stderr) console.log("[LinuxPods] CMD ERROR: " + stderr);
            // Refresh after command
            backend._poll();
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
        onTriggered: backend._poll()
    }
}

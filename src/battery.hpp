// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QMap>
#include <QString>
#include <QObject>
#include <QSet>
#include <QVariantMap>
#include <utility>

#include "airpods_packets.h"
#include "logger.h"

class Battery : public QObject
{
    Q_OBJECT

    Q_PROPERTY(quint8 leftPodLevel READ getLeftPodLevel NOTIFY batteryStatusChanged)
    Q_PROPERTY(bool leftPodCharging READ isLeftPodCharging NOTIFY batteryStatusChanged)
    Q_PROPERTY(bool leftPodAvailable READ isLeftPodAvailable NOTIFY batteryStatusChanged)
    Q_PROPERTY(quint8 rightPodLevel READ getRightPodLevel NOTIFY batteryStatusChanged)
    Q_PROPERTY(bool rightPodCharging READ isRightPodCharging NOTIFY batteryStatusChanged)
    Q_PROPERTY(bool rightPodAvailable READ isRightPodAvailable NOTIFY batteryStatusChanged)
    Q_PROPERTY(quint8 headsetLevel READ getHeadsetLevel NOTIFY batteryStatusChanged)
    Q_PROPERTY(bool headsetCharging READ isHeadsetCharging NOTIFY batteryStatusChanged)
    Q_PROPERTY(bool headsetAvailable READ isHeadsetAvailable NOTIFY batteryStatusChanged)
    Q_PROPERTY(quint8 caseLevel READ getCaseLevel NOTIFY batteryStatusChanged)
    Q_PROPERTY(bool caseCharging READ isCaseCharging NOTIFY batteryStatusChanged)
    Q_PROPERTY(bool caseAvailable READ isCaseAvailable NOTIFY batteryStatusChanged)

public:
    explicit Battery(QObject *parent = nullptr) : QObject(parent)
    {
        reset();
    }

    void reset()
    {
        // Initialize all components to unknown state
        states[Component::Headset] = {};
        states[Component::Left] = {};
        states[Component::Right] = {};
        states[Component::Case] = {};
        lastReportedMs.clear();
        missing.clear();
        m_updatedMs = 0;
        primaryPod = Component::Left;
        secondaryPod = Component::Right;
        emit batteryStatusChanged();
        emit primaryChanged();
    }

    // Enum for AirPods components
    enum class Component
    {
        Headset = 0x01, // AirPods Max
        Right = 0x02,
        Left = 0x04,
        Case = 0x08,
    };
    Q_ENUM(Component)

    enum class BatteryStatus
    {
        Charging = 0x01,
        Discharging = 0x02,
        Disconnected = 0x04,
    };
    Q_ENUM(BatteryStatus)

    // Struct to hold battery level and status
    struct BatteryState
    {
        quint8 level = 0; // Battery level (0-100), 0 if unknown
        BatteryStatus status = BatteryStatus::Disconnected;
    };

    // Parse the battery status packet and detect primary/secondary pods
    bool parsePacket(const QByteArray &packet)
    {
        if (!packet.startsWith(AirPodsPackets::Parse::BATTERY_STATUS))
        {
            return false;
        }

        if (packet.size() < 7)
        {
            return false;
        }

        // Get battery count (number of components)
        quint8 batteryCount = static_cast<quint8>(packet[6]);
        if (batteryCount > 3 || packet.size() != 7 + 5 * batteryCount)
        {
            return false; // Invalid count or size mismatch
        }

        QMap<Component, BatteryState> newStates = states;

        // Track pods to determine primary and secondary based on order
        QList<Component> podsInPacket;
        podsInPacket.reserve(2);

        for (quint8 i = 0; i < batteryCount; ++i)
        {
            int offset = 7 + (5 * i);
            quint8 type = static_cast<quint8>(packet[offset]);

            // Verify spacer and end bytes
            if (static_cast<quint8>(packet[offset + 1]) != 0x01 ||
                static_cast<quint8>(packet[offset + 4]) != 0x01)
            {
                return false;
            }

            Component comp = static_cast<Component>(type);
            auto level = static_cast<quint8>(packet[offset + 2]);
            auto status = static_cast<BatteryStatus>(packet[offset + 3]);

            if (status != BatteryStatus::Disconnected)
            {
                newStates[comp] = {level, status};
                lastReportedMs[comp] = QDateTime::currentMSecsSinceEpoch();
            }
            else
            {
                // Out of range (e.g. case put away): keep the last known level
                // but stop reporting it as available/charging.
                newStates[comp].status = BatteryStatus::Disconnected;
            }

            // If this is a pod (Left or Right), add it to the list
            if (comp == Component::Left || comp == Component::Right || comp == Component::Headset)
            {
                podsInPacket.append(comp);
            }
        }

        // Update states
        states = newStates;
        missing.clear();
        touch(QDateTime::currentMSecsSinceEpoch());

        // Set primary and secondary pods based on order
        if (!podsInPacket.isEmpty())
        {
            if (podsInPacket.count() == 1 && podsInPacket[0] == Component::Headset) {
                // AirPods Max
                if (primaryPod != Component::Headset)
                {
                    primaryPod = Component::Headset;
                    emit primaryChanged();
                }
            } else {
                Component newPrimaryPod = podsInPacket[0]; // First pod is primary
                if (newPrimaryPod != primaryPod)
                {
                    primaryPod = newPrimaryPod;
                    emit primaryChanged();
                }
            }
        }
        if (podsInPacket.size() >= 2)
        {
            secondaryPod = podsInPacket[1]; // Second pod is secondary
        }

        // Emit signal to notify about battery status change
        emit batteryStatusChanged();

        if (primaryPod == Component::Headset) {
            LOG_DEBUG("Primary Pod:" << primaryPod);
        } else {
            // Log which is left and right pod
            LOG_DEBUG("Primary Pod:" << primaryPod);
            LOG_DEBUG("Secondary Pod:" << secondaryPod);
        }

        return true;
    }

    // Battery part of a decrypted BLE advertisement (AirPods not connected).
    // A component the AirPods don't report right now keeps its last level but
    // stops being available after a grace period; until then the two buds may
    // simply be taking turns, each reporting only what it can see.
    bool parseEncryptedPacket(const QByteArray &packet, bool isLeftPodPrimary, bool podInCase,
                              bool isHeadset, qint64 nowMs = QDateTime::currentMSecsSinceEpoch())
    {
        // Validate packet size (expect 16 bytes based on provided payloads)
        if (packet.size() != 16)
        {
            return false;
        }

        const auto left = formatBattery(packet.at(isLeftPodPrimary ? 1 : 2));
        const auto right = formatBattery(packet.at(isLeftPodPrimary ? 2 : 1));
        const auto caseBattery = formatBattery(packet.at(3));
        for (const auto &reported : {left, right, caseBattery})
        {
            // Not a percentage: the payload was decrypted with a wrong key.
            if (reported.second > 100 && reported.second != kNotReported)
                return false;
        }

        bool primaryChangedNow = false;
        if (isHeadset) {
            for (const auto &reported : {left, right, caseBattery})
            {
                if (reported.second == kNotReported)
                    continue;
                if (primaryPod != Component::Headset)
                {
                    primaryPod = Component::Headset;
                    primaryChangedNow = true;
                }
                applyReport(Component::Headset, reported, nowMs);
                break;
            }
        } else {
            applyReport(Component::Left, left, nowMs);
            applyReport(Component::Right, right, nowMs);
            // Only a bud that sits in the case knows the case level.
            applyReport(Component::Case,
                        podInCase ? caseBattery : std::make_pair(false, kNotReported), nowMs);

            const Component newPrimary = isLeftPodPrimary ? Component::Left : Component::Right;
            secondaryPod = isLeftPodPrimary ? Component::Right : Component::Left;
            if (newPrimary != primaryPod)
            {
                primaryPod = newPrimary;
                primaryChangedNow = true;
            }
        }
        touch(nowMs);
        emit batteryStatusChanged();
        if (primaryChangedNow)
            emit primaryChanged();

        return true;
    }

    // When the levels were last confirmed by the AirPods, in ms since the
    // epoch; 0 if never. Moves in steps of kTouchStepMs to keep D-Bus quiet.
    qint64 updatedMs() const { return m_updatedMs; }

    // The AirPods are still in range and have nothing new to report.
    void confirm(qint64 nowMs = QDateTime::currentMSecsSinceEpoch())
    {
        if (m_updatedMs == 0)
            return;
        const qint64 before = m_updatedMs;
        touch(nowMs);
        bool changed = m_updatedMs != before;
        for (const Component component : {Component::Left, Component::Right, Component::Case, Component::Headset})
        {
            if (!missing.contains(component))
                lastReportedMs[component] = nowMs;
            else
                changed |= expire(component, nowMs);
        }
        if (changed)
            emit batteryStatusChanged();
    }

    void assumeNotCharging()
    {
        bool changed = false;
        for (BatteryState &state : states)
        {
            if (state.status != BatteryStatus::Charging)
                continue;
            state.status = BatteryStatus::Discharging;
            changed = true;
        }
        if (changed)
            emit batteryStatusChanged();
    }

    // Last known levels, kept across daemon restarts. Charging is left out:
    // there is no telling whether it still is by the time this is read.
    QVariantMap save() const
    {
        QVariantMap out;
        for (const auto &[component, key] : kSavedComponents)
        {
            const BatteryState state = states.value(component);
            if (state.status != BatteryStatus::Disconnected)
                out.insert(QLatin1String(key), int(state.level));
        }
        if (!out.isEmpty())
            out.insert(QStringLiteral("updated"), m_updatedMs);
        return out;
    }

    void restore(const QVariantMap &saved)
    {
        const qint64 updated = saved.value(QStringLiteral("updated")).toLongLong();
        if (updated <= 0)
            return;
        for (const auto &[component, key] : kSavedComponents)
        {
            bool ok = false;
            const int level = saved.value(QLatin1String(key)).toInt(&ok);
            if (ok && level >= 0 && level <= 100)
                states[component] = {static_cast<quint8>(level), BatteryStatus::Discharging};
        }
        if (states.value(Component::Headset).status != BatteryStatus::Disconnected)
            primaryPod = Component::Headset;
        m_updatedMs = updated;
        emit batteryStatusChanged();
        emit primaryChanged();
    }

    // Get the raw state for a component
    BatteryState getState(Component comp) const
    {
        return states.value(comp, {});
    }

    // Get a formatted status string including charging state
    QString getComponentStatus(Component comp) const
    {
        BatteryState state = getState(comp);
        if (state.level == 0)
        {
            return "Unknown";
        }

        QString statusStr;
        switch (state.status)
        {
        case BatteryStatus::Charging:
            statusStr = "Charging";
            break;
        case BatteryStatus::Discharging:
            statusStr = "Discharging";
            break;
        case BatteryStatus::Disconnected:
            statusStr = "Disconnected";
            break;
        default:
            statusStr = "Invalid";
            break;
        }
        return QString("%1% (%2)").arg(state.level).arg(statusStr);
    }

    Component getPrimaryPod() const { return primaryPod; }
    Component getSecondaryPod() const { return secondaryPod; }

    quint8 getLeftPodLevel() const { return states.value(Component::Left).level; }
    bool isLeftPodCharging() const { return isStatus(Component::Left, BatteryStatus::Charging); }
    bool isLeftPodAvailable() const { return !isStatus(Component::Left, BatteryStatus::Disconnected); }
    quint8 getRightPodLevel() const { return states.value(Component::Right).level; }
    bool isRightPodCharging() const { return isStatus(Component::Right, BatteryStatus::Charging); }
    bool isRightPodAvailable() const { return !isStatus(Component::Right, BatteryStatus::Disconnected); }
    quint8 getCaseLevel() const { return states.value(Component::Case).level; }
    bool isCaseCharging() const { return isStatus(Component::Case, BatteryStatus::Charging); }
    bool isCaseAvailable() const { return !isStatus(Component::Case, BatteryStatus::Disconnected); }
    quint8 getHeadsetLevel() const { return states.value(Component::Headset).level; }
    bool isHeadsetCharging() const { return isStatus(Component::Headset, BatteryStatus::Charging); }
    bool isHeadsetAvailable() const { return !isStatus(Component::Headset, BatteryStatus::Disconnected); }

signals:
    void batteryStatusChanged();
    void primaryChanged();

private:
    bool isStatus(Component component, BatteryStatus status) const
    {
        return states.value(component).status == status;
    }

    static constexpr int kNotReported = 0x7F;
    static constexpr qint64 kReportGraceMs = 60000;
    static constexpr qint64 kTouchStepMs = 30000;
    static constexpr std::pair<Component, const char *> kSavedComponents[] = {
        {Component::Left, "left"},
        {Component::Right, "right"},
        {Component::Case, "case"},
        {Component::Headset, "headset"},
    };

    // One component of a BLE advertisement: (charging, level).
    void applyReport(Component component, const std::pair<bool, int> &reported, qint64 nowMs)
    {
        if (reported.second != kNotReported)
        {
            states[component] = {static_cast<quint8>(reported.second),
                                 reported.first ? BatteryStatus::Charging : BatteryStatus::Discharging};
            lastReportedMs[component] = nowMs;
            missing.remove(component);
        }
        else
        {
            missing.insert(component);
            expire(component, nowMs);
        }
    }

    bool expire(Component component, qint64 nowMs)
    {
        if (states.value(component).status == BatteryStatus::Disconnected
            || qAbs(nowMs - lastReportedMs.value(component, 0)) <= kReportGraceMs)
            return false;
        states[component].status = BatteryStatus::Disconnected;
        return true;
    }

    void touch(qint64 nowMs)
    {
        if (qAbs(nowMs - m_updatedMs) >= kTouchStepMs)
            m_updatedMs = nowMs;
    }

    static std::pair<bool, int> formatBattery(char raw)
    {
        const auto byteVal = static_cast<unsigned char>(raw);
        bool charging = (byteVal & 0x80) != 0;
        int level = byteVal & 0x7F;
        return std::make_pair(charging, level);
    }

    QMap<Component, BatteryState> states;
    QMap<Component, qint64> lastReportedMs;
    QSet<Component> missing; // not in the latest BLE advertisement
    qint64 m_updatedMs = 0;
    Component primaryPod = Component::Left;
    Component secondaryPod = Component::Right;
};

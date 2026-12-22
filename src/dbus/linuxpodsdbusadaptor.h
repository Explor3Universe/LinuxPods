// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QDBusAbstractAdaptor>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QMetaProperty>
#include <QTimer>
#include "service/linuxpodsservice.h"

// D-Bus adaptor that exposes LinuxPodsService on the session bus.
//
//   Service:   io.github.Explor3Universe.LinuxPods
//   Path:      /io/github/Explor3Universe/LinuxPods
//   Interface: io.github.Explor3Universe.LinuxPods.Manager
//
// All properties are read-only on D-Bus; mutations go through methods.
// PropertiesChanged is emitted (coalesced, with the changed values) by
// flushPropertiesChanged() below.
class LinuxPodsDBusAdaptor : public QDBusAbstractAdaptor
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "io.github.Explor3Universe.LinuxPods.Manager")

    // ── Connection ──────────────────────────────────────────────────
    Q_PROPERTY(bool Connected READ connected)
    Q_PROPERTY(QString DeviceName READ deviceName)
    Q_PROPERTY(QString DeviceModel READ deviceModel)
    Q_PROPERTY(QString BluetoothAddress READ bluetoothAddress)

    // ── Battery ─────────────────────────────────────────────────────
    Q_PROPERTY(uchar LeftBatteryLevel READ leftBatteryLevel)
    Q_PROPERTY(bool LeftBatteryCharging READ leftBatteryCharging)
    Q_PROPERTY(bool LeftBatteryAvailable READ leftBatteryAvailable)
    Q_PROPERTY(uchar RightBatteryLevel READ rightBatteryLevel)
    Q_PROPERTY(bool RightBatteryCharging READ rightBatteryCharging)
    Q_PROPERTY(bool RightBatteryAvailable READ rightBatteryAvailable)
    Q_PROPERTY(uchar CaseBatteryLevel READ caseBatteryLevel)
    Q_PROPERTY(bool CaseBatteryCharging READ caseBatteryCharging)
    Q_PROPERTY(bool CaseBatteryAvailable READ caseBatteryAvailable)
    Q_PROPERTY(uchar HeadsetBatteryLevel READ headsetBatteryLevel)
    Q_PROPERTY(bool HeadsetBatteryCharging READ headsetBatteryCharging)
    Q_PROPERTY(bool HeadsetBatteryAvailable READ headsetBatteryAvailable)
    // Unix time (s) at which the AirPods last confirmed the levels, 0 if
    // never. Levels are also reported while Connected is false: then they
    // come from BLE advertisements, or are the last known ones.
    Q_PROPERTY(qlonglong BatteryUpdated READ batteryUpdated)

    // ── Ear detection ───────────────────────────────────────────────
    Q_PROPERTY(bool LeftPodInEar READ leftPodInEar)
    Q_PROPERTY(bool RightPodInEar READ rightPodInEar)
    Q_PROPERTY(bool LeftPodInCase READ leftPodInCase)
    Q_PROPERTY(bool RightPodInCase READ rightPodInCase)

    // ── Noise control ───────────────────────────────────────────────
    Q_PROPERTY(int NoiseControlMode READ noiseControlMode)
    Q_PROPERTY(int AdaptiveNoiseLevel READ adaptiveNoiseLevel)

    // ── Feature toggles ─────────────────────────────────────────────
    Q_PROPERTY(bool ConversationalAwareness READ conversationalAwareness)
    Q_PROPERTY(bool HearingAidEnabled READ hearingAidEnabled)
    Q_PROPERTY(bool OneBudANCMode READ oneBudANCMode)

    // ── Settings ────────────────────────────────────────────────────
    Q_PROPERTY(int EarDetectionBehavior READ earDetectionBehavior)
    Q_PROPERTY(bool NotificationsEnabled READ notificationsEnabled)
    Q_PROPERTY(bool AutoStartEnabled READ autoStartEnabled)
    Q_PROPERTY(int RetryAttempts READ retryAttempts)
    Q_PROPERTY(bool CrossDeviceEnabled READ crossDeviceEnabled)

    // ── Magic Cloud Keys ────────────────────────────────────────────
    Q_PROPERTY(QString MagicAccIRK READ magicAccIRK)
    Q_PROPERTY(QString MagicAccEncKey READ magicAccEncKey)

public:
    explicit LinuxPodsDBusAdaptor(LinuxPodsService *service)
        : QDBusAbstractAdaptor(service)
        , m_service(service)
    {
        // Auto-relay only forwards signals with identical names; the service
        // emits deviceConnected/deviceDisconnected, so wire them explicitly.
        connect(m_service, &LinuxPodsService::deviceConnected,
                this, &LinuxPodsDBusAdaptor::DeviceConnected);
        connect(m_service, &LinuxPodsService::deviceDisconnected,
                this, &LinuxPodsDBusAdaptor::DeviceDisconnected);

        // Many service signals fire in bursts (one BLE advertisement or
        // battery packet triggers several). Collect them and send a single
        // PropertiesChanged with only the values that really changed.
        m_flushTimer.setSingleShot(true);
        m_flushTimer.setInterval(50);
        connect(&m_flushTimer, &QTimer::timeout, this,
                &LinuxPodsDBusAdaptor::flushPropertiesChanged);
        auto emitAll = [this]() {
            if (!m_flushTimer.isActive())
                m_flushTimer.start();
        };

        connect(m_service, &LinuxPodsService::connectionChanged, this, emitAll);
        connect(m_service, &LinuxPodsService::batteryStatusChanged, this, emitAll);
        connect(m_service, &LinuxPodsService::noiseControlModeChanged, this, emitAll);
        connect(m_service, &LinuxPodsService::conversationalAwarenessChanged, this, emitAll);
        connect(m_service, &LinuxPodsService::hearingAidEnabledChanged, this, emitAll);
        connect(m_service, &LinuxPodsService::earDetectionBehaviorChanged, this, emitAll);
        connect(m_service, &LinuxPodsService::notificationsEnabledChanged, this, emitAll);
        connect(m_service, &LinuxPodsService::retryAttemptsChanged, this, emitAll);
        connect(m_service, &LinuxPodsService::crossDeviceEnabledChanged, this, emitAll);

        // Forward DeviceInfo sub-signals
        connect(m_service->deviceInfo(), &DeviceInfo::deviceNameChanged, this, emitAll);
        connect(m_service->deviceInfo(), &DeviceInfo::modelChanged, this, emitAll);
        connect(m_service->deviceInfo(), &DeviceInfo::bluetoothAddressChanged, this, emitAll);
        connect(m_service->deviceInfo(), &DeviceInfo::oneBudANCModeChanged, this, emitAll);
        connect(m_service->deviceInfo(), &DeviceInfo::adaptiveNoiseLevelChanged, this, emitAll);
        connect(m_service->deviceInfo(), &DeviceInfo::primaryChanged, this, emitAll);
        connect(m_service->deviceInfo()->getBattery(), &Battery::batteryStatusChanged, this, emitAll);
        connect(m_service->deviceInfo()->getEarDetection(), &EarDetection::statusChanged, this, emitAll);
        connect(m_service->deviceInfo()->getBattery(), &Battery::primaryChanged, this, emitAll);
        connect(m_service->deviceInfo(), &DeviceInfo::magicKeysChanged, this, emitAll);
        connect(m_service->autoStartManager(), &AutoStartManager::autoStartEnabledChanged, this, emitAll);

        // Baseline for change detection.
        m_lastValues = currentValues();
    }

    enum class Registration { Ok, NameTaken, BusError };

    // Register this service on the session bus. The bus name doubles as the
    // single-instance lock: if another daemon owns it, report NameTaken so
    // the caller can exit instead of running a second copy.
    static Registration registerService(LinuxPodsService *service)
    {
        auto *adaptor = new LinuxPodsDBusAdaptor(service);
        Q_UNUSED(adaptor)

        QDBusConnection bus = QDBusConnection::sessionBus();
        if (!bus.isConnected())
        {
            LOG_ERROR("D-Bus: no session bus connection");
            return Registration::BusError;
        }
        if (!bus.registerObject(QStringLiteral("/io/github/Explor3Universe/LinuxPods"), service))
        {
            LOG_ERROR("D-Bus: failed to register object: " << bus.lastError().message());
            return Registration::BusError;
        }
        QDBusReply<QDBusConnectionInterface::RegisterServiceReply> reply =
            bus.interface()->registerService(
                QStringLiteral("io.github.Explor3Universe.LinuxPods"),
                QDBusConnectionInterface::DontQueueService,
                QDBusConnectionInterface::DontAllowReplacement);
        if (!reply.isValid())
        {
            LOG_ERROR("D-Bus: RequestName failed: " << reply.error().message());
            return Registration::BusError;
        }
        if (reply.value() != QDBusConnectionInterface::ServiceRegistered)
        {
            LOG_WARN("D-Bus: io.github.Explor3Universe.LinuxPods is owned by another process");
            return Registration::NameTaken;
        }
        LOG_INFO("D-Bus: registered io.github.Explor3Universe.LinuxPods on session bus");
        return Registration::Ok;
    }

    // ── Property getters ────────────────────────────────────────────
    bool connected() const { return m_service->isConnected(); }
    QString deviceName() const { return m_service->deviceInfo()->deviceName(); }
    QString deviceModel() const { return m_service->deviceInfo()->modelNumber(); }
    QString bluetoothAddress() const { return m_service->deviceInfo()->bluetoothAddress(); }

    uchar leftBatteryLevel() const { return m_service->deviceInfo()->getBattery()->getLeftPodLevel(); }
    bool leftBatteryCharging() const { return m_service->deviceInfo()->getBattery()->isLeftPodCharging(); }
    bool leftBatteryAvailable() const { return m_service->deviceInfo()->getBattery()->isLeftPodAvailable(); }
    uchar rightBatteryLevel() const { return m_service->deviceInfo()->getBattery()->getRightPodLevel(); }
    bool rightBatteryCharging() const { return m_service->deviceInfo()->getBattery()->isRightPodCharging(); }
    bool rightBatteryAvailable() const { return m_service->deviceInfo()->getBattery()->isRightPodAvailable(); }
    uchar caseBatteryLevel() const { return m_service->deviceInfo()->getBattery()->getCaseLevel(); }
    bool caseBatteryCharging() const { return m_service->deviceInfo()->getBattery()->isCaseCharging(); }
    bool caseBatteryAvailable() const { return m_service->deviceInfo()->getBattery()->isCaseAvailable(); }
    uchar headsetBatteryLevel() const { return m_service->deviceInfo()->getBattery()->getHeadsetLevel(); }
    bool headsetBatteryCharging() const { return m_service->deviceInfo()->getBattery()->isHeadsetCharging(); }
    bool headsetBatteryAvailable() const { return m_service->deviceInfo()->getBattery()->isHeadsetAvailable(); }
    qlonglong batteryUpdated() const { return m_service->deviceInfo()->getBattery()->updatedMs() / 1000; }

    bool leftPodInEar() const { return m_service->deviceInfo()->isLeftPodInEar(); }
    bool rightPodInEar() const { return m_service->deviceInfo()->isRightPodInEar(); }
    bool leftPodInCase() const { return m_service->deviceInfo()->isLeftPodInCase(); }
    bool rightPodInCase() const { return m_service->deviceInfo()->isRightPodInCase(); }

    int noiseControlMode() const { return static_cast<int>(m_service->deviceInfo()->noiseControlMode()); }
    int adaptiveNoiseLevel() const { return m_service->deviceInfo()->adaptiveNoiseLevel(); }

    bool conversationalAwareness() const { return m_service->deviceInfo()->conversationalAwareness(); }
    bool hearingAidEnabled() const { return m_service->deviceInfo()->hearingAidEnabled(); }
    bool oneBudANCMode() const { return m_service->deviceInfo()->oneBudANCMode(); }

    int earDetectionBehavior() const { return m_service->earDetectionBehavior(); }
    bool notificationsEnabled() const { return m_service->notificationsEnabled(); }
    bool autoStartEnabled() const { return m_service->autoStartManager()->autoStartEnabled(); }
    int retryAttempts() const { return m_service->retryAttempts(); }
    bool crossDeviceEnabled() const { return m_service->crossDeviceEnabled(); }

    QString magicAccIRK() const { return m_service->deviceInfo()->magicAccIRKHex(); }
    QString magicAccEncKey() const { return m_service->deviceInfo()->magicAccEncKeyHex(); }

public slots:
    // ── D-Bus methods ───────────────────────────────────────────────
    void SetNoiseControlMode(int mode) { m_service->setNoiseControlModeInt(mode); }
    void SetAdaptiveNoiseLevel(int level) { m_service->setAdaptiveNoiseLevel(level); }
    void SetConversationalAwareness(bool enabled) { m_service->setConversationalAwareness(enabled); }
    void SetHearingAidEnabled(bool enabled) { m_service->setHearingAidEnabled(enabled); }
    void SetOneBudANCMode(bool enabled) { m_service->setOneBudANCMode(enabled); }
    void SetEarDetectionBehavior(int behavior) { m_service->setEarDetectionBehavior(behavior); }
    void SetNotificationsEnabled(bool enabled) { m_service->setNotificationsEnabled(enabled); }
    void SetAutoStartEnabled(bool enabled) { m_service->autoStartManager()->setAutoStartEnabled(enabled); }
    void SetRetryAttempts(int attempts) { m_service->setRetryAttempts(attempts); }
    void SetCrossDeviceEnabled(bool enabled) { m_service->setCrossDeviceEnabled(enabled); }
    void RenameDevice(const QString &name) { m_service->renameDevice(name); }
    void SetPhoneMac(const QString &mac) { m_service->setPhoneMac(mac); }
    void RequestMagicCloudKeys() { m_service->requestMagicCloudKeys(); }

signals:
    // ── D-Bus signals ───────────────────────────────────────────────
    void DeviceConnected(const QString &name);
    void DeviceDisconnected();

private:
    // Current values of all D-Bus properties declared on this adaptor.
    QVariantMap currentValues() const
    {
        QVariantMap values;
        const QMetaObject *mo = metaObject();
        for (int i = mo->propertyOffset(); i < mo->propertyCount(); ++i)
        {
            const QMetaProperty prop = mo->property(i);
            values.insert(QString::fromLatin1(prop.name()), prop.read(this));
        }
        return values;
    }

    void flushPropertiesChanged()
    {
        const QVariantMap now = currentValues();
        QVariantMap changed;
        QStringList invalidated;
        for (auto it = now.constBegin(); it != now.constEnd(); ++it)
        {
            if (m_lastValues.value(it.key()) == it.value())
                continue;
            // Don't broadcast key material in signals; clients can Get() it.
            if (it.key().startsWith(QLatin1String("MagicAcc")))
                invalidated << it.key();
            else
                changed.insert(it.key(), it.value());
        }
        m_lastValues = now;
        if (changed.isEmpty() && invalidated.isEmpty())
            return;

        QDBusMessage signal = QDBusMessage::createSignal(
            QStringLiteral("/io/github/Explor3Universe/LinuxPods"),
            QStringLiteral("org.freedesktop.DBus.Properties"),
            QStringLiteral("PropertiesChanged"));
        signal << QStringLiteral("io.github.Explor3Universe.LinuxPods.Manager");
        signal << changed;
        signal << invalidated;
        QDBusConnection::sessionBus().send(signal);
    }

    QTimer m_flushTimer;
    QVariantMap m_lastValues;
    LinuxPodsService *m_service;
};

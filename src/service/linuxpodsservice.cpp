// SPDX-License-Identifier: GPL-3.0-or-later

#include "service/linuxpodsservice.h"

#include <QDateTime>
#include <QLoggingCategory>
#include <QProcessEnvironment>

#include <utility>

Q_DECLARE_LOGGING_CATEGORY(linuxpods)

namespace {
// Without a broadcast for this long, "worn" and "charging" are out of date.
constexpr int kSilenceMs = 10 * 60 * 1000;
}

LinuxPodsService::LinuxPodsService(bool debugMode, QObject *parent)
    : QObject(parent)
    , m_debugMode(debugMode)
    , m_settings(new QSettings("AirPodsTrayApp", "AirPodsTrayApp", this))
    , m_deviceInfo(new DeviceInfo(this))
    , m_autoStartManager(new AutoStartManager(this))
    , m_bleManager(new BleManager(this))
    , m_systemSleepMonitor(new SystemSleepMonitor(this))
{
    QLoggingCategory::setFilterRules(
        QString("linuxpods.debug=%1").arg(debugMode ? "true" : "false"));
    LOG_INFO("LinuxPodsService: initializing");

    // Media controller
    m_mediaController = new MediaController(this);
    connect(m_mediaController, &MediaController::mediaStateChanged,
            this, &LinuxPodsService::onMediaStateChanged);
    m_mediaController->followMediaChanges();

    // BlueZ monitor
    m_monitor = new BluetoothMonitor(this);
    connect(m_monitor, &BluetoothMonitor::deviceConnected,
            this, &LinuxPodsService::onBluezDeviceConnected);
    connect(m_monitor, &BluetoothMonitor::deviceDisconnected,
            this, &LinuxPodsService::onBluezDeviceDisconnected);
    // Bluetooth switched back on: resume the BLE scan that paused itself.
    connect(m_monitor, &BluetoothMonitor::adapterAvailable, this, [this]() {
        QTimer::singleShot(1500, this, [this]() {
            if (!isConnected() && !m_deviceInfo->magicAccIRK().isEmpty())
                m_bleManager->restartScan();
        });
    });

    // BLE proximity scanner
    connect(m_bleManager, &BleManager::deviceFound,
            this, &LinuxPodsService::onBleDeviceFound);
    connect(m_bleManager, &BleManager::deviceSeen,
            this, &LinuxPodsService::onBleDeviceSeen);

    // Keep the last known levels on disk, but don't write for every packet.
    m_saveBatteryTimer.setSingleShot(true);
    m_saveBatteryTimer.setInterval(10000);
    connect(&m_saveBatteryTimer, &QTimer::timeout, this, &LinuxPodsService::saveLastBattery);
    connect(m_deviceInfo->getBattery(), &Battery::batteryStatusChanged,
            this, &LinuxPodsService::onBatteryChanged);
    connect(m_deviceInfo->getEarDetection(), &EarDetection::statusChanged,
            this, &LinuxPodsService::logPlaces);

    m_silenceTimer.setSingleShot(true);
    m_silenceTimer.setInterval(kSilenceMs);
    connect(&m_silenceTimer, &QTimer::timeout, this, &LinuxPodsService::onAirPodsSilent);

    // Battery primary-changed → forward
    connect(m_deviceInfo->getBattery(), &Battery::primaryChanged,
            this, &LinuxPodsService::connectionChanged);

    // System sleep/wake
    connect(m_systemSleepMonitor, &SystemSleepMonitor::systemGoingToSleep,
            this, &LinuxPodsService::onSystemGoingToSleep);
    connect(m_systemSleepMonitor, &SystemSleepMonitor::systemWakingUp,
            this, &LinuxPodsService::onSystemWakingUp);

    // Forward DeviceInfo signals for D-Bus / UI convenience
    connect(m_deviceInfo, &DeviceInfo::batteryStatusChanged,
            this, &LinuxPodsService::batteryStatusChanged);
    connect(m_deviceInfo, &DeviceInfo::noiseControlModeChangedInt,
            this, &LinuxPodsService::noiseControlModeChanged);
    connect(m_deviceInfo, &DeviceInfo::conversationalAwarenessChanged,
            this, &LinuxPodsService::conversationalAwarenessChanged);
    connect(m_deviceInfo, &DeviceInfo::hearingAidEnabledChanged,
            this, &LinuxPodsService::hearingAidEnabledChanged);

    // Load persisted settings
    m_crossDevice.isEnabled = loadCrossDeviceEnabled();
    setEarDetectionBehavior(loadEarDetectionSettings());
    setRetryAttempts(loadRetryAttempts());
    m_notificationsEnabled = loadNotificationsEnabled();

    LOG_INFO("LinuxPodsService: initialized");
}

LinuxPodsService::~LinuxPodsService()
{
    saveCrossDeviceEnabled();
    saveEarDetectionSettings();
    saveLastBattery();
    closeSocket();
    closePhoneSocket();
}

void LinuxPodsService::initialize()
{
    // Stored name/model/keys first: BLE scanning needs the IRK, and a live
    // connection started below overwrites these with fresh values.
    m_deviceInfo->loadFromSettings(*m_settings);
    loadLastBattery();

    // AirPods that are already connected in BlueZ (with services resolved)
    // are reported via onBluezDeviceConnected().
    m_monitor->checkAlreadyConnectedDevices();

    connectToPhone();
    if (!isConnected())
    {
        startBleScanIfUseful();
    }
}

// ─── Accessors ──────────────────────────────────────────────────────

bool LinuxPodsService::isConnected() const
{
    bool connected = m_socket && m_socket->isOpen()
                     && m_socket->state() == QBluetoothSocket::SocketState::ConnectedState;
    return connected;
}

int LinuxPodsService::earDetectionBehavior() const
{
    return m_mediaController->getEarDetectionBehavior();
}

// ─── Commands ───────────────────────────────────────────────────────

void LinuxPodsService::setNoiseControlMode(NoiseControlMode mode)
{
    // Don't skip what looks like the current mode: the AirPods take about a
    // second to report a change, and until then this may be the way back.
    LOG_INFO("Setting noise control mode to: " << static_cast<int>(mode));
    QByteArray packet = AirPodsPackets::NoiseControl::getPacketForMode(mode);
    writePacketToSocket(packet, "Noise control mode packet written: ");
}

void LinuxPodsService::setNoiseControlModeInt(int mode)
{
    if (mode < 0 || mode > static_cast<int>(NoiseControlMode::Adaptive))
    {
        LOG_ERROR("Invalid noise control mode: " << mode);
        return;
    }
    setNoiseControlMode(static_cast<NoiseControlMode>(mode));
}

void LinuxPodsService::setAdaptiveNoiseLevel(int level)
{
    level = qBound(0, level, 100);
    if (m_deviceInfo->adaptiveNoiseLevel() != level && m_deviceInfo->adaptiveModeActive())
    {
        QByteArray packet = AirPodsPackets::AdaptiveNoise::getPacket(level);
        if (writePacketToSocket(packet, "Adaptive noise level packet written: "))
            m_deviceInfo->setAdaptiveNoiseLevel(level);
    }
}

void LinuxPodsService::setConversationalAwareness(bool enabled)
{
    LOG_INFO("Setting conversational awareness to: " << (enabled ? "enabled" : "disabled"));
    QByteArray packet = enabled ? AirPodsPackets::ConversationalAwareness::ENABLED
                                : AirPodsPackets::ConversationalAwareness::DISABLED;
    // Only reflect the new state if the command actually went out.
    if (writePacketToSocket(packet, "Conversational awareness packet written: "))
        m_deviceInfo->setConversationalAwareness(enabled);
}

void LinuxPodsService::setHearingAidEnabled(bool enabled)
{
    LOG_INFO("Setting hearing aid to: " << (enabled ? "enabled" : "disabled"));
    QByteArray packet = enabled ? AirPodsPackets::HearingAid::ENABLED
                                : AirPodsPackets::HearingAid::DISABLED;
    if (writePacketToSocket(packet, "Hearing aid packet written: "))
        m_deviceInfo->setHearingAidEnabled(enabled);
}

void LinuxPodsService::setOneBudANCMode(bool enabled)
{
    if (m_deviceInfo->oneBudANCMode() == enabled)
    {
        LOG_INFO("One Bud ANC mode already " << (enabled ? "enabled" : "disabled"));
        return;
    }
    LOG_INFO("Setting One Bud ANC mode to: " << (enabled ? "enabled" : "disabled"));
    QByteArray packet = enabled ? AirPodsPackets::OneBudANCMode::ENABLED
                                : AirPodsPackets::OneBudANCMode::DISABLED;
    if (writePacketToSocket(packet, "One Bud ANC mode packet written: "))
    {
        m_deviceInfo->setOneBudANCMode(enabled);
    }
    else
    {
        LOG_ERROR("Failed to send One Bud ANC mode command: socket not open");
    }
}

void LinuxPodsService::setEarDetectionBehavior(int behavior)
{
    if (behavior < MediaController::PauseWhenOneRemoved
        || behavior > MediaController::Disabled)
    {
        LOG_ERROR("Invalid ear detection behavior: " << behavior);
        return;
    }
    if (behavior == earDetectionBehavior())
    {
        return;
    }
    m_mediaController->setEarDetectionBehavior(
        static_cast<MediaController::EarDetectionBehavior>(behavior));
    saveEarDetectionSettings();
    emit earDetectionBehaviorChanged(behavior);
}

void LinuxPodsService::setCrossDeviceEnabled(bool enabled)
{
    if (m_crossDevice.isEnabled == enabled) return;
    m_crossDevice.isEnabled = enabled;
    saveCrossDeviceEnabled();
    connectToPhone();
    emit crossDeviceEnabledChanged(enabled);
}

void LinuxPodsService::setNotificationsEnabled(bool enabled)
{
    if (m_notificationsEnabled != enabled)
    {
        m_notificationsEnabled = enabled;
        saveNotificationsEnabled(enabled);
        emit notificationsEnabledChanged(enabled);
    }
}

void LinuxPodsService::setRetryAttempts(int attempts)
{
    attempts = qBound(0, attempts, 10);
    if (m_retryAttempts != attempts)
    {
        m_retryAttempts = attempts;
        saveRetryAttempts(attempts);
        emit retryAttemptsChanged(attempts);
    }
}

void LinuxPodsService::renameDevice(const QString &newName)
{
    if (newName.isEmpty())
    {
        LOG_WARN("Cannot set empty name");
        return;
    }
    if (newName.toUtf8().size() > 32)
    {
        LOG_WARN("Name too long, must be 32 bytes (UTF-8) or less");
        return;
    }
    if (newName == m_deviceInfo->deviceName()) return;

    QByteArray packet = AirPodsPackets::Rename::getPacket(newName);
    if (writePacketToSocket(packet, "Rename packet written: "))
    {
        LOG_INFO("Sent rename command for: " << newName);
        m_deviceInfo->setDeviceName(newName);
        m_deviceInfo->saveToSettings(*m_settings);
    }
    else
    {
        LOG_ERROR("Failed to send rename command: socket not open");
    }
}

void LinuxPodsService::setPhoneMac(const QString &mac)
{
    if (mac.trimmed().isEmpty())
    {
        // Clearing the saved MAC falls back to PHONE_MAC_ADDRESS (if set).
        m_settings->remove("crossdevice/phoneMac");
        LOG_INFO("Saved phone MAC cleared");
        m_phoneMacStatus = QStringLiteral("Phone MAC cleared");
        emit phoneMacStatusChanged(m_phoneMacStatus);
        closePhoneSocket();
        m_phoneConnectThrottle.invalidate();
        connectToPhone();
        return;
    }

    const QString normalized = normalizeMac(mac);
    if (normalized.isEmpty())
    {
        LOG_ERROR("Invalid MAC address format: " << mac);
        m_phoneMacStatus = QStringLiteral("Invalid MAC: ") + mac;
        emit phoneMacStatusChanged(m_phoneMacStatus);
        return;
    }

    // Persist it: the environment variable alone was lost on every restart.
    m_settings->setValue("crossdevice/phoneMac", normalized);
    LOG_INFO("Phone MAC set to: " << normalized);

    m_phoneMacStatus = QStringLiteral("Updated MAC: ") + normalized;
    emit phoneMacStatusChanged(m_phoneMacStatus);

    closePhoneSocket();
    m_phoneConnectThrottle.invalidate();
    connectToPhone();
}

void LinuxPodsService::requestMagicCloudKeys()
{
    if (!m_socket || !m_socket->isOpen())
    {
        LOG_ERROR("Socket not open, cannot request Magic Cloud Keys");
        return;
    }
    writePacketToSocket(AirPodsPackets::MagicPairing::REQUEST_MAGIC_CLOUD_KEYS,
                        "Magic Pairing packet written: ");
}

void LinuxPodsService::connectToDevice(const QString &address)
{
    LOG_INFO("Connecting to device with address: " << address);
    QBluetoothAddress btAddress(address);
    QBluetoothDeviceInfo device(btAddress, "", 0);
    connectToDevice(device);
}

// ─── BlueZ slots ────────────────────────────────────────────────────

void LinuxPodsService::onBluezDeviceConnected(const QString &address, const QString &name)
{
    if (!isConnected())
        m_retryCount = 0; // a new BlueZ connection gets the fast retries again
    QBluetoothDeviceInfo device(QBluetoothAddress(address), name, 0);
    // False for a repeated report of a connection we already have or are
    // setting up (BlueZ sends Connected and ServicesResolved separately).
    if (!connectToDevice(device))
        return;

    QTimer::singleShot(2000, this, [this, address]() {
        QString formatted = QString(address).replace(":", "_");
        m_mediaController->setConnectedDeviceMacAddress(formatted);
        m_mediaController->activateA2dpProfile();
        LOG_DEBUG("A2DP profile check done for newly connected device");
    });
}

void LinuxPodsService::onBluezDeviceDisconnected(const QString &address, const QString &name)
{
    Q_UNUSED(name)
    const QString current = m_deviceInfo->bluetoothAddress();
    if (current.isEmpty())
    {
        // The AAP socket noticed first and already handled the disconnect.
        LOG_DEBUG("BlueZ reports " << address << " disconnected (already handled)");
        return;
    }
    if (address == current)
    {
        handleDeviceDisconnected(QBluetoothAddress(address));
    }
    else
    {
        LOG_WARN("Disconnected device does not match connected device: "
                 << address << " != " << m_deviceInfo->bluetoothAddress());
    }
}

void LinuxPodsService::onBleDeviceFound(const BleInfo &device)
{
    // A connection knows better.
    if (isConnected())
        return;
    // The stored keys can be older than the AirPods used last, if those never
    // sent theirs: don't show one pair's levels as the other's.
    if (m_batteryAddress.isEmpty())
        m_batteryAddress = m_keysAddress;
    if (!m_keysAddress.isEmpty() && m_keysAddress != m_batteryAddress)
        return;
    if (!BLEUtils::isValidIrkRpa(m_deviceInfo->magicAccIRK(), device.address))
        return;

    m_deviceInfo->setModel(device.modelName);
    auto decrypted = BLEUtils::decryptLastBytes(
        device.encryptedPayload, m_deviceInfo->magicAccEncKey());
    if (!m_deviceInfo->getBattery()->parseEncryptedPacket(
            decrypted, device.primaryLeft, device.isThisPodInTheCase,
            isModelHeadset(m_deviceInfo->model())))
        return;
    m_bleAddress = device.address;
    m_silenceTimer.start();

    using Ear = EarDetection::EarDetectionStatus;
    const auto status = [](bool inCase, bool inEar) {
        return inCase ? Ear::InCase : inEar ? Ear::InEar : Ear::NotInEar;
    };
    // "This pod" is the one that sends the advertisement, the primary.
    const bool secondaryInCase = device.areBothPodsInCase
        || (device.isOnePodInCase && !device.isThisPodInTheCase);
    m_deviceInfo->getEarDetection()->overrideEarDetectionStatus(
        status(device.isThisPodInTheCase, device.isPrimaryInEar),
        status(secondaryInCase, device.isSecondaryInEar));
}

void LinuxPodsService::onBleDeviceSeen(const QString &address)
{
    // Same advertisement as before: nothing changed, but the AirPods are
    // still around, so the levels are current.
    if (!isConnected() && !address.isEmpty() && address == m_bleAddress)
    {
        m_deviceInfo->getBattery()->confirm();
        m_silenceTimer.start();
    }
}

void LinuxPodsService::onAirPodsSilent()
{
    if (!isConnected())
        m_deviceInfo->forgetPassingState();
}

void LinuxPodsService::onSystemGoingToSleep()
{
    m_sleptSinceBattery = true;
    if (m_bleManager->isScanning())
    {
        LOG_INFO("Stopping BLE scan before sleep");
        m_bleManager->stopScan();
    }
}

void LinuxPodsService::onSystemWakingUp()
{
    if (!isConnected())
    {
        LOG_INFO("System waking up, starting BLE scan");
        // The timer does not count the time spent asleep.
        if (QDateTime::currentMSecsSinceEpoch()
                - m_deviceInfo->getBattery()->updatedMs() > kSilenceMs)
            onAirPodsSilent();
        startBleScanIfUseful();
    }

    if (isConnected() && m_deviceInfo
        && !m_deviceInfo->bluetoothAddress().isEmpty())
    {
        LOG_INFO("AirPods connected after wake-up, re-activating A2DP");
        m_mediaController->setConnectedDeviceMacAddress(
            m_deviceInfo->bluetoothAddress().replace(":", "_"));
        QTimer::singleShot(1000, this, [this]() {
            m_mediaController->activateA2dpProfile();
        });
    }

    // With a working link there is nothing to look for; re-reporting every
    // connected AirPods device would make two of them steal the link from
    // each other.
    if (!isConnected())
        m_monitor->checkAlreadyConnectedDevices();
}

void LinuxPodsService::onMediaStateChanged(MediaController::MediaState state)
{
    if (state != MediaController::MediaState::Playing)
        return;

    // Taking the AirPods over from the phone is part of the cross-device
    // feature; without it, local playback must not trigger connects.
    if (!m_crossDevice.isEnabled)
        return;

    LOG_INFO("Media started playing, sending disconnect request to Android");
    sendDisconnectRequestToAndroid();

    if (isConnected())
        return;
    if (m_lastDeviceAddress.isEmpty())
    {
        LOG_DEBUG("No known AirPods address, not forcing a connection");
        return;
    }
    // Asynchronous: BlueZ reports the connection through BluetoothMonitor,
    // which then opens the AAP channel.
    LOG_INFO("Asking BlueZ to connect " << m_lastDeviceAddress);
    runBluetoothctl({QStringLiteral("connect"), m_lastDeviceAddress});
}

// ─── Protocol internals ─────────────────────────────────────────────

void LinuxPodsService::runBluetoothctl(const QStringList &args)
{
    auto *process = new QProcess(this);
    connect(process, &QProcess::finished, process, &QObject::deleteLater);
    connect(process, &QProcess::errorOccurred, process,
            [process](QProcess::ProcessError error) {
                LOG_WARN("bluetoothctl failed: " << error);
                if (error == QProcess::FailedToStart)
                    process->deleteLater();
            });
    // Never let a hung bluetoothctl linger.
    QTimer::singleShot(15000, process, [process]() {
        if (process->state() != QProcess::NotRunning)
            process->kill();
    });
    process->start(QStringLiteral("bluetoothctl"), args);
}

QString LinuxPodsService::normalizeMac(const QString &mac)
{
    QString hex = mac.trimmed().toUpper();
    static const QRegularExpression withColons("^([0-9A-F]{2}:){5}[0-9A-F]{2}$");
    static const QRegularExpression withDashes("^([0-9A-F]{2}-){5}[0-9A-F]{2}$");
    static const QRegularExpression bare("^[0-9A-F]{12}$");
    if (withColons.match(hex).hasMatch())
        return hex;
    if (withDashes.match(hex).hasMatch())
        return hex.replace('-', ':');
    if (bare.match(hex).hasMatch())
    {
        for (int i = 10; i > 0; i -= 2)
            hex.insert(i, ':');
        return hex;
    }
    return {};
}

void LinuxPodsService::closeSocket()
{
    // Invalidates pending reconnect timers of the old socket.
    ++m_connectGeneration;
    m_connectingAddress.clear();

    QBluetoothSocket *sock = std::exchange(m_socket, nullptr);
    if (!sock)
        return;
    // Drop our handlers first: close() emits disconnected() synchronously,
    // which would otherwise re-enter handleDeviceDisconnected() while we are
    // still tearing this socket down (null dereference).
    sock->disconnect(this);
    sock->close();
    sock->deleteLater();
}

void LinuxPodsService::closePhoneSocket()
{
    QBluetoothSocket *sock = std::exchange(m_phoneSocket, nullptr);
    if (!sock)
        return;
    sock->disconnect(this);
    sock->close();
    sock->deleteLater();
}

void LinuxPodsService::startBleScanIfUseful()
{
    // Without the IRK we cannot recognise our AirPods' advertisements.
    if (m_deviceInfo->magicAccIRK().isEmpty())
    {
        LOG_DEBUG("No IRK stored yet, BLE scan not started");
        return;
    }
    m_bleManager->startScan();
}

bool LinuxPodsService::connectToDevice(const QBluetoothDeviceInfo &device)
{
    if (device.address().isNull())
    {
        LOG_WARN("[connect] Ignoring connect request without address");
        return false;
    }

    if (m_socket && m_socket->isOpen()
        && m_socket->peerAddress() == device.address())
    {
        LOG_DEBUG("[connect] Already connected to: " << device.address().toString());
        return false;
    }
    // BlueZ can report one connection twice (Connected=true, then
    // ServicesResolved=true); don't restart an attempt that is in flight.
    // An attempt that already failed is only waiting for its retry timer:
    // a new report (services just got resolved) retries right away instead.
    if (m_socket && m_connectingAddress == device.address()
        && m_socket->state() != QBluetoothSocket::SocketState::UnconnectedState
        && !m_socket->property("lpFailed").toBool())
    {
        LOG_DEBUG("[connect] Already connecting to: " << device.address().toString());
        return false;
    }

    // After the fast retries are used up, attempts repeat every 30 s for as
    // long as the device stays connected: keep those out of the journal.
    const bool slowRetry = m_retryCount > m_retryAttempts;
    if (slowRetry)
        LOG_DEBUG("[connect] Connecting to " << device.address().toString());
    else
        LOG_INFO("[connect] Connecting to " << device.address().toString());

    if (m_socket)
    {
        LOG_DEBUG("[connect] Closing old socket");
        closeSocket();
    }

    QBluetoothSocket *sock = new QBluetoothSocket(QBluetoothServiceInfo::L2capProtocol);
    m_socket = sock;
    m_connectingAddress = device.address();
    const quint64 generation = m_connectGeneration;

    // ── Connected handler ───────────────────────────────────────────
    connect(sock, &QBluetoothSocket::connected, this, [this, sock]() {
        if (sock != m_socket) return;
        LOG_INFO("[connect] Socket connected, sending handshake");
        m_retryCount = 0;
        sock->setProperty("lpWasConnected", true);

        connect(sock, &QBluetoothSocket::readyRead, this, [this, sock]() {
            if (sock != m_socket) return;
            QByteArray data = sock->readAll();
            QMetaObject::invokeMethod(this, [this, data]() { parseData(data); },
                                      Qt::QueuedConnection);
            QMetaObject::invokeMethod(this, [this, data]() { relayPacketToPhone(data); },
                                      Qt::QueuedConnection);
        });

        connect(sock, &QBluetoothSocket::disconnected, this, [this, sock]() {
            if (sock != m_socket) return;
            LOG_WARN("[connect] Socket disconnected by remote");
            handleDeviceDisconnected(QBluetoothAddress(m_deviceInfo->bluetoothAddress()));
        });

        sendHandshake();
        emit connectionChanged();
    });

    // ── Error handler with retry ────────────────────────────────────
    connect(sock, QOverload<QBluetoothSocket::SocketError>::of(
                &QBluetoothSocket::errorOccurred),
            this, [this, device, sock, generation](QBluetoothSocket::SocketError error) {
        if (sock != m_socket) return;
        if (m_retryCount > m_retryAttempts && !sock->property("lpWasConnected").toBool())
            LOG_DEBUG("[connect] Socket error: " << error << " " << sock->errorString());
        else
            LOG_ERROR("[connect] Socket error: " << error << " " << sock->errorString());

        // Errors on an established link end in disconnected(), handled above.
        if (sock->property("lpWasConnected").toBool()) return;
        // One failure per attempt, even if Qt reports several errors.
        if (sock->property("lpFailed").toBool()) return;
        sock->setProperty("lpFailed", true);

        // Qt may report the error from inside connectToService() or its
        // service discovery and keeps using the socket afterwards; closing
        // it from this handler crashes inside Qt. Decide on the next turn
        // of the event loop instead.
        QMetaObject::invokeMethod(this, [this, device, generation]() {
            if (generation == m_connectGeneration)
                handleConnectFailure(device);
        }, Qt::QueuedConnection);
    });

    // Levels of another pair (or of nobody we know) don't belong here.
    if (m_batteryAddress != device.address().toString())
    {
        m_batteryAddress = device.address().toString();
        m_deviceInfo->getBattery()->reset();
        m_deviceInfo->getEarDetection()->reset();
    }

    // Set before connectToService(): it can report a failure synchronously.
    m_deviceInfo->setBluetoothAddress(device.address().toString());
    m_lastDeviceAddress = device.address().toString();
    sock->connectToService(device.address(),
        QBluetoothUuid("74ec2172-0bad-4d01-8f77-997b2be0722a"));
    notifyAndroidDevice();
    return true;
}

void LinuxPodsService::handleConnectFailure(const QBluetoothDeviceInfo &device)
{
    if (isConnected()) return;

    if (!m_monitor->isDeviceConnected(device.address().toString()))
    {
        LOG_INFO("[connect] Device is no longer connected in BlueZ, not retrying");
        m_retryCount = 0;
        closeSocket();
        m_deviceInfo->setBluetoothAddress(QString());
        emit connectionChanged();
        return;
    }

    int delayMs;
    if (m_retryCount < m_retryAttempts)
    {
        m_retryCount++;
        delayMs = qMin(1500 << (m_retryCount - 1), 30000);
        LOG_INFO("[connect] Retrying (" << m_retryCount << "/" << m_retryAttempts
                 << ") in " << delayMs << " ms");
    }
    else
    {
        // Don't give up while audio is still connected: BlueZ may simply
        // not be ready for the AAP channel yet. Keep trying slowly; the
        // counter stays above the limit until a connect, a disconnect or
        // a fresh BlueZ connection resets it.
        delayMs = 30000;
        if (m_retryCount == m_retryAttempts)
        {
            LOG_WARN("[connect] Failed after " << m_retryAttempts
                     << " attempts, retrying every 30 s while the device stays connected");
            m_retryCount++;
            emit connectionChanged();
        }
        else
        {
            LOG_DEBUG("[connect] Still failing, next attempt in 30 s");
        }
    }

    const quint64 generation = m_connectGeneration;
    QTimer::singleShot(delayMs, this, [this, device, generation]() {
        // The socket was closed or replaced meanwhile (disconnect,
        // another connect request): this retry is obsolete.
        if (generation != m_connectGeneration) return;
        if (isConnected()) return;
        closeSocket(); // drop the failed socket so the retry is not
                       // mistaken for an attempt still in flight
        connectToDevice(device);
    });
}

void LinuxPodsService::sendHandshake()
{
    LOG_INFO("Connected to device, sending initial packets");
    writePacketToSocket(AirPodsPackets::Connection::HANDSHAKE,
                        "Handshake packet written: ");
}

bool LinuxPodsService::writePacketToSocket(const QByteArray &packet,
                                           const QString &logMessage)
{
    // isOpen() is already true while the socket is still connecting.
    if (isConnected())
    {
        if (m_socket->write(packet) == packet.size())
        {
            LOG_DEBUG(logMessage << packet.toHex());
            return true;
        }
        LOG_ERROR("Writing to the AirPods failed: " << m_socket->errorString());
        return false;
    }
    LOG_DEBUG("Not connected, packet not sent");
    return false;
}

void LinuxPodsService::parseData(const QByteArray &data)
{
    LOG_DEBUG("Received: " << data.toHex());

    if (data.startsWith(AirPodsPackets::Parse::HANDSHAKE_ACK))
    {
        writePacketToSocket(AirPodsPackets::Connection::SET_SPECIFIC_FEATURES,
                            "Set specific features packet written: ");
    }
    else if (data.startsWith(AirPodsPackets::Parse::FEATURES_ACK))
    {
        writePacketToSocket(AirPodsPackets::Connection::REQUEST_NOTIFICATIONS,
                            "Request notifications packet written: ");
        QTimer::singleShot(2000, this, [this]() {
            if (m_deviceInfo->batteryStatus().isEmpty())
            {
                writePacketToSocket(AirPodsPackets::Connection::REQUEST_NOTIFICATIONS,
                                    "Request notifications (retry) written: ");
            }
        });
    }
    else if (data.startsWith(AirPodsPackets::MagicPairing::MAGIC_CLOUD_KEYS_HEADER))
    {
        auto keys = AirPodsPackets::MagicPairing::parseMagicCloudKeysPacket(data);
        if (keys.magicAccIRK.isEmpty() || keys.magicAccEncKey.isEmpty())
        {
            // Keep the stored keys: without them the AirPods can't be
            // recognised while they are not connected.
            LOG_WARN("Ignoring malformed Magic Cloud Keys packet");
            return;
        }
        LOG_INFO("Received Magic Cloud Keys");
        m_deviceInfo->setMagicAccIRK(keys.magicAccIRK);
        m_deviceInfo->setMagicAccEncKey(keys.magicAccEncKey);
        m_deviceInfo->saveToSettings(*m_settings);
        m_keysAddress = m_deviceInfo->bluetoothAddress();
        m_settings->setValue(QStringLiteral("DeviceInfo/keysAddress"), m_keysAddress);
    }
    else if (data.startsWith(AirPodsPackets::ConversationalAwareness::HEADER))
    {
        if (auto result = AirPodsPackets::ConversationalAwareness::parseState(data))
        {
            m_deviceInfo->setConversationalAwareness(result.value());
            LOG_INFO("Conversational awareness: " << m_deviceInfo->conversationalAwareness());
        }
    }
    else if (data.startsWith(AirPodsPackets::HearingAid::HEADER))
    {
        if (auto result = AirPodsPackets::HearingAid::parseState(data))
        {
            m_deviceInfo->setHearingAidEnabled(result.value());
            LOG_INFO("Hearing aid: " << m_deviceInfo->hearingAidEnabled());
        }
    }
    else if (data.size() == 11
             && data.startsWith(AirPodsPackets::NoiseControl::HEADER))
    {
        if (auto value = AirPodsPackets::NoiseControl::parseMode(data))
        {
            m_deviceInfo->setNoiseControlMode(value.value());
            LOG_INFO("Noise control mode: " << static_cast<int>(m_deviceInfo->noiseControlMode()));
        }
    }
    else if (data.size() == 8
             && data.startsWith(AirPodsPackets::Parse::EAR_DETECTION))
    {
        m_deviceInfo->getEarDetection()->parseData(data);
        m_mediaController->handleEarDetection(m_deviceInfo->getEarDetection());
    }
    else if ((data.size() == 22 || data.size() == 12)
             && data.startsWith(AirPodsPackets::Parse::BATTERY_STATUS))
    {
        m_deviceInfo->getBattery()->parsePacket(data);
        m_deviceInfo->updateBatteryStatus();
        m_sleptSinceBattery = false;
        LOG_INFO("Battery status: " << m_deviceInfo->batteryStatus());
    }
    else if (data.size() == 10
             && data.startsWith(AirPodsPackets::ConversationalAwareness::DATA_HEADER))
    {
        LOG_INFO("Received conversational awareness data");
        m_mediaController->handleConversationalAwareness(data);
    }
    else if (data.startsWith(AirPodsPackets::Parse::METADATA))
    {
        parseMetadata(data);
        requestMagicCloudKeys();
        m_mediaController->setConnectedDeviceMacAddress(
            m_deviceInfo->bluetoothAddress().replace(":", "_"));
        if (m_deviceInfo->getEarDetection()->oneOrMorePodsInEar())
        {
            m_mediaController->activateA2dpProfile();
        }
        m_bleManager->stopScan();
        LOG_INFO("[state] CONNECTED " << m_deviceInfo->deviceName()
                 << " addr=" << m_deviceInfo->bluetoothAddress());
        emit connectionChanged();
        emit deviceConnected(m_deviceInfo->deviceName());
        emit showNotificationRequested(
            tr("AirPods Connected"),
            m_deviceInfo->deviceName());
    }
    else if (data.startsWith(AirPodsPackets::OneBudANCMode::HEADER))
    {
        if (auto value = AirPodsPackets::OneBudANCMode::parseState(data))
        {
            m_deviceInfo->setOneBudANCMode(value.value());
            LOG_INFO("One Bud ANC mode: " << m_deviceInfo->oneBudANCMode());
        }
    }
    else
    {
        LOG_DEBUG("Unrecognized packet: " << data.toHex());
    }
}

void LinuxPodsService::parseMetadata(const QByteArray &data)
{
    if (!data.startsWith(AirPodsPackets::Parse::METADATA))
    {
        LOG_ERROR("Invalid metadata packet: incorrect header");
        return;
    }

    int pos = AirPodsPackets::Parse::METADATA.size();
    if (data.size() < pos + 6)
    {
        LOG_ERROR("Metadata packet too short");
        return;
    }
    pos += 6;

    auto extractString = [&data, &pos]() -> QString {
        if (pos >= data.size()) return {};
        int start = pos;
        while (pos < data.size() && data.at(pos) != '\0') ++pos;
        QString str = QString::fromUtf8(data.mid(start, pos - start));
        if (pos < data.size()) ++pos;
        return str;
    };

    m_deviceInfo->setDeviceName(extractString());
    m_deviceInfo->setModelNumber(extractString());
    m_deviceInfo->setManufacturer(extractString());
    m_deviceInfo->setModel(parseModelNumber(m_deviceInfo->modelNumber()));

    LOG_INFO("Parsed metadata: name=" << m_deviceInfo->deviceName()
             << " model=" << m_deviceInfo->modelNumber()
             << " mfr=" << m_deviceInfo->manufacturer());
}

void LinuxPodsService::handleDeviceDisconnected(const QBluetoothAddress &address)
{
    LOG_WARN("[state] DISCONNECTED " << address.toString());
    closeSocket();
    m_retryCount = 0;

    if (m_phoneSocket && m_phoneSocket->isOpen())
    {
        m_phoneSocket->write(AirPodsPackets::Connection::AIRPODS_DISCONNECTED);
    }

    // Levels are sent when they change: the last ones held until now, unless
    // the link broke while the computer was asleep.
    if (!m_deviceInfo->batteryStatus().isEmpty() && !m_sleptSinceBattery)
        m_deviceInfo->getBattery()->confirm();
    m_deviceInfo->resetConnection();
    if (QDateTime::currentMSecsSinceEpoch()
            - m_deviceInfo->getBattery()->updatedMs() > kSilenceMs)
        onAirPodsSilent();
    m_silenceTimer.start();
    m_mediaController->handleDeviceDisconnected();
    saveLastBattery();
    startBleScanIfUseful();
    emit connectionChanged();
    emit deviceDisconnected();
    emit showNotificationRequested(
        tr("AirPods Disconnected"),
        tr("Your AirPods have been disconnected"));
}

// ─── Phone / Cross-device ───────────────────────────────────────────

void LinuxPodsService::connectToPhone()
{
    if (!m_crossDevice.isEnabled) return;
    if (m_phoneSocket && m_phoneSocket->isOpen())
    {
        LOG_INFO("Already connected to phone");
        return;
    }

    QString mac = m_settings->value("crossdevice/phoneMac").toString();
    if (mac.isEmpty())
        mac = normalizeMac(QProcessEnvironment::systemEnvironment().value("PHONE_MAC_ADDRESS"));
    if (mac.isEmpty())
    {
        LOG_DEBUG("Cross-device: no phone MAC configured, not connecting");
        return;
    }

    // relayPacketToPhone() calls us for every AirPods packet while the phone
    // is away; don't cancel and restart the attempt each time.
    if (m_phoneConnectThrottle.isValid() && m_phoneConnectThrottle.elapsed() < 10000)
        return;
    m_phoneConnectThrottle.start();

    // Clean up stale non-open socket
    closePhoneSocket();

    QBluetoothSocket *sock = new QBluetoothSocket(QBluetoothServiceInfo::L2capProtocol);
    m_phoneSocket = sock;
    connect(sock, &QBluetoothSocket::connected, this, [this, sock]() {
        if (sock != m_phoneSocket) return;
        LOG_INFO("Connected to phone");
        if (!m_lastBatteryStatus.isEmpty())
            sock->write(m_lastBatteryStatus);
        if (!m_lastEarDetectionStatus.isEmpty())
            sock->write(m_lastEarDetectionStatus);
    });
    connect(sock, &QBluetoothSocket::readyRead, this, [this, sock]() {
        if (sock == m_phoneSocket)
            handlePhonePacket(sock->readAll());
    });
    connect(sock,
            QOverload<QBluetoothSocket::SocketError>::of(&QBluetoothSocket::errorOccurred),
            this, [this, sock](QBluetoothSocket::SocketError error) {
                LOG_ERROR("Phone socket error: " << error);
                // Only drop the socket that failed, not a newer one - and not
                // from inside its own error signal (see connectToDevice()).
                QMetaObject::invokeMethod(this, [this, sock]() {
                    if (sock == m_phoneSocket)
                        closePhoneSocket();
                }, Qt::QueuedConnection);
            });

    sock->connectToService(
        QBluetoothAddress(mac), QBluetoothUuid("1abbb9a4-10e4-4000-a75c-8953c5471342"));
}

void LinuxPodsService::notifyAndroidDevice()
{
    if (!m_crossDevice.isEnabled) return;
    if (m_phoneSocket && m_phoneSocket->isOpen())
    {
        m_phoneSocket->write(AirPodsPackets::Phone::NOTIFICATION);
    }
    else
    {
        LOG_WARN("Phone socket not open, cannot notify");
    }
}

void LinuxPodsService::relayPacketToPhone(const QByteArray &packet)
{
    if (!m_crossDevice.isEnabled) return;
    if (m_phoneSocket && m_phoneSocket->isOpen())
    {
        m_phoneSocket->write(AirPodsPackets::Phone::NOTIFICATION + packet);
    }
    else
    {
        connectToPhone();
    }
}

void LinuxPodsService::handlePhonePacket(const QByteArray &packet)
{
    if (packet.startsWith(AirPodsPackets::Phone::NOTIFICATION))
    {
        QByteArray airpodsPacket = packet.mid(4);
        if (m_socket && m_socket->isOpen())
            m_socket->write(airpodsPacket);
    }
    else if (packet.startsWith(AirPodsPackets::Phone::CONNECTED))
    {
        m_isConnectedLocally = true;
        m_crossDevice.isAvailable = false;
    }
    else if (packet.startsWith(AirPodsPackets::Phone::DISCONNECTED))
    {
        m_isConnectedLocally = false;
        m_crossDevice.isAvailable = true;
    }
    else if (packet.startsWith(AirPodsPackets::Phone::STATUS_REQUEST))
    {
        QByteArray response = (m_socket && m_socket->isOpen())
            ? AirPodsPackets::Phone::CONNECTED
            : AirPodsPackets::Phone::DISCONNECTED;
        if (m_phoneSocket)
            m_phoneSocket->write(response);
    }
    else if (packet.startsWith(AirPodsPackets::Phone::DISCONNECT_REQUEST))
    {
        if (isConnected())
        {
            // Save the address first: disconnect handling resets device info.
            const QString address = m_deviceInfo->bluetoothAddress();
            handleDeviceDisconnected(QBluetoothAddress(address));
            runBluetoothctl({QStringLiteral("disconnect"), address});
            m_isConnectedLocally = false;
            m_crossDevice.isAvailable = true;
        }
    }
    else
    {
        if (m_socket && m_socket->isOpen())
            m_socket->write(packet);
    }
}

void LinuxPodsService::sendDisconnectRequestToAndroid()
{
    if (!m_crossDevice.isEnabled) return;
    if (m_phoneSocket && m_phoneSocket->isOpen())
    {
        m_phoneSocket->write(AirPodsPackets::Phone::DISCONNECT_REQUEST);
    }
}

// ─── Last known battery ─────────────────────────────────────────────

void LinuxPodsService::logPlaces()
{
    const auto place = [](bool inCase, bool inEar) {
        return inCase ? "in case" : inEar ? "in ear" : "-";
    };
    const QString places = QStringLiteral("left %1, right %2, %3")
        .arg(QLatin1String(place(m_deviceInfo->isLeftPodInCase(), m_deviceInfo->isLeftPodInEar())),
             QLatin1String(place(m_deviceInfo->isRightPodInCase(), m_deviceInfo->isRightPodInEar())),
             QLatin1String(isConnected() ? "connected" : "not connected"));
    if (places == m_loggedPlaces)
        return;
    m_loggedPlaces = places;
    LOG_INFO("Buds: " << places);
}

void LinuxPodsService::onBatteryChanged()
{
    if (m_saveBatteryTimer.isActive())
        return;
    const QVariantMap now = m_deviceInfo->getBattery()->save();
    QVariantMap levels = now, savedLevels = m_savedBattery;
    const qint64 age = levels.take(QStringLiteral("updated")).toLongLong()
                       - savedLevels.take(QStringLiteral("updated")).toLongLong();
    // New levels are worth a write; a newer timestamp only now and then.
    if (levels != savedLevels || age > 10 * 60 * 1000)
        m_saveBatteryTimer.start();
}

void LinuxPodsService::saveLastBattery()
{
    m_saveBatteryTimer.stop();
    const QVariantMap now = m_deviceInfo->getBattery()->save();
    if (now.isEmpty() || now == m_savedBattery)
        return;
    m_savedBattery = now;
    m_settings->beginGroup(QStringLiteral("LastBattery"));
    m_settings->remove(QString());
    for (auto it = now.constBegin(); it != now.constEnd(); ++it)
        m_settings->setValue(it.key(), it.value());
    m_settings->setValue(QStringLiteral("address"), m_batteryAddress);
    m_settings->endGroup();
}

void LinuxPodsService::loadLastBattery()
{
    QVariantMap saved;
    m_settings->beginGroup(QStringLiteral("LastBattery"));
    const QStringList keys = m_settings->childKeys();
    for (const QString &key : keys)
        saved.insert(key, m_settings->value(key));
    m_settings->endGroup();
    m_batteryAddress = saved.take(QStringLiteral("address")).toString();
    m_keysAddress = m_settings->value(QStringLiteral("DeviceInfo/keysAddress")).toString();
    m_deviceInfo->getBattery()->restore(saved);
    m_savedBattery = m_deviceInfo->getBattery()->save();
}

// ─── Settings persistence ───────────────────────────────────────────

bool LinuxPodsService::loadCrossDeviceEnabled()
{
    return m_settings->value("crossdevice/enabled", false).toBool();
}

void LinuxPodsService::saveCrossDeviceEnabled()
{
    m_settings->setValue("crossdevice/enabled", m_crossDevice.isEnabled);
}

int LinuxPodsService::loadEarDetectionSettings()
{
    return m_settings->value("earDetection/setting",
        MediaController::EarDetectionBehavior::PauseWhenOneRemoved).toInt();
}

void LinuxPodsService::saveEarDetectionSettings()
{
    m_settings->setValue("earDetection/setting",
                         m_mediaController->getEarDetectionBehavior());
}

bool LinuxPodsService::loadNotificationsEnabled() const
{
    return m_settings->value("notifications/enabled", true).toBool();
}

void LinuxPodsService::saveNotificationsEnabled(bool enabled)
{
    m_settings->setValue("notifications/enabled", enabled);
}

int LinuxPodsService::loadRetryAttempts() const
{
    return qBound(0, m_settings->value("bluetooth/retryAttempts", 3).toInt(), 10);
}

void LinuxPodsService::saveRetryAttempts(int attempts)
{
    m_settings->setValue("bluetooth/retryAttempts", attempts);
}

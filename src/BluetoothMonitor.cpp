// SPDX-License-Identifier: GPL-3.0-or-later

#include "BluetoothMonitor.h"
#include "logger.h"

#include <QDebug>
#include <QDBusObjectPath>
#include <QDBusMetaType>
#include <QRegularExpression>

BluetoothMonitor::BluetoothMonitor(QObject *parent)
    : QObject(parent), m_dbus(QDBusConnection::systemBus())
{
    // Register meta-types for D-Bus interaction
    qDBusRegisterMetaType<QDBusObjectPath>();
    qDBusRegisterMetaType<ManagedObjectList>();

    if (!m_dbus.isConnected())
    {
        LOG_WARN("Failed to connect to system D-Bus");
        return;
    }

    registerDBusService();
    // Already-connected devices are reported by checkAlreadyConnectedDevices(),
    // which the service calls once its slots are connected.
}

BluetoothMonitor::~BluetoothMonitor()
{
    m_dbus.disconnectFromBus(m_dbus.name());
}

void BluetoothMonitor::registerDBusService()
{
    // Only PropertiesChanged from BlueZ for org.bluez.Device1 (arg0). Without
    // the sender/arg0 filter we would receive every property change on the
    // system bus (NetworkManager, UPower, ...) and accept spoofed signals.
    if (!m_dbus.connect(QStringLiteral("org.bluez"), QString(),
                        QStringLiteral("org.freedesktop.DBus.Properties"),
                        QStringLiteral("PropertiesChanged"),
                        QStringList{QStringLiteral("org.bluez.Device1")}, QString(),
                        this, SLOT(onPropertiesChanged(QString, QVariantMap, QStringList))))
    {
        LOG_WARN("Failed to connect to D-Bus PropertiesChanged signal");
    }

    // Adapter coming (back): Bluetooth switched on, rfkill unblocked, dongle
    // plugged in. Used to resume BLE scanning without polling.
    m_dbus.connect(QStringLiteral("org.bluez"), QString(),
                   QStringLiteral("org.freedesktop.DBus.Properties"),
                   QStringLiteral("PropertiesChanged"),
                   QStringList{QStringLiteral("org.bluez.Adapter1")}, QString(),
                   this, SLOT(onAdapterPropertiesChanged(QString, QVariantMap, QStringList)));
    m_dbus.connect(QStringLiteral("org.bluez"), QStringLiteral("/"),
                   QStringLiteral("org.freedesktop.DBus.ObjectManager"),
                   QStringLiteral("InterfacesAdded"),
                   this, SLOT(onInterfacesAdded(QDBusMessage)));
}

QVariantMap BluetoothMonitor::deviceProperties(const QString &devicePath)
{
    return deviceOrAdapterProperties(devicePath, QStringLiteral("org.bluez.Device1"));
}

QVariantMap BluetoothMonitor::deviceOrAdapterProperties(const QString &devicePath,
                                                        const QString &interface)
{
    // One round trip instead of separate Get calls for UUIDs/Address/Name.
    QDBusMessage call = QDBusMessage::createMethodCall(
        QStringLiteral("org.bluez"), devicePath,
        QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("GetAll"));
    call << interface;
    QDBusReply<QVariantMap> reply = m_dbus.call(call, QDBus::Block, 3000);
    if (!reply.isValid())
    {
        LOG_DEBUG("GetAll failed for " << devicePath << ": " << reply.error().message());
        return {};
    }
    return reply.value();
}

bool BluetoothMonitor::isAirPods(const QVariantMap &props)
{
    return props.value(QStringLiteral("UUIDs")).toStringList()
        .contains(QStringLiteral("74ec2172-0bad-4d01-8f77-997b2be0722a"));
}

bool BluetoothMonitor::managedObjects(ManagedObjectList &objects)
{
    QDBusMessage call = QDBusMessage::createMethodCall(
        QStringLiteral("org.bluez"), QStringLiteral("/"),
        QStringLiteral("org.freedesktop.DBus.ObjectManager"),
        QStringLiteral("GetManagedObjects"));
    const QDBusMessage reply = m_dbus.call(call, QDBus::Block, 3000);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
    {
        LOG_DEBUG("Failed to get BlueZ managed objects: " << reply.errorMessage());
        return false;
    }
    reply.arguments().constFirst().value<QDBusArgument>() >> objects;
    return true;
}

bool BluetoothMonitor::checkAlreadyConnectedDevices()
{
    ManagedObjectList objects;
    if (!managedObjects(objects))
        return false;

    bool deviceFound = false;
    for (auto it = objects.constBegin(); it != objects.constEnd(); ++it)
    {
        const QVariantMap deviceProps = it.value().value(QStringLiteral("org.bluez.Device1"));
        if (deviceProps.isEmpty() || !isAirPods(deviceProps))
            continue;

        // Only once BlueZ has resolved the services: connecting the AAP
        // channel earlier fails with "Cannot connect to remote profile".
        // If services are not resolved yet, the ServicesResolved=true
        // PropertiesChanged signal will report the device later.
        if (!deviceProps.value("Connected").toBool()
            || !deviceProps.value("ServicesResolved", true).toBool())
            continue;

        const QString macAddress = deviceProps.value("Address").toString();
        if (macAddress.isEmpty())
            continue;
        const QString deviceName = deviceProps.value("Name", QStringLiteral("AirPods")).toString();
        LOG_DEBUG("Found already connected AirPods: " << macAddress << " Name: " << deviceName);
        emit deviceConnected(macAddress, deviceName);
        deviceFound = true;
    }
    return deviceFound;
}

bool BluetoothMonitor::isDeviceConnected(const QString &macAddress)
{
    ManagedObjectList objects;
    if (!managedObjects(objects))
        return false;
    for (auto it = objects.constBegin(); it != objects.constEnd(); ++it)
    {
        const QVariantMap deviceProps = it.value().value(QStringLiteral("org.bluez.Device1"));
        if (deviceProps.value("Address").toString().compare(macAddress, Qt::CaseInsensitive) == 0)
            return deviceProps.value("Connected").toBool();
    }
    return false;
}

void BluetoothMonitor::onAdapterPropertiesChanged(const QString &interface,
                                                  const QVariantMap &changedProps,
                                                  const QStringList &invalidatedProps)
{
    Q_UNUSED(invalidatedProps);
    if (interface == QLatin1String("org.bluez.Adapter1")
        && changedProps.value(QStringLiteral("Powered")).toBool())
    {
        LOG_DEBUG("Bluetooth adapter powered on");
        emit adapterAvailable();
    }
}

void BluetoothMonitor::onInterfacesAdded(const QDBusMessage &message)
{
    // Fires for every discovered device too; only adapters (/org/bluez/hciN)
    // matter here. An adapter that shows up already powered sends no
    // Powered=true change afterwards.
    if (message.arguments().isEmpty())
        return;
    const QString path = message.arguments().constFirst().value<QDBusObjectPath>().path();
    static const QRegularExpression adapterPath(QStringLiteral("^/org/bluez/hci[0-9]+$"));
    if (!adapterPath.match(path).hasMatch())
        return;
    const QVariantMap props = deviceOrAdapterProperties(path, QStringLiteral("org.bluez.Adapter1"));
    if (props.value(QStringLiteral("Powered")).toBool())
    {
        LOG_DEBUG("Bluetooth adapter appeared: " << path);
        emit adapterAvailable();
    }
}

void BluetoothMonitor::onPropertiesChanged(const QString &interface, const QVariantMap &changedProps, const QStringList &invalidatedProps)
{
    Q_UNUSED(invalidatedProps);

    if (interface != "org.bluez.Device1")
    {
        return;
    }

    const bool hasConnected = changedProps.contains("Connected");
    const bool hasResolved = changedProps.contains("ServicesResolved");
    if (!hasConnected && !hasResolved)
    {
        return; // RSSI / ManufacturerData updates during scans etc.
    }

    const QString path = QDBusContext::message().path();
    const QVariantMap props = deviceProperties(path);
    if (props.isEmpty() || !isAirPods(props))
    {
        return;
    }

    const QString macAddress = props.value("Address").toString();
    const QString deviceName = props.value("Name", QStringLiteral("Unknown")).toString();
    if (macAddress.isEmpty())
    {
        return;
    }

    const bool connected = hasConnected ? changedProps.value("Connected").toBool()
                                        : props.value("Connected").toBool();
    // BlueZ < 5.43 has no ServicesResolved property: treat as resolved.
    const bool resolved = hasResolved ? changedProps.value("ServicesResolved").toBool()
                                      : props.value("ServicesResolved", true).toBool();

    if (hasConnected && !connected)
    {
        emit deviceDisconnected(macAddress, deviceName);
        LOG_DEBUG("AirPods device disconnected:" << macAddress << " Name:" << deviceName);
    }
    else if (connected && resolved)
    {
        // Reported once services are resolved (ServicesResolved=true), or on
        // Connected=true if BlueZ already had them resolved.
        emit deviceConnected(macAddress, deviceName);
        LOG_DEBUG("AirPods device connected:" << macAddress << " Name:" << deviceName);
    }
}

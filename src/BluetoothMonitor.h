// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef BLUETOOTHMONITOR_H
#define BLUETOOTHMONITOR_H

#include <QObject>
#include <QtDBus/QtDBus>

// Forward declarations for D-Bus types
typedef QMap<QDBusObjectPath, QMap<QString, QVariantMap>> ManagedObjectList;
Q_DECLARE_METATYPE(ManagedObjectList)

class BluetoothMonitor : public QObject, protected QDBusContext
{
    Q_OBJECT
public:
    explicit BluetoothMonitor(QObject *parent = nullptr);
    ~BluetoothMonitor();

    bool checkAlreadyConnectedDevices();
    // Asks BlueZ directly whether the device (any type) is connected.
    bool isDeviceConnected(const QString &macAddress);

signals:
    void deviceConnected(const QString &macAddress, const QString &deviceName);
    void deviceDisconnected(const QString &macAddress, const QString &deviceName);
    // A powered Bluetooth adapter became available.
    void adapterAvailable();

private slots:
    void onPropertiesChanged(const QString &interface, const QVariantMap &changedProps, const QStringList &invalidatedProps);
    void onAdapterPropertiesChanged(const QString &interface, const QVariantMap &changedProps, const QStringList &invalidatedProps);
    void onInterfacesAdded(const QDBusMessage &message);

private:
    QDBusConnection m_dbus;
    void registerDBusService();
    bool managedObjects(ManagedObjectList &objects);
    QVariantMap deviceProperties(const QString &devicePath);
    QVariantMap deviceOrAdapterProperties(const QString &devicePath, const QString &interface);
    static bool isAirPods(const QVariantMap &props);
};

#endif // BLUETOOTHMONITOR_H
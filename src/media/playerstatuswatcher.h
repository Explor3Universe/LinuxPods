// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QDBusInterface>
#include <QDBusServiceWatcher>

class PlayerStatusWatcher : public QObject {
    Q_OBJECT
public:
    explicit PlayerStatusWatcher(const QString &playerService, QObject *parent = nullptr);
    static QString getCurrentPlaybackStatus(const QString &playerService);

    // Small, timeout-bounded MPRIS helpers (no QDBusInterface introspection,
    // so one hung player can't stall the daemon for the default 25 s).
    static QStringList mprisPlayers();
    static QString playbackStatus(const QString &service);
    static bool callPlayer(const QString &service, const QString &method);

signals:
    void playbackStatusChanged(const QString &status);

private slots:
    void onPropertiesChanged(const QString &interface, const QVariantMap &changed, const QStringList &);
    void onServiceOwnerChanged(const QString &name, const QString &oldOwner, const QString &newOwner);

private:
    void updateStatus();
    QString m_playerService;
    QDBusInterface *m_iface;
    QDBusServiceWatcher *m_serviceWatcher;
};
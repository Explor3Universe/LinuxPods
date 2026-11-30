// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef PULSEAUDIOCONTROLLER_H
#define PULSEAUDIOCONTROLLER_H

#include <QString>
#include <QStringList>
#include <QObject>
#include <atomic>
#include <pulse/pulseaudio.h>

// Thin synchronous wrapper around libpulse (works with pipewire-pulse).
//
// Every query waits for its pa_operation to finish. Completion is detected
// through the operation's state callback, so a query that fails (unknown
// card/sink name, server gone) returns instead of blocking forever.
// If the server connection drops (e.g. `systemctl --user restart pipewire`),
// the controller reconnects automatically.
class PulseAudioController : public QObject
{
    Q_OBJECT

public:
    struct CardProfiles
    {
        bool found = false;
        QString active;
        QStringList available; // profiles that are not marked unavailable
    };

    explicit PulseAudioController(QObject *parent = nullptr);
    ~PulseAudioController();

    bool initialize();
    bool isReady() const { return m_initialized; }

    QString getDefaultSink();
    bool getSinkVolume(const QString &sinkName, pa_cvolume *volume);
    bool setSinkVolume(const QString &sinkName, const pa_cvolume &volume);
    bool setCardProfile(const QString &cardName, const QString &profileName);
    QString getCardNameForDevice(const QString &macAddress);
    CardProfiles getCardProfiles(const QString &cardName);

private:
    bool connectContext();
    void scheduleReconnect();
    void releaseContext();
    bool waitForOperation(pa_operation *op);

    static void contextStateCallback(pa_context *c, void *userdata);

    pa_threaded_mainloop *m_mainloop = nullptr;
    pa_context *m_context = nullptr;
    std::atomic<bool> m_initialized{false};
    bool m_shuttingDown = false;
    bool m_reconnectPending = false;
    int m_reconnectDelayMs = 0;
};

#endif // PULSEAUDIOCONTROLLER_H

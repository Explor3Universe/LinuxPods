// SPDX-License-Identifier: GPL-3.0-or-later

#include "pulseaudiocontroller.h"
#include "logger.h"
#include <QTimer>

PulseAudioController::PulseAudioController(QObject *parent)
    : QObject(parent)
{
}

PulseAudioController::~PulseAudioController()
{
    m_shuttingDown = true;
    m_initialized = false;
    if (m_mainloop)
    {
        pa_threaded_mainloop_lock(m_mainloop);
        releaseContext();
        pa_threaded_mainloop_unlock(m_mainloop);
        pa_threaded_mainloop_stop(m_mainloop);
        pa_threaded_mainloop_free(m_mainloop);
        m_mainloop = nullptr;
    }
}

bool PulseAudioController::initialize()
{
    m_mainloop = pa_threaded_mainloop_new();
    if (!m_mainloop)
    {
        LOG_ERROR("Failed to create PulseAudio mainloop");
        return false;
    }
    if (pa_threaded_mainloop_start(m_mainloop) < 0)
    {
        LOG_ERROR("Failed to start PulseAudio mainloop");
        pa_threaded_mainloop_free(m_mainloop);
        m_mainloop = nullptr;
        return false;
    }

    if (!connectContext())
    {
        // The sound server may simply not be up yet (early login).
        scheduleReconnect();
        return false;
    }
    LOG_INFO("PulseAudio controller initialized");
    return true;
}

// Must be called with the mainloop lock held.
void PulseAudioController::releaseContext()
{
    if (!m_context)
        return;
    pa_context_set_state_callback(m_context, nullptr, nullptr);
    pa_context_disconnect(m_context);
    pa_context_unref(m_context);
    m_context = nullptr;
}

bool PulseAudioController::connectContext()
{
    pa_threaded_mainloop_lock(m_mainloop);
    releaseContext();

    m_context = pa_context_new(pa_threaded_mainloop_get_api(m_mainloop), "LinuxPods");
    if (!m_context)
    {
        LOG_ERROR("Failed to create PulseAudio context");
        pa_threaded_mainloop_unlock(m_mainloop);
        return false;
    }
    pa_context_set_state_callback(m_context, contextStateCallback, this);

    if (pa_context_connect(m_context, nullptr, PA_CONTEXT_NOFLAGS, nullptr) < 0)
    {
        LOG_DEBUG("Failed to connect to PulseAudio: " << pa_strerror(pa_context_errno(m_context)));
        releaseContext();
        pa_threaded_mainloop_unlock(m_mainloop);
        return false;
    }

    for (;;)
    {
        const pa_context_state_t state = pa_context_get_state(m_context);
        if (state == PA_CONTEXT_READY)
            break;
        if (!PA_CONTEXT_IS_GOOD(state))
        {
            LOG_DEBUG("PulseAudio context failed: " << pa_strerror(pa_context_errno(m_context)));
            releaseContext();
            pa_threaded_mainloop_unlock(m_mainloop);
            return false;
        }
        pa_threaded_mainloop_wait(m_mainloop);
    }

    m_initialized = true;
    m_reconnectDelayMs = 0;
    pa_threaded_mainloop_unlock(m_mainloop);
    return true;
}

void PulseAudioController::scheduleReconnect()
{
    if (m_shuttingDown || m_reconnectPending || !m_mainloop)
        return;
    m_reconnectPending = true;
    const bool quiet = m_reconnectDelayMs >= 60000;
    m_reconnectDelayMs = m_reconnectDelayMs == 0 ? 2000 : qMin(m_reconnectDelayMs * 2, 60000);
    if (quiet)
        LOG_DEBUG("PulseAudio/PipeWire not reachable, reconnecting in "
                  << m_reconnectDelayMs / 1000 << " s");
    else
        LOG_WARN("PulseAudio/PipeWire not reachable, reconnecting in "
                 << m_reconnectDelayMs / 1000 << " s");
    QTimer::singleShot(m_reconnectDelayMs, this, [this]() {
        m_reconnectPending = false;
        if (connectContext())
            LOG_INFO("PulseAudio connection (re)established");
        else
            scheduleReconnect();
    });
}

// Runs on the PulseAudio mainloop thread.
void PulseAudioController::contextStateCallback(pa_context *c, void *userdata)
{
    auto *self = static_cast<PulseAudioController *>(userdata);
    const pa_context_state_t state = pa_context_get_state(c);
    if (!PA_CONTEXT_IS_GOOD(state) && self->m_initialized.exchange(false))
    {
        // Lost a working connection: reconnect from the Qt thread.
        QMetaObject::invokeMethod(self, [self]() { self->scheduleReconnect(); },
                                  Qt::QueuedConnection);
    }
    pa_threaded_mainloop_signal(self->m_mainloop, 0);
}

// Must be called with the mainloop lock held. Takes ownership of `op`.
bool PulseAudioController::waitForOperation(pa_operation *op)
{
    if (!op)
        return false;

    // Wake up on any state change (done, cancelled because the context
    // died, ...). Relying on the info callbacks alone hangs forever when a
    // lookup fails, because they are then called with eol < 0 only.
    pa_operation_set_state_callback(
        op,
        [](pa_operation *, void *userdata) {
            pa_threaded_mainloop_signal(static_cast<pa_threaded_mainloop *>(userdata), 0);
        },
        m_mainloop);

    while (pa_operation_get_state(op) == PA_OPERATION_RUNNING)
        pa_threaded_mainloop_wait(m_mainloop);

    const bool done = pa_operation_get_state(op) == PA_OPERATION_DONE;
    pa_operation_set_state_callback(op, nullptr, nullptr);
    pa_operation_unref(op);
    return done;
}

QString PulseAudioController::getDefaultSink()
{
    if (!m_initialized) return QString();

    struct Data { QString sinkName; } data;
    auto callback = [](pa_context *, const pa_server_info *info, void *userdata) {
        auto *d = static_cast<Data *>(userdata);
        if (info && info->default_sink_name)
            d->sinkName = QString::fromUtf8(info->default_sink_name);
    };

    pa_threaded_mainloop_lock(m_mainloop);
    if (m_context)
        waitForOperation(pa_context_get_server_info(m_context, callback, &data));
    pa_threaded_mainloop_unlock(m_mainloop);
    return data.sinkName;
}

bool PulseAudioController::getSinkVolume(const QString &sinkName, pa_cvolume *volume)
{
    if (!m_initialized || sinkName.isEmpty() || !volume) return false;

    struct Data { bool found = false; pa_cvolume volume; } data;
    auto callback = [](pa_context *, const pa_sink_info *info, int eol, void *userdata) {
        auto *d = static_cast<Data *>(userdata);
        if (eol == 0 && info)
        {
            d->found = true;
            d->volume = info->volume;
        }
    };

    const QByteArray name = sinkName.toUtf8();
    pa_threaded_mainloop_lock(m_mainloop);
    if (m_context)
        waitForOperation(pa_context_get_sink_info_by_name(m_context, name.constData(), callback, &data));
    pa_threaded_mainloop_unlock(m_mainloop);

    if (data.found)
        *volume = data.volume;
    return data.found;
}

bool PulseAudioController::setSinkVolume(const QString &sinkName, const pa_cvolume &volume)
{
    if (!m_initialized || sinkName.isEmpty() || !pa_cvolume_valid(&volume)) return false;

    struct Data { int success = 0; } data;
    auto callback = [](pa_context *, int success, void *userdata) {
        static_cast<Data *>(userdata)->success = success;
    };

    const QByteArray name = sinkName.toUtf8();
    pa_threaded_mainloop_lock(m_mainloop);
    bool done = false;
    if (m_context)
        done = waitForOperation(pa_context_set_sink_volume_by_name(
            m_context, name.constData(), &volume, callback, &data));
    pa_threaded_mainloop_unlock(m_mainloop);
    return done && data.success;
}

bool PulseAudioController::setCardProfile(const QString &cardName, const QString &profileName)
{
    if (!m_initialized || cardName.isEmpty()) return false;

    struct Data { int success = 0; } data;
    auto callback = [](pa_context *, int success, void *userdata) {
        static_cast<Data *>(userdata)->success = success;
    };

    const QByteArray card = cardName.toUtf8();
    const QByteArray profile = profileName.toUtf8();
    pa_threaded_mainloop_lock(m_mainloop);
    bool done = false;
    if (m_context)
        done = waitForOperation(pa_context_set_card_profile_by_name(
            m_context, card.constData(), profile.constData(), callback, &data));
    pa_threaded_mainloop_unlock(m_mainloop);
    return done && data.success;
}

QString PulseAudioController::getCardNameForDevice(const QString &macAddress)
{
    if (!m_initialized || macAddress.isEmpty()) return QString();

    struct Data { QString cardName; QString targetMac; } data;
    data.targetMac = macAddress;
    auto callback = [](pa_context *, const pa_card_info *info, int eol, void *userdata) {
        auto *d = static_cast<Data *>(userdata);
        if (eol != 0 || !info || !d->cardName.isEmpty())
            return;
        const QString name = QString::fromUtf8(info->name);
        if (name.startsWith("bluez") && name.contains(d->targetMac))
            d->cardName = name;
    };

    pa_threaded_mainloop_lock(m_mainloop);
    if (m_context)
        waitForOperation(pa_context_get_card_info_list(m_context, callback, &data));
    pa_threaded_mainloop_unlock(m_mainloop);
    return data.cardName;
}

PulseAudioController::CardProfiles PulseAudioController::getCardProfiles(const QString &cardName)
{
    CardProfiles result;
    if (!m_initialized || cardName.isEmpty()) return result;

    auto callback = [](pa_context *, const pa_card_info *info, int eol, void *userdata) {
        auto *r = static_cast<CardProfiles *>(userdata);
        if (eol != 0 || !info)
            return;
        r->found = true;
        if (info->active_profile2)
            r->active = QString::fromUtf8(info->active_profile2->name);
        else if (info->active_profile)
            r->active = QString::fromUtf8(info->active_profile->name);
        for (uint32_t i = 0; i < info->n_profiles; ++i)
        {
            if (info->profiles2)
            {
                const pa_card_profile_info2 *p = info->profiles2[i];
                if (p && p->available != 0)
                    r->available << QString::fromUtf8(p->name);
            }
            else if (info->profiles)
            {
                r->available << QString::fromUtf8(info->profiles[i].name);
            }
        }
    };

    const QByteArray card = cardName.toUtf8();
    pa_threaded_mainloop_lock(m_mainloop);
    if (m_context)
        waitForOperation(pa_context_get_card_info_by_name(m_context, card.constData(), callback, &result));
    pa_threaded_mainloop_unlock(m_mainloop);
    return result;
}

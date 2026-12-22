// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QByteArray>
#include <QPair>
#include "logger.h"

class EarDetection : public QObject
{
    Q_OBJECT

public:
    enum class EarDetectionStatus
    {
        InEar,
        NotInEar,
        InCase,
        Disconnected,
    };
    Q_ENUM(EarDetectionStatus)

    explicit EarDetection(QObject *parent = nullptr) : QObject(parent)
    {
        reset();
    }

    void reset()
    {
        primaryStatus = EarDetectionStatus::Disconnected;
        secondaryStatus = EarDetectionStatus::Disconnected;
        emit statusChanged();
    }

    bool parseData(const QByteArray &data)
    {
        // Status bytes live at offsets 6 and 7.
        if (data.size() < 8)
        {
            return false;
        }

        auto [newprimaryStatus, newsecondaryStatus] = parseStatusBytes(data);

        primaryStatus = newprimaryStatus;
        secondaryStatus = newsecondaryStatus;
        LOG_DEBUG("Parsed Ear Detection Status: Primary - " << primaryStatus
                  << ", Secondary - " << secondaryStatus);
        emit statusChanged();

        return true;
    }
    void overrideEarDetectionStatus(EarDetectionStatus primary, EarDetectionStatus secondary)
    {
        primaryStatus = primary;
        secondaryStatus = secondary;
        emit statusChanged();
    }

    // Nobody tells any more whether a bud is worn, but one that was put into
    // the case is still there: that is why the connection ended. Closing the
    // lid can be quicker than the last ear detection packet; then only the
    // case showing up in the battery status gives it away.
    void connectionLost(bool caseReported)
    {
        const bool putAway = caseReported && !oneOrMorePodsInEar() && !oneOrMorePodsInCase();
        for (EarDetectionStatus *status : {&primaryStatus, &secondaryStatus})
        {
            if (putAway && *status == EarDetectionStatus::NotInEar)
                *status = EarDetectionStatus::InCase;
            else if (*status != EarDetectionStatus::InCase)
                *status = EarDetectionStatus::Disconnected;
        }
        emit statusChanged();
    }

    bool isPrimaryInEar() const { return primaryStatus == EarDetectionStatus::InEar; }
    bool isSecondaryInEar() const { return secondaryStatus == EarDetectionStatus::InEar; }
    bool isPrimaryInCase() const { return primaryStatus == EarDetectionStatus::InCase; }
    bool isSecondaryInCase() const { return secondaryStatus == EarDetectionStatus::InCase; }
    bool oneOrMorePodsInCase() const { return primaryStatus == EarDetectionStatus::InCase || secondaryStatus == EarDetectionStatus::InCase; }
    bool oneOrMorePodsInEar() const { return isPrimaryInEar() || isSecondaryInEar(); }

    EarDetectionStatus getprimaryStatus() const { return primaryStatus; }
    EarDetectionStatus getsecondaryStatus() const { return secondaryStatus; }

signals:
    void statusChanged();

private:
    QPair<EarDetectionStatus, EarDetectionStatus> parseStatusBytes(const QByteArray &data) const
    {
        quint8 primaryByte = static_cast<quint8>(data[6]);
        quint8 secondaryByte = static_cast<quint8>(data[7]);

        auto primaryStatus = parseStatusByte(primaryByte);
        auto secondaryStatus = parseStatusByte(secondaryByte);

        return qMakePair(primaryStatus, secondaryStatus);
    }

    EarDetectionStatus parseStatusByte(quint8 byte) const
    {
        if (byte == 0x00)
            return EarDetectionStatus::InEar;
        if (byte == 0x01)
            return EarDetectionStatus::NotInEar;
        if (byte == 0x02)
            return EarDetectionStatus::InCase;
        return EarDetectionStatus::Disconnected;
    }

    EarDetectionStatus primaryStatus = EarDetectionStatus::Disconnected;
    EarDetectionStatus secondaryStatus = EarDetectionStatus::Disconnected;
};
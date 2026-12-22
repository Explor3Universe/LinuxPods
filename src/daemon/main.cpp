// SPDX-License-Identifier: GPL-3.0-or-later

#include <QCoreApplication>
#include <QLocalServer>
#include <QLocalSocket>
#include <QTranslator>
#include <QStandardPaths>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <unistd.h>

#include "logger.h"
#include "service/linuxpodsservice.h"
#include "dbus/linuxpodsdbusadaptor.h"

Q_LOGGING_CATEGORY(linuxpods, "linuxpods")

namespace {

QJsonObject batteryJson(quint8 level, bool charging, bool available)
{
    return QJsonObject{
        {QStringLiteral("level"), available ? int(level) : -1},
        {QStringLiteral("charging"), available && charging},
        {QStringLiteral("available"), available},
    };
}

// Snapshot for `linuxpods status`.
QByteArray statusJson(LinuxPodsService &service)
{
    DeviceInfo *info = service.deviceInfo();
    Battery *bat = info->getBattery();
    static const char *modes[] = {"off", "anc", "transparency", "adaptive"};
    const int mode = static_cast<int>(info->noiseControlMode());
    QJsonObject o{
        {QStringLiteral("connected"), service.isConnected()},
        {QStringLiteral("name"), info->deviceName()},
        {QStringLiteral("address"), info->bluetoothAddress()},
        {QStringLiteral("left"), batteryJson(bat->getLeftPodLevel(), bat->isLeftPodCharging(), bat->isLeftPodAvailable())},
        {QStringLiteral("right"), batteryJson(bat->getRightPodLevel(), bat->isRightPodCharging(), bat->isRightPodAvailable())},
        {QStringLiteral("case"), batteryJson(bat->getCaseLevel(), bat->isCaseCharging(), bat->isCaseAvailable())},
        {QStringLiteral("headset"), batteryJson(bat->getHeadsetLevel(), bat->isHeadsetCharging(), bat->isHeadsetAvailable())},
        {QStringLiteral("batteryUpdated"), bat->updatedMs() / 1000},
        {QStringLiteral("leftInEar"), info->isLeftPodInEar()},
        {QStringLiteral("rightInEar"), info->isRightPodInEar()},
        {QStringLiteral("leftInCase"), info->isLeftPodInCase()},
        {QStringLiteral("rightInCase"), info->isRightPodInCase()},
        {QStringLiteral("noiseControl"), QString::fromLatin1(mode >= 0 && mode <= 3 ? modes[mode] : "unknown")},
        {QStringLiteral("conversationalAwareness"), info->conversationalAwareness()},
    };
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

} // namespace

// Headless daemon entry point for LinuxPods.
//
// Runs without any GUI (QCoreApplication).
// Provides:
//   - AirPods protocol, BLE scanning, media integration
//   - D-Bus service at io.github.Explor3Universe.LinuxPods
//   - QLocalServer for CLI commands (linuxpods-ctl)
//
// On Plasma, the plasmoid talks to this daemon over D-Bus.

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("linuxpods-daemon"));
    app.setOrganizationName(QStringLiteral("AirPodsTrayApp"));

    // Load translations
    QTranslator *translator = new QTranslator(&app);
    QString locale = QLocale::system().name();
    QStringList translationPaths = {
        QCoreApplication::applicationDirPath() + "/translations",
        QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
            + "/linuxpods/translations",
        "/usr/share/linuxpods/translations",
        "/usr/local/share/linuxpods/translations"
    };
    for (const QString &path : translationPaths)
    {
        if (translator->load("linuxpods_" + locale, path))
        {
            app.installTranslator(translator);
            break;
        }
    }

    // ── Parse arguments ─────────────────────────────────────────────
    bool debugMode = false;
    for (int i = 1; i < argc; ++i)
    {
        if (QString(argv[i]) == "--debug") debugMode = true;
    }

    // ── Socket path in XDG_RUNTIME_DIR (user-private, no root conflicts) ──
    QString runtimeDir = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (runtimeDir.isEmpty())
        runtimeDir = QString("/run/user/%1").arg(getuid());
    QString socketPath = runtimeDir + "/linuxpods-daemon";

    // ── Single-instance check ───────────────────────────────────────
    // Probe the running instance first; only a socket nobody answers on is
    // stale (left behind by a crash) and may be removed.
    {
        QLocalSocket socketCheck;
        socketCheck.connectToServer(socketPath);
        if (socketCheck.waitForConnected(300))
        {
            LOG_INFO("Another instance already running, exiting.");
            return 0;
        }
    }
    QFile::remove(socketPath);

    // ── Create service ──────────────────────────────────────────────
    LinuxPodsService service(debugMode);

    // ── Register D-Bus ──────────────────────────────────────────────
    // The bus name is the authoritative single-instance lock (covers two
    // daemons starting at the same moment). Without a session bus we keep
    // running for the CLI.
    if (LinuxPodsDBusAdaptor::registerService(&service)
        == LinuxPodsDBusAdaptor::Registration::NameTaken)
    {
        LOG_INFO("Another instance owns the D-Bus name, exiting.");
        return 0;
    }

    // ── Initialize (connect to already-paired devices) ──────────────
    service.initialize();

    // ── Local server for CLI commands ────────────────────────────────
    QLocalServer server;
    server.setSocketOptions(QLocalServer::UserAccessOption);
    if (!server.listen(socketPath))
    {
        LOG_ERROR("Unable to start CLI listening server: " << server.errorString());
    }
    else
    {
        LOG_INFO("CLI server listening on " << socketPath);
    }

    QObject::connect(&server, &QLocalServer::newConnection, [&]() {
        QLocalSocket *sock = server.nextPendingConnection();
        QObject::connect(sock, &QLocalSocket::readyRead, [sock, &service]() {
            const QString msg = QString::fromUtf8(sock->readAll()).trimmed();
            // Reply protocol: one line, "ok", "ok <json>" or "error: <reason>".
            QByteArray reply;
            static const QStringList needDevice = {
                "noise:off", "noise:anc", "noise:transparency", "noise:adaptive",
                "ca:on", "ca:off"};
            if (msg == "status")
                reply = "ok " + statusJson(service);
            else if (needDevice.contains(msg) && !service.isConnected())
                reply = "error: AirPods are not connected";
            else if (msg == "noise:off")
                service.setNoiseControlModeInt(0);
            else if (msg == "noise:anc")
                service.setNoiseControlModeInt(1);
            else if (msg == "noise:transparency")
                service.setNoiseControlModeInt(2);
            else if (msg == "noise:adaptive")
                service.setNoiseControlModeInt(3);
            else if (msg == "ca:on")
                service.setConversationalAwareness(true);
            else if (msg == "ca:off")
                service.setConversationalAwareness(false);
            else
            {
                LOG_ERROR("Unknown CLI message: " << msg);
                reply = "error: unknown command";
            }
            if (reply.isEmpty())
                reply = "ok";
            sock->write(reply + '\n');
            sock->flush();
            sock->disconnectFromServer();
        });
        QObject::connect(sock, &QLocalSocket::disconnected, sock, &QLocalSocket::deleteLater);
    });

    QObject::connect(&app, &QCoreApplication::aboutToQuit, [&]() {
        if (server.isListening()) server.close();
        QFile::remove(socketPath);
    });

    LOG_INFO("linuxpods-daemon running. D-Bus: io.github.Explor3Universe.LinuxPods");
    return app.exec();
}

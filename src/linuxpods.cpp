// SPDX-License-Identifier: GPL-3.0-or-later

#include <QCoreApplication>
#include <QDateTime>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QStandardPaths>
#include <QStringList>
#include <QTextStream>
#include <QThread>
#include <unistd.h>

namespace {

const QStringList kCommands = {
    QStringLiteral("status"),
    QStringLiteral("noise:off"), QStringLiteral("noise:anc"),
    QStringLiteral("noise:transparency"), QStringLiteral("noise:adaptive"),
    QStringLiteral("ca:on"), QStringLiteral("ca:off"),
};

void printUsage(QTextStream &out)
{
    out << "Usage: linuxpods <command>\n"
        << "Commands:\n"
        << "  status [--json]     Show connection, battery and noise control state\n"
        << "  noise:off           Disable noise control\n"
        << "  noise:anc           Enable Active Noise Cancellation\n"
        << "  noise:transparency  Enable Transparency mode\n"
        << "  noise:adaptive      Enable Adaptive mode\n"
        << "  ca:on               Enable Conversational Awareness\n"
        << "  ca:off              Disable Conversational Awareness\n";
}

bool connectToDaemon(QLocalSocket &socket, const QString &path)
{
    socket.connectToServer(path);
    if (socket.waitForConnected(500))
        return true;

    // Not running: let D-Bus activation start it (the daemon ships a D-Bus
    // service file), then wait for its command socket to appear.
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return false;
    bus.interface()->startService(QStringLiteral("io.github.Explor3Universe.LinuxPods"));

    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 5000)
    {
        socket.abort();
        socket.connectToServer(path);
        if (socket.waitForConnected(250))
            return true;
        QThread::msleep(200);
    }
    return false;
}

QString batteryText(const QJsonObject &b)
{
    if (!b.value(QStringLiteral("available")).toBool())
        return QStringLiteral("-");
    QString s = QString::number(b.value(QStringLiteral("level")).toInt()) + QLatin1Char('%');
    if (b.value(QStringLiteral("charging")).toBool())
        s += QStringLiteral(" (charging)");
    return s;
}

QString ageText(qint64 updated)
{
    const qint64 seconds = QDateTime::currentSecsSinceEpoch() - updated;
    if (seconds < -60)
        return QStringLiteral("unknown (the clock was changed)");
    const qint64 minutes = seconds / 60;
    if (minutes < 2)
        return QStringLiteral("just now");
    if (minutes < 60)
        return QStringLiteral("%1 min ago").arg(minutes);
    if (minutes < 48 * 60)
        return QStringLiteral("%1 h ago").arg(minutes / 60);
    return QStringLiteral("%1 days ago").arg(minutes / (24 * 60));
}

QString placeText(const QJsonObject &o, const QString &side)
{
    if (o.value(side + QStringLiteral("InCase")).toBool())
        return QStringLiteral("  in case");
    if (o.value(side + QStringLiteral("InEar")).toBool())
        return QStringLiteral("  in ear");
    return QString();
}

void printStatus(QTextStream &out, const QJsonObject &o)
{
    const bool connected = o.value(QStringLiteral("connected")).toBool();
    const qint64 updated = o.value(QStringLiteral("batteryUpdated")).toInteger();
    const QString name = o.value(QStringLiteral("name")).toString();
    if (!connected && updated <= 0)
    {
        out << "AirPods: not connected\n";
        return;
    }
    if (connected)
        out << "AirPods: " << name
            << " (" << o.value(QStringLiteral("address")).toString() << ")\n";
    else
        out << "AirPods: " << (name.isEmpty() ? QString() : name.trimmed() + QStringLiteral(", "))
            << "not connected\n";
    const QJsonObject headset = o.value(QStringLiteral("headset")).toObject();
    if (headset.value(QStringLiteral("available")).toBool())
    {
        out << "Battery: " << batteryText(headset) << "\n";
    }
    else
    {
        out << "Left:    " << batteryText(o.value(QStringLiteral("left")).toObject())
            << placeText(o, QStringLiteral("left")) << "\n"
            << "Right:   " << batteryText(o.value(QStringLiteral("right")).toObject())
            << placeText(o, QStringLiteral("right")) << "\n"
            << "Case:    " << batteryText(o.value(QStringLiteral("case")).toObject()) << "\n";
    }
    if (!connected)
    {
        out << "Updated: " << ageText(updated) << "\n";
        return;
    }
    out << "Noise control: " << o.value(QStringLiteral("noiseControl")).toString() << "\n"
        << "Conversational awareness: "
        << (o.value(QStringLiteral("conversationalAwareness")).toBool() ? "on" : "off") << "\n";
}

} // namespace

int main(int argc, char *argv[]) {
    QCoreApplication app(argc, argv);
    QTextStream out(stdout);
    QTextStream err(stderr);

    const QStringList args = app.arguments().mid(1);
    if (args.isEmpty() || args.first() == "--help" || args.first() == "-h") {
        if (args.isEmpty()) {
            printUsage(err);
            return 1;
        }
        printUsage(out);
        return 0;
    }

    const QString command = args.first();
    const bool json = args.size() == 2 && args.at(1) == "--json" && command == "status";
    if (!kCommands.contains(command) || (args.size() > 1 && !json)) {
        err << "linuxpods: unknown command or argument: " << args.join(' ') << "\n";
        printUsage(err);
        return 2;
    }

    QString runtimeDir = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (runtimeDir.isEmpty())
        runtimeDir = QString("/run/user/%1").arg(getuid());

    QLocalSocket socket;
    if (!connectToDaemon(socket, runtimeDir + "/linuxpods-daemon")) {
        err << "Could not connect to linuxpods-daemon (is it installed and running?)\n";
        return 1;
    }

    socket.write(command.toUtf8());
    socket.flush();
    socket.waitForBytesWritten(500);

    // The daemon answers with one line: "ok", "ok <json>" or "error: ...".
    QByteArray reply;
    QElapsedTimer timer;
    timer.start();
    while (!reply.contains('\n') && timer.elapsed() < 3000) {
        if (!socket.waitForReadyRead(3000 - int(timer.elapsed())))
            break;
        reply += socket.readAll();
    }
    reply = reply.trimmed();
    socket.disconnectFromServer();

    if (reply.isEmpty()) {
        // Older daemons don't reply; the command was delivered.
        if (command == "status") {
            err << "linuxpods: the daemon did not answer (too old?)\n";
            return 1;
        }
        return 0;
    }
    if (reply.startsWith("error:")) {
        err << "linuxpods: " << QString::fromUtf8(reply.mid(6).trimmed()) << "\n";
        return 1;
    }
    if (command == "status") {
        const QByteArray payload = reply.mid(2).trimmed(); // after "ok"
        if (json) {
            out << QString::fromUtf8(payload) << "\n";
        } else {
            printStatus(out, QJsonDocument::fromJson(payload).object());
        }
    }
    return 0;
}

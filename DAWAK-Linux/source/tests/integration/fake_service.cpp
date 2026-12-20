// A stand-in for the data service, for the client-side wire tests.
//
// The real service answers at once and in one piece, which is exactly why the
// window's reading of the answer was never tested: the fault only shows when a
// reply arrives in two pieces, arrives late, is cut off, or says no. This
// program answers that way on purpose.
//
// Usage: fake_service --data <data dir> --mode <mode>
// It prints "ready" on stdout once it is listening, so the test knows when to
// connect, and exits after answering unless the mode is silent.
#include <QCoreApplication>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QTextStream>
#include <QTimer>

#include "dawak/shared/service_protocol.h"

namespace {

QByteArray line(const QJsonObject &object)
{
    QByteArray bytes = QJsonDocument(object).toJson(QJsonDocument::Compact);
    bytes.append('\n');
    return bytes;
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QString data;
    QString mode = QStringLiteral("ok");
    const QStringList args = app.arguments();
    for (int index = 1; index < args.size(); ++index) {
        if (args.at(index) == QLatin1String("--data") && index + 1 < args.size())
            data = args.at(++index);
        else if (args.at(index) == QLatin1String("--mode") && index + 1 < args.size())
            mode = args.at(++index);
    }
    if (data.isEmpty()) {
        QTextStream(stderr) << "fake_service: --data is required\n";
        return 2;
    }

    QLocalServer server;
    const QString name = dawak::shared::socketNameFor(data);
    QLocalServer::removeServer(name);
    if (!server.listen(name)) {
        QTextStream(stderr) << "fake_service: cannot listen: " << server.errorString() << "\n";
        return 1;
    }

    const QJsonObject okReply{
        {QStringLiteral("status"), QStringLiteral("ok")},
        {QStringLiteral("sale"),
         QJsonObject{{QStringLiteral("sale_id"), QStringLiteral("S-1")},
                     {QStringLiteral("total_piasters"), 4500}}}};
    const QJsonObject refusedReply{
        {QStringLiteral("status"), QStringLiteral("refused")},
        {QStringLiteral("reason"), QStringLiteral("out-of-stock:12:3")}};

    QObject::connect(&server, &QLocalServer::newConnection, [&]() {
        QLocalSocket *socket = server.nextPendingConnection();
        auto *buffer = new QByteArray();
        QObject::connect(socket, &QLocalSocket::readyRead, [&, socket, buffer]() {
            buffer->append(socket->readAll());
            if (!buffer->contains('\n'))
                return;
            const QByteArray full = line(okReply);
            if (mode == QLatin1String("split")) {
                // The line in two pieces, a quarter second apart: what a busy
                // machine or a full socket buffer does on its own.
                const int cut = full.size() / 2;
                socket->write(full.left(cut));
                socket->flush();
                const QByteArray rest = full.mid(cut);
                QTimer::singleShot(250, socket, [socket, rest]() {
                    socket->write(rest);
                    socket->flush();
                });
                return;
            }
            if (mode == QLatin1String("slow")) {
                QTimer::singleShot(1200, socket, [socket, full]() {
                    socket->write(full);
                    socket->flush();
                });
                return;
            }
            if (mode == QLatin1String("refused")) {
                socket->write(line(refusedReply));
                socket->flush();
                return;
            }
            if (mode == QLatin1String("halfclose")) {
                socket->write(full.left(full.size() / 2));
                socket->flush();
                socket->waitForBytesWritten(500);
                socket->disconnectFromServer();
                return;
            }
            if (mode == QLatin1String("silent"))
                return;
            socket->write(full);
            socket->flush();
        });
    });

    QTextStream(stdout) << "ready\n";
    QTextStream(stdout).flush();
    if (mode == QLatin1String("silent")) {
        // Never answers, and never exits on its own: the test stops it.
        return app.exec();
    }
    QTimer::singleShot(5000, &app, []() { QCoreApplication::quit(); });
    return app.exec();
}

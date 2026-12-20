// The window's side of the wire to the data service.
//
// service_protocol.h says what goes over the socket. This file is how the
// window talks over it, and it exists because there were three copies of that
// conversation in the window - the handshake, the catalogue search and the
// general call - and each of the three got a different part of it wrong.
//
// A reply is one line, but a socket delivers bytes: the line can arrive in two
// pieces, and a client that reads once gets half a line, calls the answer
// unreadable, and tells the cashier the sale did not post when it did. The
// cashier presses the button again and the shop has sold the medicine twice.
// So the read here continues until the newline arrives or the deadline passes.
//
// A reply can also say no. That is an answer, not a success, and the caller
// must be told so.

#ifndef DAWAK_SHARED_SERVICE_CLIENT_H
#define DAWAK_SHARED_SERVICE_CLIENT_H

#include "dawak/shared/service_protocol.h"

#include <QElapsedTimer>
#include <QJsonObject>
#include <QLocalSocket>
#include <QString>

namespace dawak::shared {

// How long to wait. Connecting to a local socket is instant or it fails; a
// command that writes money is worth waiting for, because giving up on it
// leaves the shop unsure whether it happened, and asking again is how a sale
// gets posted twice.
struct Deadlines
{
    int connectMs = 3000;
    int readMs = 15000;
};

inline Deadlines deadlinesFor(const QString &command)
{
    Deadlines deadlines;
    deadlines.readMs = writesData(command) ? 20000 : 10000;
    return deadlines;
}

// Closes the socket however the function that holds it returns. A socket left
// open holds a connection the service is waiting on, and on Windows a handle
// until the process ends.
struct SocketCloser
{
    explicit SocketCloser(QLocalSocket *socket) : socket(socket) {}
    ~SocketCloser()
    {
        if (socket && socket->state() != QLocalSocket::UnconnectedState)
            socket->abort();
    }
    QLocalSocket *socket;
};

// Connect, with the deadline respected. A refused connection comes back at
// once rather than being waited out, so a service that is not running is said
// so immediately instead of after the timeout.
inline bool connectToService(QLocalSocket *socket, const QString &dataDir, int deadlineMs,
                             QString *error)
{
    socket->connectToServer(socketNameFor(dataDir));
    if (socket->state() == QLocalSocket::ConnectedState || socket->waitForConnected(deadlineMs))
        return true;
    if (error)
        *error = QStringLiteral("no-service: %1").arg(socket->errorString());
    return false;
}

// Write the whole request and make sure it left. A request half written is a
// request the service will never answer.
inline bool sendRequest(QLocalSocket *socket, const QByteArray &request, int deadlineMs,
                        QString *error)
{
    const qint64 wrote = socket->write(request);
    if (wrote != request.size()) {
        if (error)
            *error = QStringLiteral("unsent: wrote %1 of %2 bytes").arg(wrote).arg(request.size());
        return false;
    }
    socket->flush();
    QElapsedTimer clock;
    clock.start();
    while (socket->bytesToWrite() > 0) {
        const int left = deadlineMs - int(clock.elapsed());
        if (left <= 0) {
            if (error)
                *error = QStringLiteral("unsent: %1 bytes still queued").arg(socket->bytesToWrite());
            return false;
        }
        if (!socket->waitForBytesWritten(qMin(left, 500)))
            break;
    }
    if (socket->bytesToWrite() > 0) {
        if (error)
            *error = QStringLiteral("unsent: %1 bytes still queued").arg(socket->bytesToWrite());
        return false;
    }
    return true;
}

// Read until the reply line is complete. The buffer is kept across reads, so a
// line that arrives in pieces is put back together instead of being thrown
// away as unreadable.
inline bool readReplyLine(QLocalSocket *socket, QJsonObject *reply, int deadlineMs,
                          QString *error)
{
    QByteArray buffer;
    QElapsedTimer clock;
    clock.start();
    while (true) {
        buffer.append(socket->readAll());
        if (buffer.contains('\n'))
            return parseReply(buffer, reply, error);
        if (socket->state() != QLocalSocket::ConnectedState) {
            if (error)
                *error = buffer.isEmpty()
                             ? QStringLiteral("no-answer: the service closed the connection")
                             : QStringLiteral("closed: the reply was cut off after %1 bytes")
                                   .arg(buffer.size());
            return false;
        }
        const int left = deadlineMs - int(clock.elapsed());
        if (left <= 0) {
            if (error)
                *error = buffer.isEmpty()
                             ? QStringLiteral("no-answer: nothing came back in %1 ms")
                                   .arg(deadlineMs)
                             : QStringLiteral("cut-short: %1 bytes and no end of line")
                                   .arg(buffer.size());
            return false;
        }
        socket->waitForReadyRead(qMin(left, 1000));
    }
}

// One request, one answer, and the socket closed whatever happens. Returns
// false when the service could not be reached, could not be understood, or
// said no; the reply is filled whenever one arrived, so a caller can still
// read the reason out of it.
inline bool callService(const QString &dataDir, const QString &command, const QJsonObject &extra,
                        QJsonObject *reply, QString *error,
                        const Deadlines &deadlines = Deadlines())
{
    QString token;
    if (!readToken(dataDir, &token, error))
        return false;
    QLocalSocket socket;
    SocketCloser closer(&socket);
    if (!connectToService(&socket, dataDir, deadlines.connectMs, error))
        return false;
    if (!sendRequest(&socket, makeRequest(token, command, extra), deadlines.connectMs, error))
        return false;
    QJsonObject answer;
    if (!readReplyLine(&socket, &answer, deadlines.readMs, error))
        return false;
    if (reply)
        *reply = answer;
    if (answer.value(QStringLiteral("status")).toString() != QLatin1String("ok")) {
        if (error) {
            const QString reason = answer.value(QStringLiteral("reason")).toString();
            *error = reason.isEmpty() ? QStringLiteral("refused: no reason given") : reason;
        }
        return false;
    }
    return true;
}

// What the window says to the person in front of it when the service refuses.
//
// The reasons the service sends are codes and English fragments meant for the
// log - "read-failed: no such table", "no-such-medicine", "timeout" - and a
// cashier reading one learns nothing and trusts the till less. Everything the
// cashier can act on gets a sentence in his own language; everything else gets
// the one sentence that is true of all of them, that nothing was saved and the
// program should be restarted. The code itself goes to the log, where a person
// looking into it can use it.
inline QString failureTextFor(const QString &reason, bool arabic)
{
    auto say = [arabic](const char *ar, const char *en) {
        return QString::fromUtf8(arabic ? ar : en);
    };
    if (reason.startsWith(QLatin1String("no-service")))
        return say("خدمة البيانات لا تعمل. أغلق البرنامج وافتحه من جديد.",
                   "The data service is not running. Close the program and open it again.");
    if (reason.startsWith(QLatin1String("no-answer")))
        return say("لم يرد البرنامج على الطلب في الوقت المتاح. أعد المحاولة.",
                   "The program did not answer in time. Try again.");
    if (reason.startsWith(QLatin1String("closed")) || reason.startsWith(QLatin1String("cut-short"))
        || reason.startsWith(QLatin1String("unsent")))
        return say("انقطع الاتصال بين النافذة وخدمة البيانات. أعد المحاولة.",
                   "The connection between the window and the data service broke. Try again.");
    if (reason == QLatin1String("timeout"))
        return say("تأخر البرنامج عن الرد حتى انتهى الوقت. أعد المحاولة.",
                   "The program took too long to answer. Try again.");
    if (reason == QLatin1String("bad-token") || reason == QLatin1String("unreadable-request")
        || reason == QLatin1String("unreadable-answer"))
        return say("تعذّر التحقق من الجلسة. أغلق البرنامج وافتحه من جديد.",
                   "The session could not be verified. Close the program and open it again.");
    if (reason == QLatin1String("staff-access-denied"))
        return say("هذا الموظف لا يملك صلاحية لهذا العمل.",
                   "This employee is not allowed to do that.");
    if (reason == QLatin1String("sale-returned"))
        return say("على هذه الفاتورة إرجاع مسجّل، فإلغاؤها يعكسها مرتين. أعِد ما تبقّى منها.",
                   "This sale has a return recorded against it, and voiding it would reverse it "
                   "twice. Return what is left of it instead.");
    if (reason.startsWith(QLatin1String("ledger-payment-too-much")))
        return say("المبلغ أكبر من المطلوب على هذا الحساب.",
                   "That is more than is owed on this account.");
    if (reason.startsWith(QLatin1String("supplier-payment-too-much")))
        return say("المبلغ أكبر مما هو مستحق لهذا المورد.",
                   "That is more than is owed to this supplier.");
    if (reason.startsWith(QLatin1String("unknown-medicine"))
        || reason.startsWith(QLatin1String("no-such-medicine")))
        return say("هذا الصنف لم يعد في الكتالوج.", "This item is no longer in the catalogue.");
    if (reason == QLatin1String("unfinished-attempt"))
        return say("طلب سابق لم يكتمل. راجع السجلات قبل أن تعيده.",
                   "An earlier attempt did not finish. Check the records before repeating it.");
    return say("لم يتمّ العمل ولم يُحفظ شيء. أعد المحاولة، فإن تكرر الأمر فأعد تشغيل البرنامج.",
               "The action was not done and nothing was saved. Try again, and if it keeps "
               "happening restart the program.");
}

} // namespace dawak::shared

#endif // DAWAK_SHARED_SERVICE_CLIENT_H

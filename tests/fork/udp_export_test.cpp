// SPDX-License-Identifier: GPL-3.0-or-later
// Tests use production headers; no receiver hardware or external network required.
#include "decodeudpexporter.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QHostAddress>
#include <QUdpSocket>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
void require(bool condition, const char* description)
{
    if (!condition) throw std::runtime_error(description);
}

void exact(const QByteArray& actual, const QByteArray& expected, const char* description)
{
    if (actual != expected) {
        std::cerr << description << "\nexpected: " << expected.toHex().constData()
                  << "\nactual:   " << actual.toHex().constData() << "\n";
        throw std::runtime_error(description);
    }
}

template<class F> void rejects(F fn, const char* description)
{
    try { fn(); }
    catch (const std::invalid_argument&) { return; }
    throw std::runtime_error(description);
}

const QString id = QStringLiteral("test");
const QString call = QStringLiteral("N0CALL");
const QString grid = QStringLiteral("AA00AA");
const QString message = QStringLiteral("CQ N0CALL AA00");
const QDateTime stamp = QDateTime::fromString(
    QStringLiteral("2026-01-01T04:02:03.004+03:00"), Qt::ISODateWithMs);

void serializer()
{
    using namespace WsjtxUdp;
    require(stamp.isValid(), "fixture timestamp");
    exact(heartbeat(id, "test-version"), QByteArray::fromHex(
        "adbccbda00000002000000000000000474657374000000020000000c746573742d76657273696f6e00000000"),
        "heartbeat wire bytes");
    exact(close(id), QByteArray::fromHex(
        "adbccbda00000002000000060000000474657374"), "close wire bytes");
    exact(status(id, 7074000, "FT8", call, grid), QByteArray::fromHex(
        "adbccbda0000000200000001000000047465737400000000006bf0d000000003465438ffffffffffffffff00000003465438000000000005dc000005dc000000064e3043414c4c00000006414130304141ffffffff00ffffffff0000ffffffff0000000f0000000b534452616e67656c205258ffffffff"),
        "FT8 status wire bytes");
    exact(status(id, 7074000, "FT4", call, grid), QByteArray::fromHex(
        "adbccbda0000000200000001000000047465737400000000006bf0d000000003465434ffffffffffffffff00000003465434000000000005dc000005dc000000064e3043414c4c00000006414130304141ffffffff00ffffffff0000ffffffffffffffff0000000b534452616e67656c205258ffffffff"),
        "FT4 status wire bytes");
    exact(decode(id, stamp, -18, -0.25, 1234, "FT8", message, true), QByteArray::fromHex(
        "adbccbda00000002000000020000000474657374010038cefcffffffeebfd0000000000000000004d2000000017e0000000e4351204e3043414c4c20414130300100"),
        "FT8 decode wire bytes");
    exact(decode(id, stamp, -18, -0.25, 1234, "FT4", message, true), QByteArray::fromHex(
        "adbccbda00000002000000020000000474657374010038cefcffffffeebfd0000000000000000004d2000000012b0000000e4351204e3043414c4c20414130300100"),
        "FT4 decode wire bytes");
    Packet strings(6, id);
    strings.text(QString());
    strings.text(QStringLiteral(""));
    strings.text(QString::fromUtf8("\xc3\xa9"));
    exact(strings.finish(), QByteArray::fromHex(
        "adbccbda00000002000000060000000474657374ffffffff0000000000000002c3a9"),
        "null, empty and UTF-8 text wire bytes");
    rejects([] { close(" "); }, "blank instance ID accepted");
    rejects([] { status(id, 0, "FT8", call, grid); }, "zero frequency accepted");
    rejects([] { status(id, 7074000, "SSB", call, grid); }, "unknown mode accepted");
    rejects([] { decode(id, QDateTime(), -18, 0, 0, "FT8", message); }, "invalid timestamp accepted");
    rejects([] { decode(id, stamp, -18, std::numeric_limits<double>::infinity(), 0, "FT8", message); }, "infinite DT accepted");
    rejects([] { decode(id, stamp, -18, 0, 0, "FT8", " "); }, "blank message accepted");
    std::cout << "PASS serializer golden bytes and invalid input\n";
}

QByteArray receive(QUdpSocket& receiver)
{
    require(receiver.hasPendingDatagrams() || receiver.waitForReadyRead(2000),
            "expected UDP datagram missing");
    const qint64 size = receiver.pendingDatagramSize();
    require(size > 0 && size <= 65507, "unexpected datagram size");
    QByteArray packet(static_cast<int>(size), '\0');
    require(receiver.readDatagram(packet.data(), packet.size()) == size,
            "incomplete datagram");
    return packet;
}

void quiet(QUdpSocket& receiver)
{
    require(!receiver.hasPendingDatagrams() && !receiver.waitForReadyRead(100),
            "unexpected UDP datagram");
}

void exporter(const QString& mode)
{
    QUdpSocket receiver;
    require(receiver.bind(QHostAddress(QHostAddress::LocalHost), quint16(0)), "loopback bind failed");
    const QString name = QStringLiteral("test-") + mode;
    {
        DecodeUdpExporter out(name, QHostAddress(QHostAddress::LocalHost), receiver.localPort());
        require(!out.sendDecode(stamp, -18, 0, 1234, message), "inactive decode sent");
        rejects([&] { out.beginBatch(0, mode, call, grid); }, "invalid batch frequency accepted");
        quiet(receiver);
        out.beginBatch(7074000, mode, call, grid);
        exact(receive(receiver), WsjtxUdp::heartbeat(name, "SDRangel-test-version"), "initial heartbeat");
        exact(receive(receiver), WsjtxUdp::status(name, 7074000, mode, call, grid), "initial status");
        require(!out.sendDecode(stamp, -18, 0, -1, message), "negative DF accepted");
        require(!out.sendDecode(stamp, -18, 0, 6001, message), "out-of-range DF accepted");
        require(!out.sendDecode(stamp, -18, 0, std::numeric_limits<float>::quiet_NaN(), message), "NaN DF accepted");
        require(!out.sendDecode(stamp, -18, std::numeric_limits<float>::infinity(), 0, message), "infinite DT accepted");
        require(!out.sendDecode(stamp, -18, 0, 0, " "), "blank decode accepted");
        quiet(receiver);
        require(out.sendDecode(stamp, -18, -0.25f, 1234.6f, message), "valid decode failed");
        exact(receive(receiver), WsjtxUdp::decode(name, stamp, -18, -0.25, 1235, mode, message), "decode and DF rounding");
        out.beginBatch(7047500, mode, call, grid);
        exact(receive(receiver), WsjtxUdp::status(name, 7047500, mode, call, grid), "updated status");
        quiet(receiver);
    }
    exact(receive(receiver), WsjtxUdp::close(name), "close on destruction");
    quiet(receiver);
    std::cout << "PASS loopback " << mode.toStdString() << " lifecycle\n";
}
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    app.setApplicationVersion(QStringLiteral("test-version"));
    try {
        serializer();
        exporter(QStringLiteral("FT8"));
        exporter(QStringLiteral("FT4"));
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << "\n";
        return 1;
    }
    return 0;
}

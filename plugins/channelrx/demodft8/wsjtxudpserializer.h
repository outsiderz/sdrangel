// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef WSJTXUDPSERIALIZER_H
#define WSJTXUDPSERIALIZER_H

#include <QByteArray>
#include <QDataStream>
#include <QDateTime>
#include <QString>
#include <QIODevice>

#include <cmath>
#include <stdexcept>

namespace WsjtxUdp
{

constexpr quint32 Magic = 0xADBCCBDA;
constexpr quint32 Schema = 2;
constexpr quint32 Unknown = 0xffffffffu;

class Packet
{
public:
    QByteArray data;
    QDataStream stream;

    Packet(quint32 type, const QString& id) :
        stream(&data, QIODevice::WriteOnly)
    {
        if (id.trimmed().isEmpty()) {
            throw std::invalid_argument("Empty instance ID");
        }

        stream.setVersion(QDataStream::Qt_5_2);
        stream.setByteOrder(QDataStream::BigEndian);
        stream.setFloatingPointPrecision(
            QDataStream::DoublePrecision
        );

        stream << Magic << Schema << type;
        text(id);
    }

    void text(const QString& value)
    {
        if (value.isNull())
        {
            stream << Unknown;
            return;
        }

        const QByteArray utf8 = value.toUtf8();

        stream << quint32(utf8.size());

        if (!utf8.isEmpty()) {
            stream.writeRawData(
                utf8.constData(), utf8.size()
            );
        }
    }

    QByteArray finish()
    {
        if (stream.status() != QDataStream::Ok) {
            throw std::runtime_error("Serialization failed");
        }

        return data;
    }
};

inline QString modeSymbol(const QString& mode)
{
    if (mode == "FT8") {
        return QStringLiteral("~");
    }

    if (mode == "FT4") {
        return QStringLiteral("+");
    }

    throw std::invalid_argument("Unsupported mode");
}

inline QByteArray heartbeat(
    const QString& id,
    const QString& version,
    quint32 maxSchema = Schema)
{
    Packet p(0, id);

    p.stream << maxSchema;
    p.text(version);
    p.text(QStringLiteral(""));

    return p.finish();
}

inline QByteArray status(
    const QString& id,
    quint64 frequency,
    const QString& mode,
    const QString& callsign,
    const QString& locator)
{
    modeSymbol(mode);

    if (frequency == 0) {
        throw std::invalid_argument("Invalid frequency");
    }

    Packet p(1, id);

    p.stream << frequency;

    p.text(mode);
    p.text(QString());
    p.text(QString());
    p.text(mode);

    // TX enabled, transmitting, decoding.
    p.stream << quint8(0)
             << quint8(0)
             << quint8(0);

    p.stream << quint32(1500)
             << quint32(1500);

    p.text(callsign);
    p.text(locator);
    p.text(QString());

    // TX watchdog.
    p.stream << quint8(0);

    p.text(QString());

    // Fast mode and special operation mode.
    p.stream << quint8(0)
             << quint8(0);

    p.stream << Unknown;

    // Integer TR period cannot represent 7.5 s.
    p.stream << quint32(
        mode == "FT8" ? 15u : Unknown
    );

    p.text(QStringLiteral("SDRangel RX"));
    p.text(QString());

    return p.finish();
}

inline QByteArray decode(
    const QString& id,
    const QDateTime& timestamp,
    qint32 snr,
    double dt,
    quint32 df,
    const QString& mode,
    const QString& message,
    bool lowConfidence = false,
    bool offAir = false)
{
    if (!timestamp.isValid()) {
        throw std::invalid_argument("Invalid timestamp");
    }

    if (!std::isfinite(dt)) {
        throw std::invalid_argument("Invalid DT");
    }

    if (message.trimmed().isEmpty()) {
        throw std::invalid_argument("Empty message");
    }

    const QString symbol = modeSymbol(mode);

    Packet p(2, id);

    const quint32 utcMs = quint32(
        timestamp.toUTC().time().msecsSinceStartOfDay()
    );

    p.stream << quint8(1)
             << utcMs
             << snr
             << dt
             << df;

    p.text(symbol);
    p.text(message);

    p.stream << quint8(lowConfidence ? 1 : 0)
             << quint8(offAir ? 1 : 0);

    return p.finish();
}

inline QByteArray close(const QString& id)
{
    Packet p(6, id);
    return p.finish();
}

}

#endif

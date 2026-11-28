// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef DECODEUDPEXPORTER_H
#define DECODEUDPEXPORTER_H

#include <QUdpSocket>
#include <QHostAddress>
#include <QTimer>
#include <QDebug>
#include <QCoreApplication>

#include <cmath>
#include <stdexcept>

#include "wsjtxudpserializer.h"

class DecodeUdpExporter
{
public:
    DecodeUdpExporter(
        const QString& id,
        const QHostAddress& address,
        quint16 port) :
        m_id(id),
        m_address(address),
        m_port(port)
    {
        QObject::connect(
            &m_timer, &QTimer::timeout,
            &m_socket, [this] {
                announce();
            }
        );

        // RX-only: discard incoming control messages.
        QObject::connect(
            &m_socket, &QUdpSocket::readyRead,
            &m_socket, [this] {
                while (m_socket.hasPendingDatagrams())
                {
                    char discard;
                    if (m_socket.readDatagram(
                            &discard, 1) < 0) {
                        break;
                    }
                }
            }
        );

        qInfo() << "DecodeUdpExporter: created" << m_id;
    }

    ~DecodeUdpExporter()
    {
        m_timer.stop();

        if (m_active) {
            send(WsjtxUdp::close(m_id));
        }

        qInfo() << "DecodeUdpExporter: closed"
                << m_id
                << "packets:" << m_sent
                << "errors:" << m_errors;
    }

    void beginBatch(
        qint64 frequency,
        const QString& mode,
        const QString& callsign,
        const QString& locator)
    {
        if (frequency <= 0) {
            throw std::invalid_argument("Invalid frequency");
        }

        WsjtxUdp::modeSymbol(mode);

        m_frequency = quint64(frequency);
        m_mode = mode;
        m_callsign = callsign;
        m_locator = locator;

        if (!m_active)
        {
            m_active = true;
            announce();
            m_timer.start(10000);
        }
        else
        {
            sendStatus();
        }
    }

    bool sendDecode(
        const QDateTime& timestamp,
        int snr,
        float dt,
        float df,
        const QString& message)
    {
        if (!m_active ||
            !std::isfinite(df) ||
            df < 0.0f ||
            df > 6000.0f ||
            !std::isfinite(dt) ||
            message.trimmed().isEmpty())
        {
            ++m_dropped;
            return false;
        }

        return send(WsjtxUdp::decode(
            m_id,
            timestamp,
            qint32(snr),
            double(dt),
            quint32(std::lround(df)),
            m_mode,
            message
        ));
    }

    void reportBatch(int count) const
    {
        qDebug() << "DecodeUdpExporter:"
                << m_id
                << m_frequency
                << m_mode
                << "batch:" << count
                << "sent:" << m_sent
                << "errors:" << m_errors
                << "dropped:" << m_dropped;
    }

private:
    QString m_id;
    QHostAddress m_address;
    quint16 m_port;
    QUdpSocket m_socket;
    QTimer m_timer;

    bool m_active = false;
    quint64 m_frequency = 0;

    QString m_mode;
    QString m_callsign;
    QString m_locator;

    quint64 m_sent = 0;
    quint64 m_errors = 0;
    quint64 m_dropped = 0;

    bool send(const QByteArray& packet)
    {
        const qint64 written = m_socket.writeDatagram(
            packet,
            m_address,
            m_port
        );

        if (written != packet.size())
        {
            ++m_errors;

            qWarning() << "DecodeUdpExporter:"
                       << m_socket.errorString();

            return false;
        }

        ++m_sent;
        return true;
    }

    void sendStatus()
    {
        send(WsjtxUdp::status(
            m_id,
            m_frequency,
            m_mode,
            m_callsign,
            m_locator
        ));
    }

    void announce()
    {
        if (!m_active) {
            return;
        }

        send(WsjtxUdp::heartbeat(
            m_id, QStringLiteral("SDRangel-")
                + QCoreApplication::applicationVersion()
        ));

        sendStatus();
    }
};

#endif

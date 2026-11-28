///////////////////////////////////////////////////////////////////////////////////
// Copyright (C) 2020, 2022 Edouard Griffiths, F4EXB <f4exb06@gmail.com>         //
// Copyright (C) 2020 Christian W. Zuckschwerdt <christian@zuckschwerdt.org>     //
// Copyright (C) 2022 Jiří Pinkava <jiri.pinkava@rossum.ai>                      //
//                                                                               //
// This program is free software; you can redistribute it and/or modify          //
// it under the terms of the GNU General Public License as published by          //
// the Free Software Foundation as version 3 of the License, or                  //
// (at your option) any later version.                                           //
//                                                                               //
// This program is distributed in the hope that it will be useful,               //
// but WITHOUT ANY WARRANTY; without even the implied warranty of                //
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the                  //
// GNU General Public License V3 for more details.                               //
//                                                                               //
// You should have received a copy of the GNU General Public License             //
// along with this program. If not, see <http://www.gnu.org/licenses/>.          //
///////////////////////////////////////////////////////////////////////////////////

#include <QDebug>
#include <QTcpServer>
#include <QThread>
#include <QTcpSocket>
#include <QPointer>
#include <QScopedValueRollback>
#include <QEventLoop>
#include <QTimer>

#include <cmath>
#include <algorithm>
#include <memory>
#include <QJsonObject>
#include <QJsonArray>
#include <QRegularExpression>

#include "SWGDeviceState.h"
#include "SWGSuccessResponse.h"
#include "SWGErrorResponse.h"
#include "SWGDeviceSettings.h"
#include "SWGChannelSettings.h"
#include "SWGDeviceSet.h"

#include "webapi/webapiadapterinterface.h"
#include "webapi/webapiutils.h"

#include "rigctlserverworker.h"

MESSAGE_CLASS_DEFINITION(RigCtlServerWorker::MsgConfigureRigCtlServerWorker, Message)

const unsigned int RigCtlServerWorker::m_CmdLength = 1024;
const unsigned int RigCtlServerWorker::m_ResponseLength = 1024;
const struct RigCtlServerWorker::ModeDemod RigCtlServerWorker::m_modeMap[] = {
    {"FM", "NFMDemod"},
    {"WFM", "WFMDemod"},
    {"AM", "AMDemod"},
    {"LSB", "SSBDemod"},
    {"USB", "SSBDemod"},
    {nullptr, nullptr}
};

RigCtlServerWorker::RigCtlServerWorker(WebAPIAdapterInterface *webAPIAdapterInterface) :
    m_state(idle),
    m_targetFrequency(0.0),
    m_targetOffset(0.0),
    m_targetBW(0),
    m_tcpServer(nullptr),
    m_clientConnection(nullptr),
    m_webAPIAdapterInterface(webAPIAdapterInterface),
    m_msgQueueToFeature(nullptr),
    m_running(false)
{
    qDebug("RigCtlServerWorker::RigCtlServerWorker");
}

RigCtlServerWorker::~RigCtlServerWorker()
{
    m_inputMessageQueue.clear();
}

void RigCtlServerWorker::reset()
{
    QMutexLocker mutexLocker(&m_mutex);
    m_inputMessageQueue.clear();
}

bool RigCtlServerWorker::startWork()
{
    Q_ASSERT(QThread::currentThread() == thread());

    QMutexLocker mutexLocker(&m_mutex);

    if (m_running) {
        return true;
    }

    connect(
        &m_inputMessageQueue,
        SIGNAL(messageEnqueued()),
        this,
        SLOT(handleInputMessages()),
        Qt::QueuedConnection
    );

    m_running = true;

    qDebug("RigCtlServerWorker::startWork: owner thread confirmed");

    return true;
}

void RigCtlServerWorker::stopWork()
{
    Q_ASSERT(QThread::currentThread() == thread());

    QMutexLocker mutexLocker(&m_mutex);

    m_running = false;

    disconnect(
        &m_inputMessageQueue,
        SIGNAL(messageEnqueued()),
        this,
        SLOT(handleInputMessages())
    );

    restartServer(false, 0);

    m_inputMessageQueue.clear();
    m_hamlibRxSession = false;

    qDebug("RigCtlServerWorker::stopWork: sockets released in owner thread");
}

void RigCtlServerWorker::handleInputMessages()
{
    Q_ASSERT(QThread::currentThread() == thread());

    if (!m_running) {
        return;
    }

    Message *message;

    while (m_running && (message = m_inputMessageQueue.pop()))
    {
        if (!handleMessage(*message)) {
            qDebug(
                "%s: unhandled message: %s",
                Q_FUNC_INFO,
                message->getIdentifier()
            );
        }

        delete message;
    }
}

bool RigCtlServerWorker::handleMessage(const Message& cmd)
{
    if (MsgConfigureRigCtlServerWorker::match(cmd))
    {
        QMutexLocker mutexLocker(&m_mutex);
        MsgConfigureRigCtlServerWorker& cfg = (MsgConfigureRigCtlServerWorker&) cmd;
        qDebug() << "RigCtlServerWorker::handleMessage: MsgConfigureRigCtlServerWorker";

        applySettings(cfg.getSettings(), cfg.getSettingsKeys(), cfg.getForce());

        return true;
    }
    else
    {
        return false;
    }
}

void RigCtlServerWorker::applySettings(const RigCtlServerSettings& settings, const QList<QString>& settingsKeys, bool force)
{
    qDebug() << "RigCtlServerWorker::applySettings:" << settings.getDebugString(settingsKeys, force) << " force: " << force;

    if (settingsKeys.contains("rigCtlPort") ||
        settingsKeys.contains("enabled") ||  force)
    {
        restartServer(settings.m_enabled, settings.m_rigCtlPort);
    }

    if (force) {
        m_settings = settings;
    } else {
        m_settings.applySettings(settingsKeys, settings);
    }
}

void RigCtlServerWorker::restartServer(bool enabled, uint32_t port)
{
    Q_ASSERT(QThread::currentThread() == thread());
    if (m_tcpServer)
    {
        if (m_clientConnection)
        {
            QTcpSocket *socket = m_clientConnection;
            m_clientConnection = nullptr;
            disconnect(socket, nullptr, this, nullptr);
            socket->abort();
            socket->deleteLater();
        }

        disconnect(m_tcpServer, &QTcpServer::newConnection, this, &RigCtlServerWorker::acceptConnection);
        m_tcpServer->close();
        delete m_tcpServer;
        m_tcpServer = nullptr;
    }

    if (enabled)
    {
        qDebug() << "RigCtlServerWorker::restartServer: server enabled on port " << port;
        m_tcpServer = new QTcpServer(this);

        if (!m_tcpServer->listen(QHostAddress::LocalHost, port)) {
            qWarning("RigCtrl failed to listen on port %u. Check it is not already in use.", port);
        } else {
            connect(m_tcpServer, &QTcpServer::newConnection, this, &RigCtlServerWorker::acceptConnection);
        }
    }
    else
    {
        qDebug() << "RigCtlServerWorker::restartServer: server disabled";
    }
}

void RigCtlServerWorker::acceptConnection()
{
    QMutexLocker mutexLocker(&m_mutex);

    if (!m_tcpServer) {
        return;
    }

    while (m_tcpServer->hasPendingConnections())
    {
        QTcpSocket *socket =
            m_tcpServer->nextPendingConnection();

        if (!socket) {
            break;
        }

        if (m_clientConnection || m_processingCommands)
        {
            socket->abort();
            socket->deleteLater();
            continue;
        }

        m_clientConnection = socket;
        m_hamlibRxSession = false;
        socket->setReadBufferSize(65536);

        connect(
            socket,
            &QIODevice::readyRead,
            this,
            &RigCtlServerWorker::getCommand
        );

        connect(
            socket,
            &QAbstractSocket::disconnected,
            this,
            [this, socket]()
            {
                QMutexLocker locker(&m_mutex);

                if (m_clientConnection == socket) {
                    m_clientConnection = nullptr;
                }

                socket->deleteLater();
            }
        );
    }
}

// Get rigctl command and start processing it
void RigCtlServerWorker::getCommand()
{
    QMutexLocker mutexLocker(&m_mutex);

    if (!m_clientConnection || m_processingCommands) {
        return;
    }

    QScopedValueRollback<bool> processing(
        m_processingCommands, true
    );

    QPointer<QTcpSocket> socket(m_clientConnection);

    const auto status = [](int rc) {
        return QByteArray("RPRT ")
            + QByteArray::number(rc) + "\n";
    };

    // Conservative CAT window for an existing RX SSB channel.
    const auto rxWindow = [this](double& lo, double& hi)
    {
        SWGSDRangel::SWGDeviceSet device;
        SWGSDRangel::SWGErrorResponse error;

        if (m_webAPIAdapterInterface->devicesetGet(
                m_settings.m_deviceIndex,
                device,
                error
            ) / 100 != 2) {
            return false;
        }

        std::unique_ptr<QJsonObject> obj(
            device.asJsonObject()
        );

        if (!obj) {
            return false;
        }

        const auto channels =
            obj->value("channels").toArray();

        const int index = m_settings.m_channelIndex;

        if (index < 0 || index >= channels.size()) {
            return false;
        }

        const auto channel =
            channels.at(index).toObject();

        const auto sampling =
            obj->value("samplingDevice").toObject();

        if (
            channel.value("id").toString() != "SSBDemod"
            || channel.value("direction").toInt(-1) != 0
            || sampling.value("direction").toInt(-1) != 0
        ) {
            return false;
        }

        const double center =
            sampling.value("centerFrequency").toDouble(-1);

        const double bandwidth =
            sampling.value("bandwidth").toDouble(-1);

        const double offset = std::min(
            static_cast<double>(
                m_settings.m_maxFrequencyOffset
            ),
            bandwidth / 2.0 - 3000.0
        );

        if (
            !std::isfinite(center)
            || center <= 0
            || !std::isfinite(offset)
            || offset <= 0
        ) {
            return false;
        }

        lo = std::max(1.0, std::ceil(center - offset));
        hi = std::floor(center + offset);

        return hi >= lo;
    };

    while (socket && m_clientConnection == socket.data())
    {
        if (!socket->canReadLine())
        {
            if (socket->bytesAvailable() >= m_CmdLength) {
                socket->abort();
            }

            break;
        }

        QByteArray line = socket->readLine(m_CmdLength + 1);

        if (
            line.size() > static_cast<int>(m_CmdLength)
            || !line.endsWith('\n')
        ) {
            socket->abort();
            break;
        }

        if (line.contains('\0')) {
            socket->write(status(RIG_EINVAL));
            continue;
        }

        line = line.trimmed().simplified();

        if (line.startsWith('\\')) {
            line.remove(0, 1);
        }

        const auto args = line.split(' ');
        const QByteArray cmd = args.value(0);

        QByteArray response;
        rig_errcode_e rc = RIG_ENIMPL;
        bool closeSession = false;

        if (cmd == "chk_vfo" && args.size() == 1)
        {
            response = "0\n";
        }
        else if (cmd == "dump_state" && args.size() == 1)
        {
            double lo, hi;

            if (!rxWindow(lo, hi))
            {
                response = status(RIG_ENIMPL);
            }
            else
            {
                m_hamlibRxSession = true;

                response = "1\n0\n0\n";

                response += QByteArray::number(lo, 'f', 6);
                response += " ";
                response += QByteArray::number(hi, 'f', 6);

                response +=
                    " 0xc -1 -1 0x1 0x1\n"
                    "0 0 0 0 0 0 0\n"
                    "0 0 0 0 0 0 0\n"
                    "0xc 1\n"
                    "0xc 0\n"
                    "0 0\n"
                    "0xc 3000\n"
                    "0xc 2400\n"
                    "0xc 1800\n"
                    "0 0\n"
                    "0\n0\n0\n0\n0\n0\n"
                    "0x0\n0x0\n0x0\n"
                    "0x0\n0x0\n0x0\n"
                    "vfo_ops=0x0\n"
                    "ptt_type=0x0\n"
                    "targetable_vfo=0x0\n"
                    "has_set_vfo=0\n"
                    "has_get_vfo=1\n"
                    "has_set_freq=1\n"
                    "has_get_freq=1\n"
                    "has_set_conf=0\n"
                    "has_get_conf=0\n"
                    "has_power2mW=0\n"
                    "has_mW2power=0\n"
                    "has_get_ant=0\n"
                    "has_set_ant=0\n"
                    "timeout=1000\n"
                    "rig_model=0\n"
                    "rigctld_version=SDRangel RX\n"
                    "done\n";
            }
        }
        else if (
            (cmd == "f" || cmd == "get_freq")
            && args.size() == 1
        )
        {
            double frequency;

            if (getFrequency(frequency, rc))
            {
                response = std::isfinite(frequency)
                    ? QByteArray::number(
                        frequency, 'f', 0
                      ) + "\n"
                    : status(RIG_EINVAL);
            }
            else {
                response = status(rc);
            }
        }
        else if (
            cmd == "F" || cmd == "set_freq"
        )
        {
            static const QRegularExpression pattern(
                QStringLiteral(R"(^[0-9]+(?:\.0+)?$)")
            );

            bool ok = false;

            const double frequency =
                args.value(1).toDouble(&ok);

            if (
                args.size() != 2
                || !ok
                || !pattern.match(
                    QString::fromLatin1(args.value(1))
                ).hasMatch()
                || !std::isfinite(frequency)
                || frequency <= 0
                || frequency > 9007199254740991.0
            ) {
                response = status(RIG_EINVAL);
            }
            else
            {
                double lo, hi;

                if (
                    m_hamlibRxSession
                    && (
                        !rxWindow(lo, hi)
                        || frequency < lo
                        || frequency > hi
                    )
                ) {
                    response = status(RIG_ERJCTED);
                }
                else
                {
                    setFrequency(frequency, rc);
                    response = status(rc);
                }
            }
        }
        else if (
            (cmd == "M" || cmd == "set_mode")
            && args.size() == 2
            && args.value(1) == "?"
        )
        {
            if (m_hamlibRxSession) {
                response = "LSB USB \n";
            }
            else
            {
                for (
                    int i = 0;
                    m_modeMap[i].mode != nullptr;
                    ++i
                ) {
                    response += m_modeMap[i].mode;
                    response += ' ';
                }

                response += '\n';
            }
        }
        else if (cmd == "M" || cmd == "set_mode")
        {
            int bandwidth = -1;
            bool ok = args.size() == 2;

            if (args.size() == 3) {
                bandwidth = args.at(2).toInt(&ok);
            }

            const auto mode = args.value(1);

            int i = 0;

            while (
                m_modeMap[i].mode
                && mode != m_modeMap[i].mode
            ) {
                ++i;
            }

            if (
                !ok
                || bandwidth < -1
                || !m_modeMap[i].mode
            ) {
                response = status(RIG_EINVAL);
            }
            else
            {
                double lo, hi;

                if (
                    m_hamlibRxSession
                    && (
                        !rxWindow(lo, hi)
                        || (mode != "USB" && mode != "LSB")
                        || (
                            bandwidth != -1
                            && bandwidth != 0
                            && bandwidth != 1800
                            && bandwidth != 2400
                            && bandwidth != 3000
                        )
                    )
                ) {
                    response = status(RIG_ERJCTED);
                }
                else
                {
                    changeModem(
                        m_modeMap[i].mode,
                        m_modeMap[i].modem,
                        bandwidth,
                        rc
                    );

                    response = status(rc);
                }
            }
        }
        else if (
            (cmd == "m" || cmd == "get_mode")
            && args.size() == 1
        )
        {
            const char* mode = nullptr;
            double passband = 0;

            if (getMode(&mode, passband, rc))
            {
                response = QByteArray(mode) + "\n";
                response += QByteArray::number(
                    std::max(0.0, passband), 'f', 0
                );
                response += "\n";
            }
            else {
                response = status(rc);
            }
        }
        else if (
            cmd == "get_powerstat"
            && args.size() == 1
        )
        {
            bool power;

            response = getPower(power, rc)
                ? QByteArray(power ? "1\n" : "0\n")
                : status(rc);
        }
        else if (cmd == "q" || cmd == "quit")
        {
            response = status(RIG_OK);
            closeSession = true;
        }
        else if (m_hamlibRxSession)
        {
            if (line == "v" || line == "get_vfo") {
                response = "VFOA\n";
            }
            else if (line == "get_lock_mode") {
                // Hamlib NET rigctl expects a value and a status line.
                // RX CAT profile has no mode lock.
                response = "0\nRPRT 0\n";
            }
            else if (
                line == "s" || line == "get_split_vfo"
            ) {
                response = "0\nNone\n";
            }
            else if (
                line == "t" || line == "get_ptt"
                || line == "j" || line == "get_rit"
                || line == "z" || line == "get_xit"
            ) {
                response = "0\n";
            }
            else if (
                line == "T 0" || line == "set_ptt 0"
            ) {
                // RX-only: no hardware action.
                response = status(RIG_OK);
            }
            else if (
                line == "_" || line == "get_info"
            ) {
                response = "SDRangel RX\n";
            }
            else {
                response = status(RIG_ENIMPL);
            }
        }
        else if (line == "set_powerstat 0")
        {
            setPowerOff(rc);
            response = status(rc);
        }
        else if (line == "set_powerstat 1")
        {
            setPowerOn(rc);
            response = status(rc);
        }
        else {
            response = status(RIG_ENIMPL);
        }

        if (!socket || m_clientConnection != socket.data()) {
            break;
        }

        socket->write(response);

        if (closeSession)
        {
            socket->disconnectFromHost();
            break;
        }
    }
}

bool RigCtlServerWorker::setFrequency(double targetFrequency, rig_errcode_e& rigCtlRC)
{
    SWGSDRangel::SWGDeviceSettings deviceSettingsResponse;
    SWGSDRangel::SWGErrorResponse errorResponse;
    int httpRC;

    // Get current device center frequency
    httpRC = m_webAPIAdapterInterface->devicesetDeviceSettingsGet(
        m_settings.m_deviceIndex,
        deviceSettingsResponse,
        errorResponse
    );

    if (httpRC/100 != 2)
    {
        qWarning("RigCtlServerWorker::setFrequency: get device frequency error %d: %s",
            httpRC, qPrintable(*errorResponse.getMessage()));
        rigCtlRC = RIG_EINVAL;
        return false;
    }

    std::unique_ptr<QJsonObject> jsonObj(deviceSettingsResponse.asJsonObject());
    double freq;

    if (WebAPIUtils::getSubObjectDouble(*jsonObj, "centerFrequency", freq))
    {
        bool outOfRange = std::abs(freq - targetFrequency) > m_settings.m_maxFrequencyOffset;

        if (outOfRange && m_hamlibRxSession)
        {
            rigCtlRC = RIG_ERJCTED;
            return false;
        }


        if (outOfRange)
        {
            // Update centerFrequency
            WebAPIUtils::setSubObjectDouble(*jsonObj, "centerFrequency", targetFrequency);
            QStringList deviceSettingsKeys;
            deviceSettingsKeys.append("centerFrequency");
            deviceSettingsResponse.init();
            deviceSettingsResponse.fromJsonObject(*jsonObj);
            SWGSDRangel::SWGErrorResponse errorResponse2;

            httpRC = m_webAPIAdapterInterface->devicesetDeviceSettingsPutPatch(
                m_settings.m_deviceIndex,
                false, // PATCH
                deviceSettingsKeys,
                deviceSettingsResponse,
                errorResponse2
            );

            if (httpRC/100 == 2)
            {
                qDebug("RigCtlServerWorker::setFrequency: set device frequency %f OK", targetFrequency);
            }
            else
            {
                qWarning("RigCtlServerWorker::setFrequency: set device frequency error %d: %s",
                    httpRC, qPrintable(*errorResponse2.getMessage()));
                rigCtlRC = RIG_EINVAL;
                return false;
            }
        }

        // Update inputFrequencyOffset (offet if in range else zero)
        float targetOffset = outOfRange ?  0 : targetFrequency - freq;
        SWGSDRangel::SWGChannelSettings channelSettingsResponse;
        // Get channel settings containing inputFrequencyOffset, so we can patch it
        httpRC = m_webAPIAdapterInterface->devicesetChannelSettingsGet(
            m_settings.m_deviceIndex,
            m_settings.m_channelIndex,
            channelSettingsResponse,
            errorResponse
        );

        if (httpRC/100 != 2)
        {
            qWarning("RigCtlServerWorker::setFrequency: get channel offset frequency error %d: %s",
                httpRC, qPrintable(*errorResponse.getMessage()));
            rigCtlRC = RIG_EINVAL;
            return false;
        }

        jsonObj.reset(channelSettingsResponse.asJsonObject());

        if (WebAPIUtils::setSubObjectDouble(*jsonObj, "inputFrequencyOffset", targetOffset))
        {
            QStringList channelSettingsKeys;
            channelSettingsKeys.append("inputFrequencyOffset");
            channelSettingsResponse.init();
            channelSettingsResponse.fromJsonObject(*jsonObj);

            httpRC = m_webAPIAdapterInterface->devicesetChannelSettingsPutPatch(
                m_settings.m_deviceIndex,
                m_settings.m_channelIndex,
                false, // PATCH
                channelSettingsKeys,
                channelSettingsResponse,
                errorResponse
            );

            if (httpRC/100 == 2)
            {
                qDebug("RigCtlServerWorker::setFrequency: set channel offset frequency %f OK", targetOffset);
            }
            else
            {
                qWarning("RigCtlServerWorker::setFrequency: set channel frequency offset error %d: %s",
                    httpRC, qPrintable(*errorResponse.getMessage()));
                rigCtlRC = RIG_EINVAL;
                return false;
            }
        }
        else
        {
            qWarning("RigCtlServerWorker::setFrequency: No inputFrequencyOffset key in channel settings");
            rigCtlRC = RIG_ENIMPL;
            return false;
        }
    }
    else
    {
        qWarning("RigCtlServerWorker::setFrequency: no centerFrequency key in device settings");
        rigCtlRC = RIG_ENIMPL;
        return false;
    }

    rigCtlRC = RIG_OK; // return OK
    return true;
}

bool RigCtlServerWorker::getFrequency(double& frequency, rig_errcode_e& rigCtlRC)
{
    SWGSDRangel::SWGDeviceSettings deviceSettingsResponse;
    SWGSDRangel::SWGErrorResponse errorResponse;
    int httpRC;

    // Get current device center frequency
    httpRC = m_webAPIAdapterInterface->devicesetDeviceSettingsGet(
        m_settings.m_deviceIndex,
        deviceSettingsResponse,
        errorResponse
    );

    if (httpRC/100 != 2)
    {
        qWarning("RigCtlServerWorker::getFrequency: get device frequency error %d: %s",
            httpRC, qPrintable(*errorResponse.getMessage()));
        rigCtlRC = RIG_EINVAL;
        return false;
    }

    std::unique_ptr<QJsonObject> jsonObj(deviceSettingsResponse.asJsonObject());
    double deviceFreq;

    if (WebAPIUtils::getSubObjectDouble(*jsonObj, "centerFrequency", deviceFreq))
    {
        SWGSDRangel::SWGChannelSettings channelSettingsResponse;
        // Get channel settings containing inputFrequencyOffset, so we can patch them
        httpRC = m_webAPIAdapterInterface->devicesetChannelSettingsGet(
            m_settings.m_deviceIndex,
            m_settings.m_channelIndex,
            channelSettingsResponse,
            errorResponse
        );

        if (httpRC/100 != 2)
        {
            qWarning("RigCtlServerWorker::setFrequency: get channel offset frequency error %d: %s",
                httpRC, qPrintable(*errorResponse.getMessage()));
            rigCtlRC = RIG_EINVAL;
            return false;
        }

        std::unique_ptr<QJsonObject> jsonObj2(channelSettingsResponse.asJsonObject());
        double channelOffset;

        if (WebAPIUtils::getSubObjectDouble(*jsonObj2, "inputFrequencyOffset", channelOffset))
        {
            frequency = deviceFreq + channelOffset;
        }
        else
        {
            qWarning("RigCtlServerWorker::setFrequency: No inputFrequencyOffset key in channel settings");
            rigCtlRC = RIG_ENIMPL;
            return false;
        }
    }
    else
    {
        qWarning("RigCtlServerWorker::setFrequency: no centerFrequency key in device settings");
        rigCtlRC = RIG_ENIMPL;
        return false;
    }

    rigCtlRC = RIG_OK;
    return true;
}

bool RigCtlServerWorker::changeModem(const char *newMode, const char *newModemId, int newModemBw, rig_errcode_e& rigCtlRC)
{
    SWGSDRangel::SWGDeviceSet deviceSetResponse;
    SWGSDRangel::SWGSuccessResponse successResponse;
    SWGSDRangel::SWGErrorResponse errorResponse;
    int httpRC;
    int nbChannels;
    int currentOffset;

    // get deviceset details to get the number of channel modems
    httpRC = m_webAPIAdapterInterface->devicesetGet(
        m_settings.m_deviceIndex,
        deviceSetResponse,
        errorResponse
    );

    if (httpRC/100 != 2) // error
    {
        qWarning("RigCtlServerWorker::changeModem: deevice set get information error %d: %s",
            httpRC, qPrintable(*errorResponse.getMessage()));
        rigCtlRC = RIG_EINVAL;
        return false;
    }

    std::unique_ptr<QJsonObject> deviceSetJson(deviceSetResponse.asJsonObject());

    if (!WebAPIUtils::getObjectInt(*deviceSetJson, "channelcount", nbChannels))
    {
        qWarning("RigCtlServerWorker::changeModem: no channelcount key in device set information");
        rigCtlRC = RIG_ENIMPL;
        return false;
    }

    QList<QJsonObject> channelObjects;

    if (!WebAPIUtils::getObjectObjects(*deviceSetJson, "channels", channelObjects))
    {
        qWarning("RigCtlServerWorker::changeModem: no channels key in device set information");
        rigCtlRC = RIG_ENIMPL;
        return false;
    }

    if (m_settings.m_channelIndex >= 0
        && m_settings.m_channelIndex < channelObjects.size())
    {
        const QJsonObject& channelInfo = channelObjects.at(m_settings.m_channelIndex);

        if (!WebAPIUtils::getObjectInt(channelInfo, "deltaFrequency", currentOffset))
        {
            qWarning("RigCtlServerWorker::changeModem: no deltaFrequency key in device set channel information");
            rigCtlRC = RIG_ENIMPL;
            return false;
        }
    }
    else
    {
        qWarning("RigCtlServerWorker::changeModem: channel not found in device set channels information");
        rigCtlRC = RIG_ENIMPL;
        return false;
    }


    // Keep an existing modem when its type already matches.
    // Recreating it would discard audio routing and other settings.
    {
        SWGSDRangel::SWGChannelSettings currentSettings;
        SWGSDRangel::SWGErrorResponse currentError;

        httpRC = m_webAPIAdapterInterface->devicesetChannelSettingsGet(
            m_settings.m_deviceIndex,
            m_settings.m_channelIndex,
            currentSettings,
            currentError
        );

        if (httpRC/100 != 2)
        {
            rigCtlRC = RIG_EINVAL;
            return false;
        }

        std::unique_ptr<QJsonObject> currentJson(currentSettings.asJsonObject());
        QString currentType;

        if (!WebAPIUtils::getObjectString(
                *currentJson, "channelType", currentType))
        {
            rigCtlRC = RIG_ENIMPL;
            return false;
        }

        if (currentType == QString(newModemId))
        {
            QStringList keys;
            double currentBw = 0.0;

            if (currentType == "SSBDemod")
            {
                double currentLow = 0.0;

                if (!WebAPIUtils::getSubObjectDouble(
                        *currentJson, "rfBandwidth", currentBw)
                    || !WebAPIUtils::getSubObjectDouble(
                        *currentJson, "lowCutoff", currentLow))
                {
                    rigCtlRC = RIG_ENIMPL;
                    return false;
                }

                const bool lsbMode = !strncmp(newMode, "LSB", 3);

                const double width = newModemBw > 0
                    ? newModemBw
                    : std::abs(currentBw);

                const double low = std::abs(currentLow);

                if (width <= low)
                {
                    rigCtlRC = RIG_EINVAL;
                    return false;
                }

                WebAPIUtils::setSubObjectDouble(
                    *currentJson, "rfBandwidth",
                    lsbMode ? -width : width);

                WebAPIUtils::setSubObjectDouble(
                    *currentJson, "lowCutoff",
                    lsbMode ? -low : low);

                keys.append("rfBandwidth");
                keys.append("lowCutoff");

                // USB/LSB requests explicitly select single sideband.
                if (WebAPIUtils::setSubObjectDouble(
                        *currentJson, "dsb", 0))
                {
                    keys.append("dsb");
                }
            }
            else if (newModemBw > 0)
            {
                if (!WebAPIUtils::setSubObjectDouble(
                        *currentJson,
                        "rfBandwidth",
                        newModemBw))
                {
                    rigCtlRC = RIG_ENIMPL;
                    return false;
                }

                keys.append("rfBandwidth");
            }

            if (keys.isEmpty())
            {
                rigCtlRC = RIG_OK;
                return true;
            }

            SWGSDRangel::SWGChannelSettings update;
            update.init();
            update.fromJsonObject(*currentJson);
            currentJson.reset();

            httpRC = m_webAPIAdapterInterface
                ->devicesetChannelSettingsPutPatch(
                    m_settings.m_deviceIndex,
                    m_settings.m_channelIndex,
                    false,
                    keys,
                    update,
                    currentError
                );

            if (httpRC/100 != 2)
            {
                rigCtlRC = RIG_EINVAL;
                return false;
            }

            qDebug() << "RigCtlServerWorker::changeModem:"
                     << "existing modem preserved"
                     << currentType;

            rigCtlRC = RIG_OK;
            return true;
        }

    }

    // delete current modem
    httpRC = m_webAPIAdapterInterface->devicesetChannelDelete(
        m_settings.m_deviceIndex,
        m_settings.m_channelIndex,
        successResponse,
        errorResponse
    );

    if (httpRC/100 != 2) // error
    {
        qWarning("RigCtlServerWorker::changeModem: delete channel error %d: %s",
            httpRC, qPrintable(*errorResponse.getMessage()));
        rigCtlRC = RIG_EINVAL;
        return false;
    }

    // create new modem
    SWGSDRangel::SWGChannelSettings query;
    QString newModemIdStr(newModemId);
    bool lsb = !strncmp(newMode, "LSB", 3);
    query.init();
    query.setChannelType(new QString(newModemIdStr));
    query.setDirection(0);

    httpRC = m_webAPIAdapterInterface->devicesetChannelPost(
        m_settings.m_deviceIndex,
        query,
        successResponse,
        errorResponse
    );

    if (httpRC/100 != 2)
    {
        qWarning("RigCtlServerWorker::changeModem: create channel error %d: %s",
            httpRC, qPrintable(*errorResponse.getMessage()));
        rigCtlRC = RIG_EINVAL;
        return false;
    }

    // wait for channel switchover
    QEventLoop loop;
    QTimer *timer = new QTimer(this);
    connect(timer, SIGNAL(timeout()), &loop, SLOT(quit()));
    timer->start(200);
    loop.exec();
    delete timer;

    // when a new channel is created it is put last in the list
    qDebug("RigCtlServerWorker::changeModem: created %s at %d", newModemId, nbChannels-1);

    if (m_msgQueueToFeature)
    {
        RigCtlServerSettings::MsgChannelIndexChange *msg = RigCtlServerSettings::MsgChannelIndexChange::create(nbChannels-1);
        m_msgQueueToFeature->push(msg);
    }

    SWGSDRangel::SWGChannelSettings swgChannelSettings;
    QStringList channelSettingsKeys;
    channelSettingsKeys.append("inputFrequencyOffset");
    QString jsonSettingsStr = tr("\"inputFrequencyOffset\":%1").arg(currentOffset);

    if (lsb || (newModemBw >= 0))
    {
        int bw = lsb ? (newModemBw < 0 ? -3000 : -newModemBw) : newModemBw;
        channelSettingsKeys.append("rfBandwidth");
        jsonSettingsStr.append(tr(",\"rfBandwidth\":%2").arg(bw));
    }

    QString jsonStr = tr("{ \"channelType\": \"%1\", \"%2Settings\": {%3}}")
        .arg(QString(newModemId))
        .arg(QString(newModemId))
        .arg(jsonSettingsStr);
    swgChannelSettings.fromJson(jsonStr);

    httpRC = m_webAPIAdapterInterface->devicesetChannelSettingsPutPatch(
        m_settings.m_deviceIndex,
        nbChannels-1, // new index
        false, // PATCH
        channelSettingsKeys,
        swgChannelSettings,
        errorResponse
    );

    if (httpRC/100 != 2)
    {
        qWarning("RigCtlServerWorker::changeModem: set channel settings error %d: %s",
            httpRC, qPrintable(*errorResponse.getMessage()));
        rigCtlRC = RIG_EINVAL;
        return false;
    }

    rigCtlRC = RIG_OK;
    return true;
}

bool RigCtlServerWorker::getMode(const char **mode, double& passband, rig_errcode_e& rigCtlRC)
{
    SWGSDRangel::SWGChannelSettings channelSettingsResponse;
    SWGSDRangel::SWGErrorResponse errorResponse;
    int httpRC;

    // Get channel settings containing inputFrequencyOffset, so we can patch them
    httpRC = m_webAPIAdapterInterface->devicesetChannelSettingsGet(
        m_settings.m_deviceIndex,
        m_settings.m_channelIndex,
        channelSettingsResponse,
        errorResponse
    );

    if (httpRC/100 != 2)
    {
        qWarning("RigCtlServerWorker::getModem: get channel settings error %d: %s",
            httpRC, qPrintable(*errorResponse.getMessage()));
        rigCtlRC = RIG_EINVAL;
        return false;
    }

    std::unique_ptr<QJsonObject> jsonObj(channelSettingsResponse.asJsonObject());
    QString channelType;
    int i;

    if (!WebAPIUtils::getObjectString(*jsonObj, "channelType", channelType))
    {
        qWarning("RigCtlServerWorker::getModem: no channelType key in channel settings");
        rigCtlRC = RIG_ENIMPL;
        return false;
    }

    for (i = 0; m_modeMap[i].mode != nullptr; i++)
    {
        if (!channelType.compare(m_modeMap[i].modem))
        {
            *mode = m_modeMap[i].mode;
            break;
        }
    }

    if (!m_modeMap[i].mode)
    {
        qWarning("RigCtlServerWorker::getModem: channel type not implemented: %s", qPrintable(channelType));
        rigCtlRC = RIG_ENIMPL;
        return false;
    }


    if (WebAPIUtils::getSubObjectDouble(*jsonObj, "rfBandwidth", passband))
    {
        if (!channelType.compare("SSBDemod"))
        {
            if (passband < 0) { // LSB
                passband = -passband;
            } else { // USB
                *mode = m_modeMap[i+1].mode;
            }
        }
    }
    else
    {
        passband = -1;
    }

    rigCtlRC = RIG_OK;
    return true;
}

bool RigCtlServerWorker::setPowerOn(rig_errcode_e& rigCtlRC)
{
    SWGSDRangel::SWGDeviceState response;
    SWGSDRangel::SWGErrorResponse errorResponse;

    int httpRC = m_webAPIAdapterInterface->devicesetDeviceRunPost(
        m_settings.m_deviceIndex,
        response,
        errorResponse
    );

    if (httpRC/100 == 2)
    {
        qDebug("RigCtlServerWorker::setPowerOn: set device start OK");
        rigCtlRC = RIG_OK;
        return true;
    }
    else
    {
        qWarning("RigCtlServerWorker::setPowerOn: set device start error %d: %s",
            httpRC, qPrintable(*errorResponse.getMessage()));
        rigCtlRC = RIG_EINVAL;
        return false;
    }
}

bool RigCtlServerWorker::setPowerOff(rig_errcode_e& rigCtlRC)
{
    SWGSDRangel::SWGDeviceState response;
    SWGSDRangel::SWGErrorResponse errorResponse;

    int httpRC = m_webAPIAdapterInterface->devicesetDeviceRunDelete(
        m_settings.m_deviceIndex,
        response,
        errorResponse
    );

    if (httpRC/100 == 2)
    {
        qDebug("RigCtlServerWorker::setPowerOff: set device stop OK");
        rigCtlRC = RIG_OK;
        return true;
    }
    else
    {
        qWarning("RigCtlServerWorker::setPowerOff: set device stop error %d: %s",
            httpRC, qPrintable(*errorResponse.getMessage()));
        rigCtlRC = RIG_EINVAL;
        return false;
    }
}

bool RigCtlServerWorker::getPower(bool& power, rig_errcode_e& rigCtlRC)
{
    SWGSDRangel::SWGDeviceState response;
    SWGSDRangel::SWGErrorResponse errorResponse;

    int httpRC = m_webAPIAdapterInterface->devicesetDeviceRunGet(
        m_settings.m_deviceIndex,
        response,
        errorResponse
    );

    if (httpRC/100 != 2)
    {
        qWarning("RigCtlServerWorker::getPower: get device run state error %d: %s",
            httpRC, qPrintable(*errorResponse.getMessage()));
        rigCtlRC = RIG_EINVAL;
        return false;
    }

    std::unique_ptr<QJsonObject> jsonObj(response.asJsonObject());
    QString state;

    if (WebAPIUtils::getObjectString(*jsonObj, "state", state))
    {
        qDebug("RigCtlServerWorker::getPower: run state is %s", qPrintable(state));

        if (state.compare("running")) {
            power = false; // not equal
        } else {
            power = true;  // equal
        }
    }
    else
    {
        qWarning("RigCtlServerWorker::getPower: get device run state error %d: %s",
            httpRC, qPrintable(*errorResponse.getMessage()));
        rigCtlRC = RIG_EINVAL;
        return false;
    }

    rigCtlRC = RIG_OK;
    return true;
}

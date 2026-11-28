// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef INCLUDE_FT8UDPWEBAPI_H
#define INCLUDE_FT8UDPWEBAPI_H

#include <QString>
#include <QStringList>

#include "ft8demodsettings.h"
#include "SWGFT8DemodSettings.h"

namespace FT8UdpWebAPI
{

inline bool update(
    FT8DecodeUdpConfig& config,
    const QStringList& keys,
    SWGSDRangel::SWGFT8DemodSettings* model,
    QString& errorMessage)
{
    FT8DecodeUdpConfig candidate = config;

    if (!model)
    {
        errorMessage = QStringLiteral("Missing FT8 settings");
        return false;
    }

    if (keys.contains("udpExportEnabled")
        && !model->hasUdpExportEnabled())
    {
        errorMessage = QStringLiteral(
            "Missing or invalid udpExportEnabled");
        return false;
    }

    if (keys.contains("udpExportAddress")
        && !model->hasUdpExportAddress())
    {
        errorMessage = QStringLiteral(
            "Missing or invalid udpExportAddress");
        return false;
    }

    if (keys.contains("udpExportPort")
        && !model->hasUdpExportPort())
    {
        errorMessage = QStringLiteral(
            "Missing or invalid udpExportPort");
        return false;
    }

    if (keys.contains("udpExportInstanceName")
        && !model->hasUdpExportInstanceName())
    {
        errorMessage = QStringLiteral(
            "Missing or invalid udpExportInstanceName");
        return false;
    }

    if (keys.contains("udpExportCallsign")
        && !model->hasUdpExportCallsign())
    {
        errorMessage = QStringLiteral(
            "Missing or invalid udpExportCallsign");
        return false;
    }

    if (keys.contains("udpExportLocator")
        && !model->hasUdpExportLocator())
    {
        errorMessage = QStringLiteral(
            "Missing or invalid udpExportLocator");
        return false;
    }

    if (keys.contains("udpExportEnabled"))
    {
        const auto value = model->getUdpExportEnabled();

        if (value != 0 && value != 1)
        {
            errorMessage = QStringLiteral(
                "Invalid udpExportEnabled");
            return false;
        }

        candidate.enabled = value == 1;
    }

    if (keys.contains("udpExportPort"))
    {
        const auto value = model->getUdpExportPort();

        if (value < 1 || value > 65535)
        {
            errorMessage = QStringLiteral(
                "Invalid udpExportPort");
            return false;
        }

        candidate.port = static_cast<quint32>(value);
    }

    const auto updateText = [&keys, &errorMessage](
        const QString& key,
        const QString* value,
        QString& destination)
    {
        if (!keys.contains(key)) {
            return true;
        }

        if (!value)
        {
            errorMessage = QStringLiteral(
                "Missing value for %1").arg(key);

            return false;
        }

        destination = *value;

        return true;
    };

    if (!updateText(
            "udpExportAddress",
            model->getUdpExportAddress(),
            candidate.address)
        || !updateText(
            "udpExportInstanceName",
            model->getUdpExportInstanceName(),
            candidate.instanceName)
        || !updateText(
            "udpExportCallsign",
            model->getUdpExportCallsign(),
            candidate.callsign)
        || !updateText(
            "udpExportLocator",
            model->getUdpExportLocator(),
            candidate.locator))
    {
        return false;
    }

    if (!candidate.isValid())
    {
        errorMessage = QStringLiteral(
            "Invalid FT8 UDP export configuration");

        return false;
    }

    config = candidate;

    return true;
}

inline void format(
    SWGSDRangel::SWGFT8DemodSettings* model,
    const FT8DecodeUdpConfig& config)
{
    model->setUdpExportEnabled(
        config.enabled ? 1 : 0);

    model->setUdpExportPort(
        static_cast<qint32>(config.port));

    model->setUdpExportAddress(
        new QString(config.address));

    model->setUdpExportInstanceName(
        new QString(config.instanceName));

    model->setUdpExportCallsign(
        new QString(config.callsign));

    model->setUdpExportLocator(
        new QString(config.locator));
}

} // namespace FT8UdpWebAPI

#endif // INCLUDE_FT8UDPWEBAPI_H

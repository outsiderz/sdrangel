///////////////////////////////////////////////////////////////////////////////////
// Copyright (C) 2012 maintech GmbH, Otto-Hahn-Str. 15, 97204 Hoechberg, Germany //
// written by Christian Daniel                                                   //
// Copyright (C) 2015-2020, 2023 Edouard Griffiths, F4EXB <f4exb06@gmail.com>    //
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

#include "SWGChannelSettings.h"
#include "ft8demod.h"
#include "ft8demodwebapiadapter.h"
#include "ft8udpwebapi.h"

FT8DemodWebAPIAdapter::FT8DemodWebAPIAdapter()
{}

FT8DemodWebAPIAdapter::~FT8DemodWebAPIAdapter()
{}

int FT8DemodWebAPIAdapter::webapiSettingsGet(
        SWGSDRangel::SWGChannelSettings& response,
        QString& errorMessage)
{
    (void) errorMessage;
    response.setFt8DemodSettings(new SWGSDRangel::SWGFT8DemodSettings());
    response.getFt8DemodSettings()->init();
    FT8Demod::webapiFormatChannelSettings(response, m_settings);

    return 200;
}

int FT8DemodWebAPIAdapter::webapiSettingsPutPatch(
        bool force,
        const QStringList& channelSettingsKeys,
        SWGSDRangel::SWGChannelSettings& response,
        QString& errorMessage)
{
    if (channelSettingsKeys.contains("filterIndex"))
    {
        const auto filterIndex = response.getFt8DemodSettings()->getFilterIndex();

        if (filterIndex < 0 || static_cast<std::size_t>(filterIndex) >= m_settings.m_filterBank.size())
        {
            errorMessage = QString("Invalid filterIndex: %1 (filter bank size: %2)")
                .arg(filterIndex)
                .arg(static_cast<qulonglong>(m_settings.m_filterBank.size()));
            return 400;
        }
    }

    FT8DecodeUdpConfig udpConfig =
        force ? FT8DecodeUdpConfig{} : m_settings.m_udpExport;

    if (!FT8UdpWebAPI::update(
            udpConfig,
            channelSettingsKeys,
            response.getFt8DemodSettings(),
            errorMessage))
    {
        return 400;
    }

    FT8Demod::webapiUpdateChannelSettings(m_settings, channelSettingsKeys, response);

    m_settings.m_udpExport = udpConfig;

    return 200;
}

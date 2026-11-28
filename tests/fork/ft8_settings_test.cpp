// SPDX-License-Identifier: GPL-3.0-or-later
#include "ft8demodsettings.h"
#include "ft8udpwebapi.h"
#include "util/simpleserializer.h"
#include <QCoreApplication>
#include <iostream>
#include <stdexcept>

static void require(bool ok, const char* message)
{
    if (!ok) throw std::runtime_error(message);
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    try {
        FT8DemodSettings settings;
        const FT8DecodeUdpConfig defaults;
        require(settings.m_udpExport == defaults, "initial defaults");
        auto& config = settings.m_udpExport;
        config.enabled = true;
        config.address = "192.0.2.1";
        config.port = 65535;
        config.instanceName = "test";
        config.callsign = "N0CALL";
        config.locator = "AA00";
        const auto original = config;
        FT8DemodSettings restored;
        require(restored.deserialize(settings.serialize()), "deserialize");
        require(restored.m_udpExport == original, "round trip");
        SimpleSerializer legacy(1);
        legacy.writeS32(1, 1234);
        require(restored.deserialize(legacy.final()), "legacy deserialize");
        require(restored.m_udpExport == defaults, "legacy UDP defaults");
        require(restored.m_inputFrequencyOffset == 1234, "legacy offset");
        SimpleSerializer invalid(1);
        invalid.writeBool(35, true);
        invalid.writeU32(37, 65536);
        require(restored.deserialize(invalid.final()), "invalid UDP settings blob");
        require(restored.m_udpExport == defaults, "invalid UDP fallback");
        restored.m_udpExport = original;
        require(!restored.deserialize(QByteArray()), "empty blob rejected");
        require(restored.m_udpExport == defaults, "corrupt blob fallback");
        SWGSDRangel::SWGFT8DemodSettings model;
        QString error;
        model.setUdpExportPort(2238);
        require(FT8UdpWebAPI::update(config, {"udpExportPort"}, &model, error), "partial update");
        auto expected = original;
        expected.port = 2238;
        require(config == expected, "partial update preserves fields");
        for (int port : {0, -1, 65536}) {
            model.setUdpExportPort(port);
            model.setUdpExportEnabled(0);
            require(!FT8UdpWebAPI::update(config, {"udpExportEnabled", "udpExportPort"}, &model, error), "invalid port accepted");
            require(config == expected, "invalid patch changed config");
        }
        model.setUdpExportEnabled(2);
        require(!FT8UdpWebAPI::update(config, {"udpExportEnabled"}, &model, error), "invalid enabled accepted");
        require(config == expected, "invalid enabled changed config");
        require(!FT8UdpWebAPI::update(config, {"udpExportPort"}, nullptr, error), "null model accepted");
        require(config == expected, "null model changed config");
        std::cout << "PASS FT8 settings persistence and atomic update\n";
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << "\n";
        return 1;
    }
    return 0;
}

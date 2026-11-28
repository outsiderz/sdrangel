# SPDX-License-Identifier: GPL-3.0-or-later

from pathlib import Path
import sys

p = Path(sys.argv[1])
s = p.read_text()

fields = [
    ("udpExportEnabled", "udp_export_enabled", "UdpExportEnabled", "qint32"),
    ("udpExportAddress", "udp_export_address", "UdpExportAddress", "QString"),
    ("udpExportPort", "udp_export_port", "UdpExportPort", "qint32"),
    ("udpExportInstanceName", "udp_export_instance_name", "UdpExportInstanceName", "QString"),
    ("udpExportCallsign", "udp_export_callsign", "UdpExportCallsign", "QString"),
    ("udpExportLocator", "udp_export_locator", "UdpExportLocator", "QString"),
]

def replace_once(old, new):
    global s

    count = s.count(old)

    assert count == 1, (
        f"Unexpected match count {count}: {old}"
    )

    s = s.replace(old, new, 1)

for key, member, accessor, typ in fields:

    flag = f"m_{member}_isSet"
    complex_type = "QString" if typ == "QString" else ""

    old = (
        f'    ::SWGSDRangel::setValue(&{member}, '
        f'pJson["{key}"], "{typ}", "{complex_type}");'
    )

    if typ == "QString":

        new = (
            f'    {flag} = false;\n'
            f'    if (pJson.value("{key}").isString()) {{\n'
            f'        set{accessor}(new QString('
            f'pJson.value("{key}").toString()));\n'
            f'    }}'
        )

    else:

        new = (
            f'    {flag} = false;\n'
            f'    if (pJson.value("{key}").isDouble()) {{\n'
            f'        const QJsonValue value = pJson.value("{key}");\n'
            f'        const int parsed = value.toInt(-1);\n'
            f'        if (value.toDouble() == double(parsed)) {{\n'
            f'            set{accessor}(parsed);\n'
            f'        }}\n'
            f'    }}'
        )

    replace_once(old, new)

    if typ == "QString":

        replace_once(
            f'if({member} != nullptr && '
            f'*{member} != QString("")){{',
            f'if({flag} && {member} != nullptr){{'
        )

        replace_once(
            f'if({member} && *{member} != QString("")){{',
            f'if({flag}){{'
        )

        old = (
            f'SWGFT8DemodSettings::set{accessor}'
            f'(QString* {member}) {{\n'
            f'    this->{member} = {member};'
        )

        new = (
            f'SWGFT8DemodSettings::set{accessor}'
            f'(QString* {member}) {{\n'
            f'    if (this->{member} != {member}) {{\n'
            f'        delete this->{member};\n'
            f'        this->{member} = {member};\n'
            f'    }}'
        )

        replace_once(old, new)

    print("[PASS]", key)

p.write_text(s)

print("[OK] FT8 UDP model postprocessed")

# SPDX-License-Identifier: GPL-3.0-or-later

from pathlib import Path
import sys

root = Path(sys.argv[1])

hp = root / "SWGFT8DemodSettings.h"
cp = root / "SWGFT8DemodSettings.cpp"

h = hp.read_text()
c = cp.read_text()

fields = [
    ("Enabled", "udp_export_enabled", "qint32"),
    ("Address", "udp_export_address", "QString"),
    ("Port", "udp_export_port", "qint32"),
    ("InstanceName", "udp_export_instance_name", "QString"),
    ("Callsign", "udp_export_callsign", "QString"),
    ("Locator", "udp_export_locator", "QString"),
]

def once(s, old, new):
    assert s.count(old) == 1, (
        old, s.count(old)
    )

    return s.replace(old, new, 1)

for accessor, member, typ in fields:

    flag = f"m_{member}_isSet"

    setter_type = (
        "QString*" if typ == "QString"
        else "qint32"
    )

    anchor = (
        f"    void setUdpExport{accessor}"
        f"({setter_type} {member});"
    )

    h = once(
        h,
        anchor,
        anchor
        + "\n"
        + f"    bool hasUdpExport{accessor}() const "
        + "{ return "
        + flag
        + "; }"
    )

    anchor = (
        f"    {flag} = false;\n"
        f'    if (pJson.value("udpExport{accessor}")'
    )

    if typ == "QString":

        reset = (
            f"    delete {member};\n"
            f"    {member} = nullptr;\n"
        )

    else:

        reset = (
            f"    {member} = -1;\n"
        )

    c = once(
        c,
        anchor,
        reset + anchor
    )

    if typ == "QString":

        anchor = (
            f"    this->{flag} = true;"
        )

        replacement = (
            f"    this->{flag} = "
            f"(this->{member} != nullptr);"
        )

        c = once(c, anchor, replacement)

    print("[PASS] Hardened udpExport" + accessor)

hp.write_text(h)
# Remove trailing whitespace from UDP-specific
# generated cleanup and JSON parsing blocks.
lines = c.splitlines(keepends=True)

for i, line in enumerate(lines):
    if "if(udp_export_" in line:
        lines[i] = line.rstrip() + "\n"

    elif (
        not line.strip()
        and i + 1 < len(lines)
        and (
            lines[i + 1].lstrip().startswith("udp_export_")
            or lines[i + 1].lstrip().startswith("delete udp_export_")
        )
    ):
        lines[i] = "\n"

c = "".join(lines)

cp.write_text(c)

print("[OK] Model presence hardening completed")

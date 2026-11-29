%global debug_package %{nil}
Name: sdrangel-pskreporter
Version: 8.2.0
Release: 2%{?dist}
Summary: SDRangel with FT4 and FT8 reporting
License: GPL-3.0-or-later
ExclusiveArch: x86_64
%description
SDRangel receiver, server and plugins with FT4 and FT8 reporting support.
%install
mkdir -p %{buildroot}/opt %{buildroot}/usr/bin
cp -a /opt/sdrangel-pskreporter %{buildroot}/opt/
ln -s /opt/sdrangel-pskreporter/bin/sdrangel %{buildroot}/usr/bin/sdrangel-pskreporter
%files
/opt/sdrangel-pskreporter
/usr/bin/sdrangel-pskreporter

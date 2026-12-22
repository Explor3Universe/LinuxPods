# SPDX-License-Identifier: GPL-3.0-or-later

Name:           linuxpods
Version:        1.1.0
Release:        1%{?dist}
Summary:        AirPods battery monitor and control daemon

License:        GPL-3.0-or-later
URL:            https://github.com/Explor3Universe/LinuxPods
# Reproduce from the checksum-pinned upstream tag with:
# python3 linuxpods-prepare-source.py 1.1.0
# See linuxpods-source-notes.md for the complete exclusion list.
Source0:        %{url}/releases/download/v%{version}/%{name}-%{version}-fedora.tar.gz
Source1:        %{name}-prepare-source.py
Source2:        %{name}-source-notes.md
Source3:        %{name}-smoke-test.py

BuildRequires:  cmake >= 3.16
BuildRequires:  gcc-c++
BuildRequires:  cmake(Qt6Core)
BuildRequires:  cmake(Qt6Bluetooth)
BuildRequires:  cmake(Qt6DBus)
BuildRequires:  cmake(Qt6Network)
BuildRequires:  pkgconfig(openssl)
BuildRequires:  pkgconfig(libpulse)
BuildRequires:  systemd-rpm-macros
BuildRequires:  python3
BuildRequires:  dbus-daemon
BuildRequires:  glib2

Requires:       bluez
Requires:       dbus-common
# The Plasma 6 widget is the graphical front end; pull it in on Plasma only.
Recommends:     (%{name}-plasmoid if plasma-workspace)

%description
LinuxPods is a native Linux backend for Apple AirPods that exposes
battery, noise control, ear detection and related features through a
session D-Bus interface, using the reverse-engineered Apple Accessory
Protocol (AAP) over Bluetooth L2CAP.

This package ships the headless daemon (linuxpods-daemon), its user
service, the D-Bus session activation file, and the linuxpods
command-line client. On KDE Plasma the companion widget package is
installed along with it.

Features:
  * Battery status (left earbud, right earbud, case, headset), also while
    the AirPods are not connected
  * Active Noise Cancellation, Transparency, Adaptive modes
  * Ear detection with auto pause/play
  * Conversational Awareness
  * D-Bus API for scripting and integration
  * Command-line control tool (linuxpods)

%package        plasmoid
Summary:        KDE Plasma 6 widget for LinuxPods
BuildArch:      noarch
# A noarch widget must not require the build machine's architecture.
Requires:       %{name} = %{version}-%{release}
Requires:       plasma-workspace
Requires:       plasma5support
Requires:       /usr/bin/gdbus

%description    plasmoid
Native KDE Plasma 6 widget for LinuxPods, for a panel or the system
tray. Its icon shows the battery level, and a popup provides battery
percentages, noise control, feature toggles and settings. Communicates
with linuxpods-daemon over D-Bus.

Add it from the Plasma widget list, or enable it in the system tray
settings; it is not added automatically.

%prep
%autosetup -n LinuxPods-%{version}
cp -p %{SOURCE2} .

%conf
pushd src
%cmake -DLINUXPODS_BUILD_GUI=OFF
popd

%build
pushd src
%cmake_build
popd

%install
pushd src
%cmake_install
popd
install -Dpm 0644 data/man/linuxpods-daemon.1 %{buildroot}%{_mandir}/man1/linuxpods-daemon.1
install -Dpm 0644 data/man/linuxpods.1        %{buildroot}%{_mandir}/man1/linuxpods.1

%check
dbus-run-session -- %{__python3} %{SOURCE3} %{buildroot}%{_bindir}

%post
%systemd_user_post linuxpods-daemon.service

%preun
%systemd_user_preun linuxpods-daemon.service

%postun
%systemd_user_postun_with_restart linuxpods-daemon.service

%files
%license LICENSE
%doc README.md linuxpods-source-notes.md
%{_bindir}/linuxpods-daemon
%{_bindir}/linuxpods
%{_mandir}/man1/linuxpods-daemon.1*
%{_mandir}/man1/linuxpods.1*
%{_datadir}/dbus-1/services/io.github.Explor3Universe.LinuxPods.service
%{_userunitdir}/linuxpods-daemon.service

%files plasmoid
%license LICENSE
%doc README.md linuxpods-source-notes.md
%{_datadir}/plasma/plasmoids/io.github.Explor3Universe.LinuxPods/

%changelog
* Tue Dec 22 2026 Nikita Sizikov <nixs.code@gmail.com> - 1.1.0-1
- Update to 1.1.0
- Show the battery of AirPods that are not connected, in the widget, in
  "linuxpods status" and over D-Bus
- New design of the Plasma widget
- Fix noise control changes that got lost when switching back and forth
  quickly

* Wed Dec 02 2026 Nikita Sizikov <nixs.code@gmail.com> - 1.0.5-1
- Update to 1.0.5: daemon reliability fixes, a battery bar on the widget
  icon, "linuxpods status" and meaningful command-line exit codes
- Fix the widget making plasmashell slower the longer it ran
- The widget no longer shows the Conversational Awareness, Hearing Aid
  and Cross-device switches
- Drop both patches, merged upstream
- Recommend the Plasma widget when Plasma is installed
- The widget is no longer added to the system tray automatically

* Wed Oct 07 2026 Nikita Sizikov <nixs.code@gmail.com> - 1.0.2-5
- Prepare reproducible Fedora sources before SRPM creation (rhbz#2456922)
- Include the checksum-pinned repacking script and source/license notes
- Keep the noarch widget dependency fully versioned without an ISA qualifier
- Require the widget's D-Bus client and Plasma compatibility module
- Correct command-line documentation and exercise the daemon on a private bus

* Wed Sep 16 2026 Nikita Sizikov <nixs.code@gmail.com> - 1.0.2-4
- Do not ship the standalone Qt GUI (rhbz#2456922, comment 38)
- Stop linking vendored QR-Code-generator into the daemon (GUI-only)
- Drop Apple product images, unused QR sources and design mockups in %%prep
- License: GPL-3.0-or-later

* Thu Apr 16 2026 Nikita Sizikov <nixs.code@gmail.com> - 1.0.2-3
- License tag: GPL-3.0-or-later AND MIT (bundled qr-code-generator is MIT)
- Plasmoid subpackage: drop %%{?_isa} from Requires (noarch can't depend
  on arch-specific, breaks multiarch installability)
- Add missing BuildRequires: cmake(Qt6Network) for QLocalSocket in CLI

* Thu Apr 16 2026 Nikita Sizikov <nixs.code@gmail.com> - 1.0.2-2
- Address Fedora reviewer feedback (rhbz#2456922, comment 20):
  - Source0 URL switched to canonical git-tag format per SourceURL
    guideline (archive/v%%{version}/ instead of archive/refs/tags/)
  - BuildRequires converted to cmake() and pkgconfig() virtual provides
  - %%build split into %%conf + %%build per Fedora CMake macro convention
  - Changelog author updated with contactable email, dropped %%{?dist}
  - Removed 90-linuxpods.preset — user presets are not allowed in
    individual packages per Fedora DefaultServices policy
  - Cleaned up section comments

* Wed Apr 15 2026 Nikita Sizikov <nixs.code@gmail.com> - 1.0.2-1
- Fix click-to-expand on the Plasma tray icon (rhbz#2456922, comment 17)
- Add Conversational Awareness controls to the CLI (ca:on / ca:off)

* Mon Apr 13 2026 Nikita Sizikov <nixs.code@gmail.com> - 1.0.1-1
- Fix CLI socket bug, rebrand to LinuxPods (rhbz#2456922, comment 11)

* Sat Apr 11 2026 Nikita Sizikov <nixs.code@gmail.com> - 1.0.0-1
- First tagged upstream release, fix upstream URL (rhbz#2456922)

* Fri Apr 10 2026 Nikita Sizikov <nixs.code@gmail.com> - 0.2.0-2
- Address initial Fedora review feedback (rhbz#2456922)

* Thu Apr 09 2026 Nikita Sizikov <nixs.code@gmail.com> - 0.2.0-1
- Initial package

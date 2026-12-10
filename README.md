<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

<h1 align="center">
  <img src="docs/banner.png" alt="LinuxPods: native AirPods support for Linux and KDE Plasma">
</h1>

Native AirPods integration for Linux. Battery monitoring, noise control, ear detection, and more — as a native KDE Plasma 6 system tray widget.

Built on the reverse-engineered Apple Accessory Protocol (AAP) over L2CAP.
The backend derives from [LibrePods](https://github.com/kavishdevar/librepods).

## Features

- Battery status (left, right, case, AirPods Max headset)
- Noise control: ANC / Transparency / Adaptive / Off
- Ear detection with auto-pause/play
- Conversational Awareness
- One Bud ANC mode
- Native KDE Plasma 6 widget for the panel or system tray
- D-Bus API for scripting and integration
- CLI tool (`linuxpods`)

Tested on **AirPods Pro 2 USB-C (2024)**, Fedora 44 + KDE Plasma 6 + Wayland.

## Install

Fedora 44 and newer:

```bash
sudo dnf install linuxpods
```

On KDE Plasma the widget (`linuxpods-plasmoid`) is installed along with it.
To install both packages explicitly:

```bash
sudo dnf install linuxpods linuxpods-plasmoid
```

Pair the AirPods in the Bluetooth settings, then add the *LinuxPods* widget to
a panel or enable it in the system tray settings.

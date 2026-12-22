<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

<h1 align="center">
  <img src="docs/banner.png" alt="LinuxPods: native AirPods support for Linux and KDE Plasma">
</h1>

Native AirPods integration for Linux. Battery monitoring, noise control, ear detection, and more — as a native KDE Plasma 6 system tray widget.

Built on the reverse-engineered Apple Accessory Protocol (AAP) over L2CAP.
The backend derives from [LibrePods](https://github.com/kavishdevar/librepods).

![The widget with AirPods in the case, connected, and playing from a phone](docs/screenshots/overview.webp)

## Features

- Battery status (left, right, case, AirPods Max headset)
- Battery without a connection: while the AirPods play from your phone or lie in the open case
- Noise control: ANC / Transparency / Adaptive / Off
- Ear detection with auto-pause/play
- Conversational Awareness
- One Bud ANC mode
- Native KDE Plasma 6 widget for the panel or system tray
- D-Bus API for scripting and integration
- CLI tool (`linuxpods`)

![Connected, adaptive noise control, one bud in the case, both in the case, playing from a phone, running low](docs/screenshots/states.webp)

The widget follows your Plasma theme, dark or light:

![The widget in a dark and a light theme](docs/screenshots/themes.webp)

The screenshots show the `main` branch. The new widget and the battery without a
connection are not in the Fedora package yet; they will come with the next release.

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

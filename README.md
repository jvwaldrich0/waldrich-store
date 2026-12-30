<div align="center">

<img src="data/icon.svg" alt="" width="96">

# Waldrich Store

**Apps, packages and updates for Arch Linux, with everything that will change shown before it does. For KDE Plasma 6, in dark and light glass.**

![KDE Plasma 6](https://img.shields.io/badge/KDE_Plasma-6-1D99F3?logo=kde&logoColor=white)
![Qt 6](https://img.shields.io/badge/Qt-6-41CD52?logo=qt&logoColor=white)
![Arch Linux](https://img.shields.io/badge/Arch_Linux-1793D1?logo=archlinux&logoColor=white)
[![GPL-3.0-or-later](https://img.shields.io/badge/license-GPL--3.0--or--later-green)](LICENSE)

<img src="docs/dark.webp" alt="The page of a painting app, with the two sources that have it and its pictures, in dark glass" width="860">
<img src="docs/light.webp" alt="All that an update of the system will change, shown before it starts, in light glass" width="860">

</div>

Made to sit next to [Vitro](https://github.com/jvwaldrich0/vitro). It works with any Plasma theme, and follows your colors and accent. The apps and the computer in the pictures are invented.

- **One entry per app**, also when both Arch and Flathub have it. You choose the source on its page.
- **Search while you type**, over apps and all packages.
- **[Everything that will change](#before-anything-changes)** comes first: new, updated, replaced and removed packages, sizes, choices, and what a Flatpak app may newly do.
- **[A change that started ends well](#once-it-started)**, even when the window closes, the app crashes or you log out.
- **Firmware** of your devices, through fwupd.
- **The [AUR](#the-aur)** is shown as what it is: scripts of strangers.
- **[Few notices](#updates)**: one for all updates, once a week at most.
- **Any width**: a narrow window has everything too.

## Before anything changes

You see the whole list, and nothing starts before you say yes to it. If the list isn't the same any more at that moment, because a source changed or somebody used `pacman`, nothing happens and you see the new one. That is checked by a fingerprint of the whole list, with the checksum of each package, and once more by the part that does the work.

What it says out loud:

| | |
|---|---|
| **Arch** | What `IgnorePkg` holds back, optional extras and who can provide something, to choose from. That the computer has to restart (kernel, systemd, graphics driver and others). News of Arch Linux since your last update: the ones that ask for work by hand have to be read first. Afterwards, new `.pacnew` files. |
| **Flatpak** | What the app may do, what an update newly allows, the runtimes that come with it, and that an app isn't developed any more |
| **Firmware** | What the device needs: power, a restart. One at a time, never with "update everything". |

What it refuses:

- **Updating only a part of Arch.** If something has to be installed and updates are waiting, all of it is updated, and you see that before.
- Removing what the system needs to start, the last kernel, or what `HoldPkg` names.
- Packages without a valid signature, as `pacman.conf` demands it. Keys aren't imported by a click.
- Taking away the lock of `pacman`. It says who holds it, or that it was left behind and what to type.

## Once it started

- **All is downloaded first**, while everything still is as it was. Until then you can stop, and nothing has changed.
- **Then it doesn't stop halfway.** Packages are changed by a unit of the system, not by the window. It goes on when you close the window or log out, and the computer waits for it before it sleeps or turns off.
- **Honest at the end**: how many of the packages were changed, which files couldn't be written, which hook failed, with the log.
- **After a power cut** it says that a change was cut off and what to do.

## The part that runs as root

The window never runs as root. Changing the packages of Arch does need root, so a separate program without a window does that, `waldrich-store-engine`. It is started by polkit, with your password each time.

- It takes an action, names of packages and the fingerprint of the list you saw. Never a path, an address, an option or a command.
- It works out the list again from the databases of `pacman`, and does nothing if it isn't the same one.
- It uses libalpm, as `pacman` does, with your `pacman.conf`. New databases only come into place together with the packages, so a download that fails leaves nothing half updated behind.

Why not PackageKit, which Discover uses? It takes names, and works out what to do on its own afterwards, so nobody can promise that it does what was shown. And looking for updates with it changes the databases of `pacman`, after which installing one package by hand mixes old and new.

Without this part everything else works: looking, searching, updates, Flatpak and firmware, which have helpers of their own. To install it:

```sh
./install.sh --engine
```

## Updates

A small service of your user, `waldrich-stored`, looks for updates about once a day, at no fixed time. It uses a copy of the databases, like `checkupdates`, and doesn't look on battery or on a connection that is paid by use. In between it doesn't wake up.

- **One notice for all of them**, once a week at most, or once a day or month. Never twice for the same updates. *Preferences* turns it off.
- Nothing is ever installed, updated or removed by itself.
- While the window is closed, Plasma shows the progress of a change with its copies and downloads. With [Waldrich Island](https://github.com/jvwaldrich0/waldrich-island), it shows on the pill, and an addon has the number of updates and says when a restart is needed. It isn't needed.

If Discover is installed too, it has a notifier of its own.

## The AUR

Anybody can publish there, and nobody checks it. So it is only searched when you ask for it, and Waldrich Store builds nothing from it. It shows the script and what the last change to it was, and opens a terminal with [`paru`](https://github.com/Morganamilo/paru), which shows them again and asks. Without `paru` it still shows them.

## What it sends

- Lists come from the mirrors in your `pacman.conf` and from your Flatpak sources.
- Pictures are only read when you open the page of an app, and the page says from where.
- The AUR gets the words you search for, after a click. The news come from archlinux.org.
- No name, no number and no list of what you have. Descriptions are shown as text, without scripts or remote pictures, and a link says where it goes.

## How fast, how light

With the lists of Arch Linux (core, extra, multilib), software drawing, without a network:

| | Window | All drawn | Search, after the last letter | Memory |
|---|---|---|---|---|
| Waldrich Store | 0.12 s | 0.5 s | 0.1 to 0.2 s | 90 MB |
| Discover 6.7 | 0.24 s | 1.2 to 4.4 s | 0.1 to 0.2 s | 230 MB |

Discover ran without PackageKit there, so it had less to do than usual.


- A search over 4,400 entries takes about 1 ms, without drawing.
- The service takes 2 MB, and no processor at rest.

## Not here

Ratings and reviews, add-ons for Plasma (Discover has them), adding or removing sources, opening `.flatpakref` files or packages from the disk, importing keys, building from the AUR, downgrades, Snap, other systems than Arch Linux, and `XferCommand` of `pacman.conf` (libalpm downloads by itself).

## Install

You need Arch Linux, Qt 6.9 or later, KConfig and KWindowSystem 6, CMake and a C++20 compiler:

```sh
sudo pacman -S --needed base-devel git cmake qt6-declarative qt6-svg qt6-tools kconfig kwindowsystem flatpak fwupd
sudo pacman -S --needed archlinux-appstream-data   # names, icons and descriptions of the apps in the repositories
git clone https://github.com/jvwaldrich0/waldrich-store
cd waldrich-store
./install.sh
./install.sh --engine   # to change the packages of Arch too; asks for your password
```

The first installs for your user only, in `~/.local`, and starts the service. The second puts the part that runs as root in `/usr/local`, where only root may write. It doesn't become the default app for links or files. `./install.sh --remove` and `./install.sh --remove-engine` take them out, and keep your preferences.

It isn't a package, so nobody builds it again when an update brings a new version of libalpm or Qt that doesn't fit any more. It says so then: run both lines once more. `pacman` works in any case.

```sh
waldrich-store                           # the window
waldrich-store krita                     # search for it
waldrich-store --updates                 # what waits
systemctl --user status waldrich-store   # is the service running
```

## Keyboard

| Keys | |
|---|---|
| `Ctrl+1`, `Ctrl+2`, `Ctrl+3` | Discover apps, installed, updates |
| `Ctrl+F`, `Ctrl+K` | Search |
| `Tab`, arrows, `Enter` | Go through a page, open |
| `Alt+Left` | Back |
| `Ctrl+Enter` | Install, open or update this app; on the updates, all of them |
| `Delete` | Remove this app, after a question |
| `Ctrl+J` | What is being done now |
| `F5` | Look for updates |
| `Ctrl+,` | Preferences |
| `Escape` | Close, back |

## Status

Early, and developed on one machine: Arch Linux, Plasma 6.7, Qt 6.12, pacman 7.1. It hasn't changed a real computer yet, so begin with one small app.

- The part that runs as root was tried in a virtual machine with the real systemd, polkit, passwords, libalpm, Flatpak and fwupd, on small invented packages. There the service was killed, the session ended, the computer turned off, and the power cut while packages were changed.
- The tests make their own signed packages and sources in temporary folders. They cover an old list, a lock, a full disk, a missing network, files in the way, a failing hook, wrong signatures and two changes at once. Each protection was also taken out on purpose, to see that the tests notice. They pass in three locales, and with the address and undefined behaviour checks of the compiler.
- Tested on X11 and on Wayland (KWin), in virtual screens.
- Not tried: firmware of a real device (only the invented camera of fwupd), a real update of a big system, importing a key that is missing, a screen reader, a real graphics card.

The interface is in English, Portuguese and Spanish; the languages are in `i18n/`. To run the tests: `cmake --build build --target tst_arch tst_flatpak tst_catalog tst_service tst_window && ctest --test-dir build`. They show nothing, and don't touch your packages.

## License

[GPL-3.0-or-later](LICENSE). See [AUTHORS](AUTHORS).

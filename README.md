# RetroCD

**Virtual CD-ROM emulator for Windows 95, 98, ME and Windows NT 4.0.**

RetroCD mounts CD images from the hard disk and supports data discs, mixed-mode discs, CD audio (CD-DA), track indexes and copy protection information preserved in disc images.

[English plain-text manual](Readme_en.txt) | [Русская документация](Readme_ru.txt) | [Build instructions](BUILD.md) | [Changelog](CHANGELOG.md)

## System requirements

| Component | Requirement |
| --- | --- |
| Processor | 486-DX 50 MHz or faster |
| RAM | 8 MB or more |
| Operating system | Windows 95, 98, ME or NT 4.0 |
| DirectX | 5.0 or later |

- **Windows 95:** Microsoft USB Supplement for OSR2 (USBSUPP), containing `NTKERN.VXD` (`Windows\System\VMM32`).
- **Windows NT 4.0:** Service Pack 6.

## Supported image formats

- ISO
- CUE / BIN
- CCD / IMG / SUB
- NRG
- MDS / MDF
- MDX

## Supported copy protection systems

- SafeDisc
- SecuROM
- StarForce v1.x and v2.x

## Installation

Run `Install.exe` to install the RetroCD driver. Use `RetroCDGui.exe` for the system tray interface or `RetroCD.exe` for command-line operation.

To uninstall the driver, run `Uninstall.exe`.

## RetroCD GUI

RetroCDGui runs in the system tray on Windows 95/98/ME and Windows NT 4.0. Its context menu allows you to:

- Create and remove virtual drives, with a specified drive letter.
- Mount and unmount disc images.
- Manage Autorun separately for each drive.
- Select the device for Audio CD playback.

## Command-line interface

| Command | Description |
| --- | --- |
| `RETROCD` | Display command help |
| `RETROCD HELP` or `-h` | Display command help |
| `RETROCD ADD [drive:]` or `-a [drive:]` | Create a virtual CD-ROM drive |
| `RETROCD REMOVE [drive:]` or `-r [drive:]` | Remove a virtual drive |
| `RETROCD MOUNT [drive:] <image>` or `-m [drive:] <image>` | Mount a disc image |
| `RETROCD UNMOUNT [drive:]`, `UMOUNT [drive:]` or `-u [drive:]` | Unmount a disc image |
| `RETROCD STATUS` | List drives and images |
| `RETROCD AUTORUN OFF [drive:]` | Disable Autorun |
| `RETROCD AUTORUN ON [drive:]` | Restore Autorun |
| `RETROCD AUTORUN AUTO`, `SCAN` or `STATUS` | Manage Autorun settings |
| `RETROCD AUDIOCD <drive:>` | Select the default Audio CD device |
| `RETROCD AUDIOCD STATUS` | Show the current Audio CD device |
| `RetroCDGui.exe` | System tray interface |
| `Install.exe` | Install the RetroCD driver |
| `Uninstall.exe` | Uninstall the RetroCD driver |
| `Uninstall /Check` | Check whether RetroCD components are installed |

The drive letter may be omitted where shown in brackets.

- `ADD` selects the first available drive letter, starting with E:.
- `MOUNT` uses the first RetroCD drive.
- `UNMOUNT` uses the first drive with a mounted image.
- `REMOVE` removes the last RetroCD drive alphabetically when no drive letter is specified.

Assigned drive letters are retained in Windows 95/98/ME. CD Autorun is disabled by default for new drives.

### Example

```bat
RETROCD -a E:
RETROCD -m E: "C:\IMAGES\GAME.CUE"
RETROCD STATUS
RETROCD -u E:
RETROCD -r E:
```

### Return codes

| Code | Meaning |
| --- | --- |
| 0 | HELP or successfully executed command |
| 1 | Invalid command (including an unknown AUTORUN action) |
| 2 | Unavailable components or drive, or an unsuitable image |
| 3 | Driver request or operation failed |
| 4 | Win9x: drive creation/removal or adapter refresh could not be confirmed |

`UNMOUNT` without a drive letter returns 2 if no images are mounted.

## Windows NT 4.0 specifics

Windows NT 4.0 supports up to four virtual drives. They are added to the device list immediately after driver installation.

- `ADD` makes a drive visible for the current Windows session.
- `REMOVE` removes the assigned letter, hiding the drive from Explorer.
- Drive letters and mounted images are reset after a reboot.

## Audio CD

The first RetroCD drive is automatically selected as the Audio CD device in Windows. Use `RETROCD AUDIOCD <drive:>` to select another CD-ROM device, or `RETROCD AUDIOCD STATUS` to show the current selection.

CD-DA is played through DirectSound at 44,100 Hz, 16-bit stereo.

## Building from source

See [BUILD.md](BUILD.md) for build instructions.

## License

The original RetroCD code is distributed under the **GNU General Public License, version 3 or later**.

SPDX-License-Identifier: `GPL-3.0-or-later`

See [LICENSE](LICENSE) for the full license text.

Third-party components retain their own licenses. Information about their authors and terms of use is provided in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

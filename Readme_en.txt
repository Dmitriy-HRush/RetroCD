RetroCD
-------

Virtual CD-ROM emulator for Windows 95, 98, ME and Windows NT 4.0.
Mounts CD images from the hard disk.
Supports data discs, mixed-mode discs, CD audio (CD-DA), track indexes
and copy protection information preserved in disc images.

Installation requirements
-------------------------
Processor: at least a 486-DX 50 MHz.
RAM: at least 8 MB.
For Windows 95: Microsoft USB Supplement for OSR2 (USBSUPP),
                containing NTKERN.VXD (Windows\System\VMM32).
For Windows NT 4.0: Service Pack 6.
DirectX 5.0 or later.

Supported image formats
-----------------------
  ISO
  CUE / BIN
  CCD / IMG / SUB
  NRG
  MDS / MDF
  MDX

Supported copy protection systems
---------------------------------
  SafeDisc
  SecuROM
  StarForce v1.x, v2.x

Commands
--------
  RetroCD.exe                    Display command help
  RETROCD HELP    | -h           Display command help
  RETROCD ADD     | -a [drive:]  Create a virtual CD-ROM drive
  RETROCD REMOVE  | -r [drive:]  Remove a virtual drive
  RETROCD MOUNT   | -m [drive:] <image>
                                 Mount a disc image
  RETROCD UNMOUNT | UMOUNT | -u [drive:]
                                 Unmount a disc image
  RETROCD STATUS                 List drives and images
  RETROCD AUTORUN OFF | ON [drive:]
                                 Disable or restore Autorun
  RETROCD AUTORUN AUTO | SCAN | STATUS
                                 Manage Autorun settings
  RETROCD AUDIOCD <drive:>       Select the default Audio CD device
  RETROCD AUDIOCD STATUS         Show the current Audio CD device

  RetroCDGui.exe                 System tray interface (Win9x and NT4)
  Install.exe                    Install the RetroCD driver
  Uninstall.exe                  Uninstall the RetroCD driver
  Uninstall /Check               Check whether RetroCD components
                                 are installed on the system

The drive letter may be omitted where it is shown in brackets.
ADD selects the first available drive letter, starting with E:.
MOUNT uses the first RetroCD drive,
UNMOUNT uses the first drive with a mounted image.
REMOVE without a drive letter removes the last RetroCD drive alphabetically.
Assigned drive letters are retained in Windows 95/98/ME.
CD Autorun is disabled by default for new drives.

Return codes
------------
Code 1 - invalid command (including an unknown AUTORUN action).
HELP and successfully executed commands return 0.
Code 2 - unavailable components or drive, or an unsuitable image.
Code 3 - driver request or operation failed. Win9x may also return code 4
if drive creation/removal or adapter refresh could not be confirmed.
UNMOUNT without a drive letter returns 2 if no images are mounted.

Windows NT 4.0 specifics
------------------------
Windows NT 4.0 supports up to four virtual drives.
They are added to the device list immediately after driver installation.
ADD makes a drive visible for the current Windows session.
REMOVE removes the assigned letter, hiding the drive from Explorer.
Drive letters and mounted images are reset after a reboot.

Audio CD
--------
The first RetroCD drive is automatically selected as the Audio CD device
in Windows.
Use RETROCD AUDIOCD <drive:> to select another device, or
RETROCD AUDIOCD STATUS to show the current selection.
CD-DA is played through DirectSound at 44100 Hz, 16-bit stereo.

RetroCD GUI
-----------
RetroCDGui runs in the system tray.
Its context menu allows you to create/remove drives (with a specified letter),
mount/unmount images, manage Autorun separately for each drive,
and select the device for Audio CD playback.

License
-------
The original RetroCD code is distributed under the GNU General Public License
version 3 or later.
SPDX-License-Identifier: GPL-3.0-or-later
The full license text is provided in the LICENSE file.

Third-party components retain their own licenses. Information about their
authors and terms of use is provided in THIRD_PARTY_NOTICES.md.

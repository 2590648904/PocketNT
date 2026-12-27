# USB optical drive passthrough (design note)

This document outlines the staged plan for [#124](https://github.com/everettjf/PocketNT/issues/124) — accessing external USB CD/DVD
drives on Android without root via Android's `UsbManager` API.

## Phases

1. **Android USB Host discovery & FD acquisition (`app/src/com/pocketnt/app/UsbOptical.java`)**
   - Scans connected USB Mass Storage (`class 0x08`) Bulk-Only Transport (`protocol 0x50`) devices with optical/SCSI subclasses
     (`0x02` ATAPI/MMC, `0x05` SFF-8070i, `0x06` SCSI).
   - Requests user permission via `UsbManager.requestPermission()` (matching how `termux-usb` works).
   - Claims the BOT interface and exposes the raw `UsbDeviceConnection` file descriptor with safe `close()` cleanup.
2. **User-space BOT / SCSI MMC transport (`kernel/src/nt/usb_optical.hpp`, `kernel/src/nt/usb_optical.cpp`)**
   - Implements USB Mass Storage Bulk-Only Transport (31-byte CBW / 13-byte CSW with tag matching) over Linux `USBDEVFS_BULK`.
   - Implements core MMC commands: `TEST UNIT READY`, `REQUEST SENSE`, `INQUIRY`, `READ CAPACITY (10)`, `READ (10)`, and `READ (12)`.
   - Exposes a testable `BlockDevice` interface and Windows optical IOCTL constants (`IOCTL_CDROM_CHECK_VERIFY`, `IOCTL_CDROM_GET_DRIVE_GEOMETRY`, `IOCTL_STORAGE_QUERY_PROPERTY`, `DRIVE_CDROM`).
3. **Read-only ISO9660 reader (`kernel/src/nt/iso9660.hpp`, `kernel/src/nt/iso9660.cpp`)**
   - Parses the Primary Volume Descriptor (sector 16, `"CD001"`), strips `;1` version suffixes, supports case-insensitive path lookup, directory listing, and arbitrary unaligned multi-sector file reads over any `BlockDevice`.
   - Follow-up wiring: pass the Android USB FD into `UsbBotDrive`, mount `Iso9660Reader` as a read-only `DRIVE_CDROM` letter, and handle UDF/DVD-Video discs on physical hardware.

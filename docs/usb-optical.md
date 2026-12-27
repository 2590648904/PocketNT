# USB optical drive passthrough (design note)

This document outlines the staged plan for [#124](https://github.com/everettjf/PocketNT/issues/124) — accessing external USB CD/DVD
drives on Android without root via Android's `UsbManager` API.

## Phases

1. **Android USB Host discovery & FD acquisition (`UsbOptical.java`)**
   - Scans connected USB Mass Storage (`class 0x08`) Bulk-Only Transport (`protocol 0x50`) devices with optical/SCSI subclasses
     (`0x02` ATAPI/MMC, `0x05` SFF-8070i, `0x06` SCSI).
   - Requests user permission via `UsbManager.requestPermission()` (matching how `termux-usb` works).
   - Claims the BOT interface and exposes the raw `UsbDeviceConnection` file descriptor with safe `close()` cleanup.
2. **User-space BOT / SCSI MMC transport (next)**
   - Pass the USB file descriptor to a dedicated helper/process using `USBDEVFS_BULK` ioctls (CBW/CSW Bulk-Only Transport).
   - Implement core MMC read commands (`INQUIRY`, `TEST UNIT READY`, `READ CAPACITY (10)`, `READ (10)`/`(12)`).
3. **Windows optical drive exposure (later)**
   - Mount ISO9660/UDF as a read-only `DRIVE_CDROM` letter (e.g. `E:`) and expose `\Device\CdRom0` with basic `IOCTL_CDROM_*`
     queries for media players such as VLC.

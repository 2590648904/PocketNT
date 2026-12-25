# The Windows image

PocketNT brings its own kernel, but the programs and DLLs of Windows itself are Microsoft's, and are not part of
the app or of this repository. You get them from Microsoft, as an image of Windows 11 for ARM64. Microsoft's license
terms apply to it.

## Where to get it

**The ISO file, for most people.** Microsoft offers "Windows 11 (multi-edition ISO for Arm64)" at
[microsoft.com/software-download/windows11arm64](https://www.microsoft.com/software-download/windows11arm64). Choose
the language, then download the file of about 5 GB, on the phone or on any computer. The app's setup screen has a button for this page.

Three things to look out for:

- The page offers the current version of Windows only: 26H2 in December 2026. PocketNT has been tested with 24H2, so this
  one may or may not work.
- It has to be the one for **Arm64**. The usual Windows 11 ISO is for Intel and AMD processors, and PocketNT refuses it.
- Copying it to the phone needs a file system that takes files over 4 GB; a USB cable or the phone's own browser does.

**The `.esd` file.** Microsoft's Media Creation Tool downloads this one from Microsoft's servers when it makes
installation media.

## Which file is which

| File | What it is |
| --- | --- |
| `.iso` | A whole installation disc. The Windows files are inside, in `sources/install.wim` or `install.esd`. |
| `.wim` | An archive of an installed Windows, often with several editions that share their files. |
| `.esd` | The same, compressed more tightly ("electronic software download"). |

PocketNT reads all three as they are; nothing has to be converted or unpacked first. All editions of
Windows 11 in the image can be chosen; Pro is the one PocketNT is developed on.

## Space

About 5 GB for the image and 5 GB for what the app takes from it, 0.7 GB more with Microsoft Edge. The image can be
deleted afterwards. As programs are used, the app adds up to a few hundred megabytes of prepared copies of their DLLs.

## Languages

Windows has the language of its image. PocketNT's own parts, which are Start, the taskbar and the app, are in English, and
follow Windows where the text is Windows' own.

| Language | State |
| --- | --- |
| English | First in line. Supported by the code, not yet tested with an English image. |
| Chinese (Simplified) | Tested; PocketNT has been developed on it. |
| 35 others | Code pages and fonts are set up, untested. |

## What has been tested

One file: the `.esd` of Windows 11 24H2, build 26100.4349, in Simplified Chinese, edition Pro. PocketNT
reads ISO files too, but none of Microsoft's has been tried yet. [Reports](https://github.com/everettjf/PocketNT/issues) about
others are welcome, with the build, language and edition.

# The Windows image

PocketNT brings its own kernel, but the programs and DLLs of Windows itself are Microsoft's, and are not part of
the app or of this repository. The app gets them from Microsoft, as an image of Windows 11 for ARM64. Microsoft's
license terms apply to it.

## One version, one kind of file

PocketNT supports one version of Windows at a time, which is tested as a whole: **Windows 11 Pro 24H2, build
26100.4349**. It comes as an `.esd` file ("electronic software download"), a compressed archive of an installed Windows.
Microsoft's own Media Creation Tool downloads the same files when it makes installation media.

| Language | File | SHA-256 |
| --- | --- | --- |
| English | [4.53 GB](http://dl.delivery.mp.microsoft.com/filestreamingservice/files/37acc189-7f4f-4e07-976c-1cf0a099ec79/26100.4349.250607-1500.ge_release_svc_refresh_CLIENTCONSUMER_RET_A64FRE_en-us.esd) | `c01b6f474c772093159b63fb3a168d2666556b223d288f67efc37c4fbaeddd25` |
| Chinese (Simplified) | [4.73 GB](http://dl.delivery.mp.microsoft.com/filestreamingservice/files/e8cb0820-53b3-437e-b13d-e4f133a4a686/26100.4349.250607-1500.ge_release_svc_refresh_CLIENTCONSUMER_RET_A64FRE_zh-cn.esd) | `4b6ba0b441faf2efc0424497714482167f77e3c87d5a53713e262ef0d83c6926` |

The app takes these files only, and checks every byte before it installs: the server's connection is not encrypted.
ISO files, and the newer Windows that Microsoft's download page offers, are not supported.

Should Microsoft take the files away one day, the app cannot download them any more. It then still takes
the file from somebody who kept it, and a later version of PocketNT will have to move on to another one.

## Where it is kept

The app downloads into the phone's `Download/PocketNT` folder and leaves the file there, for the next time Windows is
installed. You can delete it, on the last page of the setup or in any file manager, and copy it to other devices. It stays when the
app is removed; the app that is installed later has to be shown the file with *Choose file*, since Android hides it.

A computer can download the file too. To get it onto the phone, use something that takes files over 4 GB, such as a
USB cable.

## Space

4.5 GB for the image and 5 GB for what the app takes from it, Microsoft Edge included. As programs are used, the app adds
up to a few hundred megabytes of prepared copies of their DLLs.

## Languages

Windows has the language of its image. To change it, install Windows again. An English Windows shows, opens and
types Chinese, Japanese and Korean text just as well; only its own menus and dialogs are English, and old programs that do not
know Unicode need the Windows of their language.

Microsoft has this version in 38 languages, one file each. PocketNT's kernel has the code pages and fonts for all of
them. For the app to offer one, it takes a line in `WindowsImage.java` and a pass of all tests.

The app itself follows the phone's language: English, or Simplified Chinese. Its texts are in `app/res/values/strings.xml`; a
translation is a copy of that file and a line in `app/res/xml/locales_config.xml`.

## Other images, for development

`pntsetup` and `scripts/make_rootfs.py` are less strict than the app. `pntsetup` reads `.iso`, `.wim` and `.esd` files with any edition for
ARM64, which is how a newer Windows is tried out:

```bash
adb shell "cd /data/local/tmp/pnt && ./pntsetup list image.esd && ./pntsetup install image.esd 6 rootfs --edge"
```

6 is the number of the edition in the list. The shell, the graphics driver and the audio library then go into
`rootfs/Windows/System32`.

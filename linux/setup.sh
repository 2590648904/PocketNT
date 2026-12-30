#!/bin/sh
# Installs Windows for PocketNT on an ARM64 computer with Linux: gets the image from Microsoft, checks it and unpacks
# what is needed. No root. docs/linux.md (README.md in the archive) describes it.
set -eu
here=$(cd "$(dirname "$0")" && pwd)

usage() {
    cat <<EOF
usage: ./setup.sh [options]
  --accept-license   you have a license for Windows 11 and accept Microsoft's license terms; asked for if not given
  --language CODE    the language of Windows (default en):
                     $(cut -f1 "$here/windows-images.txt" | tr '\n' ' ')
  --image FILE       use this file, one of those of docs/windows-image.md, and download nothing
  --keep-image       keep the downloaded file, windows-CODE.esd beside the root
  --root DIR         where Windows goes (default: rootfs beside this script)
EOF
    exit "$1"
}
fail() {
    echo "setup: $*" >&2
    exit 1
}

bytes_of() { if [ -f "$1" ]; then wc -c <"$1"; else echo 0; fi; }

accepted=0 language=en image= keep=0 root=$here/rootfs
while [ $# -gt 0 ]; do
    case $1 in
        --accept-license) accepted=1 ;;
        --keep-image) keep=1 ;;
        --language | --image | --root)
            [ $# -gt 1 ] || usage 2
            case $1 in
                --language) language=$2 ;;
                --image) image=$2 ;;
                --root) root=$2 ;;
            esac
            shift ;;
        -h | --help) usage 0 ;;
        *) usage 2 >&2 ;;
    esac
    shift
done

# What this computer lacks, before anything is downloaded.
[ "$(uname -s)" = Linux ] || fail "this is for Linux."
case $(uname -m) in
    aarch64 | arm64) ;;
    *) fail "this computer is $(uname -m). PocketNT needs an ARM64 one." ;;
esac
page=$(getconf PAGESIZE 2>/dev/null || getconf PAGE_SIZE 2>/dev/null || echo 4096)
[ "$page" = 4096 ] || fail "this Linux has memory pages of $((page / 1024)) KB. Windows needs pages of 4 KB: start the computer with another kernel."
[ "$(cat /proc/sys/kernel/yama/ptrace_scope 2>/dev/null || echo 0)" -lt 2 ] ||
    fail "kernel.yama.ptrace_scope is 2 or 3, with which Windows cannot run. An administrator can change it: sudo sysctl kernel.yama.ptrace_scope=1"
for tool in awk sha256sum; do
    command -v $tool >/dev/null || fail "$tool is not installed."
done
[ -n "$image" ] || command -v curl >/dev/null || fail "curl is not installed."
[ -f "$here/pntsetup" ] || fail "pntsetup is not beside this script: unpack the whole archive."
[ ! -e "$root" ] || fail "$root is there already. Remove it first if you want to install Windows again: programs and files in it are lost then."

if [ $accepted = 0 ]; then
    [ -t 0 ] || fail "Windows is Microsoft's. If you have a license for Windows 11 and accept Microsoft's license terms, add --accept-license."
    echo "PocketNT contains no Windows. This gets it from Microsoft, whose license terms apply to it."
    printf "I have a license for Windows 11 and accept Microsoft's license terms (yes/no): "
    read -r answer
    [ "$answer" = yes ] || fail "nothing was installed."
fi

mkdir -p "$(dirname "$root")"
root=$(cd "$(dirname "$root")" && pwd)/$(basename "$root")
if [ -n "$image" ]; then
    [ -f "$image" ] || fail "$image is not there."
    echo "Checking $image"
    sum=$(sha256sum <"$image" | cut -d' ' -f1)
    cut -f4 "$here/windows-images.txt" | grep -qx "$sum" ||
        fail "$image is not one of the images PocketNT is made for (docs/windows-image.md), or it is damaged."
    keep=1
else
    line=$(awk -F'\t' -v l="$language" '$1 == l' "$here/windows-images.txt")
    [ -n "$line" ] || fail "there is no image for the language $language. ./setup.sh --help lists those there are."
    url=$(echo "$line" | cut -f2) size=$(echo "$line" | cut -f3) want=$(echo "$line" | cut -f4)
    image=$(dirname "$root")/windows-$language.esd
    free=$(df -Pk "$(dirname "$root")" | awk 'NR == 2 { print $4 }')
    have=$(($(bytes_of "$image") / 1024))
    [ $((free + have)) -ge $((14 * 1024 * 1024)) ] || echo "Only $((free / 1024 / 1024)) GB are free; about 14 are needed while Windows is installed." >&2
    echo "Downloading Windows from Microsoft: $((size / 1000000)) MB"
    if [ -t 2 ]; then show=--progress-bar; else show=-sS; fi
    # An earlier try goes on where it ended. A file that is whole already is not asked for again.
    [ "$(bytes_of "$image")" -eq "$size" ] ||
        curl -fL $show --retry 5 --retry-delay 2 -C - -o "$image" "$url" || fail "the download failed. Start this again to go on with it."
    echo "Checking it"
    if [ "$(sha256sum <"$image" | cut -d' ' -f1)" != "$want" ]; then
        rm -f "$image"
        fail "the downloaded file is damaged, and was removed. Start this again."
    fi
fi

edition=$("$here/pntsetup" list "$image" | awk -F'\t' '$2 == "Professional" && $5 == "12" && $7 == "Client" { print $1; exit }')
[ -n "$edition" ] || fail "the image has no Windows 11 Pro for ARM64."
# Under another name until it is whole.
part=$root.part
rm -rf "$part"
echo "Installing Windows"
"$here/pntsetup" install "$image" "$edition" "$part" >"$part.log" || {
    tail -1 "$part.log" >&2
    rm -rf "$part" "$part.log"
    fail "Windows was not installed."
}
rm -f "$part.log"
cp "$here"/windows/* "$part/Windows/System32/"
mv "$part" "$root"
[ $keep = 1 ] || rm -f "$image"

echo "Windows is in $root. Try it:"
if [ "$root" = "$here/rootfs" ]; then echo "    $here/pocketnt cmd.exe /c ver"; else echo "    $here/pocketnt --root $root cmd.exe /c ver"; fi

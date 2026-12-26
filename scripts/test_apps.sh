#!/usr/bin/env bash
# Smoke tests of whole programs on a connected Android device: starts each, waits for its
# windows, and looks for them in the kernel's list of windows (input line "d 0").
#
#   scripts/test_apps.sh [name...]
#
# Programs that are not in the device's root filesystem are skipped. Third-party ones are
# looked for in C:\Program Files; they are not part of this repository.
# Several can run at once, each with a PNT_DIR of its own.
set -uo pipefail
PNT_DIR=${PNT_DIR:-/data/local/tmp/pnt}
R=$PNT_DIR/rootfs

# name | seconds | Windows path [arguments] | what the list of windows has to match, ;; between
#   | input lines, if any, each after so many seconds: "20:k 91 1;;21:k 91 0" (at distinct times: they are written in parallel)
# A name with "=seconds": its first window has to be there still after so long.
apps=(
    "notepad|25|C:\\Windows\\System32\\notepad.exe|Notepad ';;Edit '"
    "regedit|25|C:\\Windows\\regedit.exe|RegEdit_RegEdit ';;SysTreeView32 '';;SysListView32 ''"
    "charmap|40|C:\\Windows\\System32\\charmap.exe|#32770 ';;CharGridWClass '"
    "taskmgr|50|C:\\Windows\\System32\\Taskmgr.exe -d|TaskManagerWindow ';;SysTabControl32 '"
    "desktop|50|C:\\Windows\\System32\\pntshell.exe|Shell_TrayWnd ';;Progman 'Program Manager' .* 1280x800 client .* style 9;;SHELLDLL_DefView ';;SysListView32 'FolderView'"
    "start|60|C:\\Windows\\System32\\pntshell.exe|Shell_TrayWnd ';;PntStart ';;Notepad '|22:k 91 1;;23:k 91 0;;25:t notepad;;28:k 13 1;;29:k 13 0"
    "console|75|C:\\Windows\\System32\\pntshell.exe|ConsoleWindowClass '.*typed here|22:k 91 1;;23:k 91 0;;25:t cmd;;28:k 13 1;;29:k 13 0;;42:t title typed here;;44:k 13 1;;45:k 13 0"
    "show|60|C:\\Windows\\System32\\pntshell.exe|Shell_TrayWnd ';;CabinetWClass 'System32|20:r	pntshell.exe	show	C:\\\\Windows\\\\System32\\\\notepad.exe"
    "explorer|60|C:\\Windows\\explorer.exe 'C:\\Windows'|CabinetWClass ';;UIRibbonWorkPane ;;SHELLDLL_DefView ;;DirectUIHWND '"
    "7zip|25|C:\\Program Files\\7-Zip\\7zFM.exe|7-Zip::FM ';;ToolbarWindow32 ';;SysListView32 '"
    "putty|25|C:\\Program Files\\PuTTY\\putty.exe|PuTTYConfigBox 'PuTTY Configuration';;Button '&Open';;Static 'Host &Name"
    "edge=15|75|C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe|Chrome_WidgetWin_1 '.*Edge'"
    "notepad++|35|C:\\Program Files\\Notepad++\\notepad++.exe|Notepad\+\+ 'new 1 - Notepad\+\+;;Scintilla '"
)

pass=0 fail=0 skip=0
for line in "${apps[@]}"; do
    IFS='|' read -r name secs cmd want input <<<"$line"
    stay=0
    [[ $name == *=* ]] && stay=${name#*=} name=${name%=*}
    [ $# -gt 0 ] && [[ " $* " != *" $name "* ]] && continue
    exe=${cmd%%.exe*}.exe
    args=${cmd#"$exe"}
    host=${exe#C:\\}
    host=$R/${host//\\//}
    if ! adb shell "[ -f '$host' ]"; then
        echo "skip $name (not installed)"
        skip=$((skip + 1))
        continue
    fi
    typing=
    while [ -n "$input" ]; do
        one=${input%%;;*}
        [ "$one" = "$input" ] && input= || input=${input#*;;}
        typing+="(sleep ${one%%:*}; echo '${one#*:}' >> app.in) & "
    done
    # Ask for the windows every two seconds until all are there or the time is up.
    adb shell "cd $PNT_DIR; rm -f app.log app.in; touch app.in; $typing
        POCKETNT_INPUT=app.in timeout $secs ./pocketnt --root rootfs --log $PNT_DIR/app.log -v '$exe'$args >/dev/null 2>&1 </dev/null &
        i=0; while [ \$i -lt $((secs / 2)) ]; do sleep 2; echo 'd 0' >> app.in; i=\$((i+1)); done; wait" &
    waiter=$!
    missing=$want
    for ((t = 0; t < secs; t += 3)); do
        sleep 3
        tree=$(adb shell "grep -a '\[tree\]' $PNT_DIR/app.log" 2>/dev/null)
        missing=
        rest=$want
        while [ -n "$rest" ]; do
            one=${rest%%;;*}
            [ "$one" = "$rest" ] && rest= || rest=${rest#*;;}
            grep -qE -- "$one" <<<"$tree" || missing+="  no window: $one"$'\n'
        done
        [ -z "$missing" ] && break
    done
    if [ -z "$missing" ] && [ $stay != 0 ]; then
        sleep "$stay"
        lines=$(adb shell "wc -l < $PNT_DIR/app.log" | tr -d '\r')
        sleep 5
        tree=$(adb shell "tail -n +$((lines + 1)) $PNT_DIR/app.log | grep -a '\[tree\]'" 2>/dev/null)
        grep -qE -- "${want%%;;*}" <<<"$tree" || missing="  it did not stay"$'\n'
    fi
    # A fault in a program of its own, or one of the kernel anywhere.
    crash=$(adb shell "grep -a 'exception\]\|\[crash\]' $PNT_DIR/app.log | grep -a '^\[\|\[crash\]' | head -3" 2>/dev/null)
    # Only the kernel started above is stopped, by its log's name.
    adb shell "pkill -9 -f '[l]og $PNT_DIR/app.log'" >/dev/null 2>&1
    wait $waiter 2>/dev/null
    if [ -z "$missing" ] && [ -z "$crash" ]; then
        echo "ok   $name"
        pass=$((pass + 1))
    else
        echo "FAIL $name"
        printf '%s%s\n' "$missing" "$crash"
        fail=$((fail + 1))
    fi
done
echo "$pass passed, $fail failed, $skip skipped"
[ $fail = 0 ]

#!/usr/bin/env bash
# Draws the scenes of the gpu test as phones with other GPUs would have to: one phone stands in for them, by doing
# without what they lack (docs/development.md, POCKETNT_GPU_*). It cannot show the faults of their drivers.
#
#   scripts/test_gpu.sh            all of them
#   scripts/test_gpu.sh mali       one
#
# Needs what scripts/test_device.sh has put on the device. PNT_DIR may name several directories, separated by
# spaces: they work at the same time.
set -euo pipefail
cd "$(dirname "$0")/.."

read -ra dirs <<<"${PNT_DIR:-/data/local/tmp/pnt}"
kinds=(
    "own:"
    "xclipse:POCKETNT_GPU_MEMORY=plain POCKETNT_GPU_LACKS=rgtc,bptc,d24"
    "adreno:POCKETNT_GPU_LACKS=align"
    "mali:POCKETNT_GPU_MEMORY=imported POCKETNT_GPU_LACKS=clip,divisor,streamed,bc,rgtc,bptc,compression"
    "mali-plain:POCKETNT_GPU_MEMORY=imported POCKETNT_GPU_LACKS=clip,divisor,streamed,bc,rgtc,bptc,transcode,compression"
    "mali-null:POCKETNT_GPU_MEMORY=imported POCKETNT_GPU_LACKS=null,divisor,streamed,bc,rgtc,bptc,compression"
    "dmabuf:POCKETNT_GPU_MEMORY=dmabuf POCKETNT_GPU_LACKS=demote"
    "no-geometry:POCKETNT_GPU_LACKS=geometry,streams"
    "vulkan11:POCKETNT_GPU_OLD=1"
    "vulkan11-mali:POCKETNT_GPU_OLD=1 POCKETNT_GPU_MEMORY=imported POCKETNT_GPU_LACKS=null,divisor,streamed,bc,rgtc,bptc"
    "vulkan11-bare:POCKETNT_GPU_OLD=1 POCKETNT_GPU_LACKS=null,divisor,d24,demote,texels"
)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
known() {  # a scene that may differ, by less than $2 pixels and $3 in a channel
    awk -v s="$1" -v mp="${2:-99999}" -v mw="${3:-999}" '
        $0 == s ": DIFFERENT" { held = $0; drop = 1; next }
        drop && /^    [0-9]+ pixels off, by up to [0-9]+,/ {
            w = $7; sub(/,$/, "", w)
            if ($1 + 0 < mp && w + 0 < mw) { ok = 1; drop = 0; next }
        }
        drop { print held; drop = 0 }
        /^[0-9]+ of [0-9]+ scenes are the same$/ && ok { $3 = $3 - 1 }
        { print }
    ' "$tmp/$name.out" >"$tmp/$name.next" && mv "$tmp/$name.next" "$tmp/$name.out"
}
one() {  # directory, name:environment
    local name=${2%%:*} env=${2#*:} probe
    probe=$(adb shell "cd $1 && $env ./pntgpu --probe 2>&1" </dev/null | tr -d '\r' || true)
    adb shell "cd $1 && $env timeout 120 ./pocketnt --root rootfs C:\\\\t\\\\gpu.exe 2>&1; rm -f rootfs/gpu-*.raw" </dev/null | tr -d '\r' >"$tmp/$name.out" || true
    # Two scenes show what we cannot do for such a GPU. How many instances an indirect draw has only the GPU knows: without divisors each has
    # data of its own then. And on Mali only its geometry shaders can say into which layer they draw.
    [[ $env == *divisor* ]] && known primitives
    [[ $env == *geometry* && $(adb shell getprop ro.hardware.egl </dev/null | tr -d '\r') == mali ]] && known layered
    [[ $probe == *"BC1-3 ASTC"* ]] && known BC1 16000 180 && known BC3 16000 180
    [[ $probe == *"BC4-5 EAC"* ]] && known BC5 16000 180
    [[ $probe == *"BC7 ASTC"* ]] && known BC7 16000 180
    if grep -q "^\([0-9]*\) of \1 scenes are the same" "$tmp/$name.out"; then
        echo "ok   $name"
    else
        echo "FAIL $name"
        grep -v ": same$" "$tmp/$name.out" | tail -15 || true
        touch "$tmp/failed"
    fi
}
work() {  # number of the directory: every so many-th kind is its own
    local i
    for ((i = $1; i < ${#chosen[@]}; i += ${#dirs[@]})); do one "${dirs[$1]}" "${chosen[$i]}"; done
}
chosen=()
for k in "${kinds[@]}"; do
    [ $# -eq 0 ] || [[ " $* " == *" ${k%%:*} "* ]] && chosen+=("$k")
done
[ ${#chosen[@]} -gt 0 ] || { echo "no such GPU: $*"; exit 1; }
for d in "${!dirs[@]}"; do work "$d" & done
wait
[ ! -e "$tmp/failed" ]

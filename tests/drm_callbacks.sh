#!/bin/sh
set -eu

# Use the actual LVGL callbacks with host LVGL and fake DRM scanout buffers.
# As in AppKit's buffer tests, no libdrm headers or device are needed.
source=$1
output=$2
shift 2
mkdir -p "$(dirname "$output")"
driver="$output.c"
cp "$source" "$driver"
for diff in "$@"; do
    patch -s -f "$driver" < "$diff"
done
awk '
    /^(static void (drm_dmabuf_set_active_buf|drm_flush|drm_rotation_event_cb)|lv_result_t lv_linux_drm_set_file)\(.*\)$/ { copy = 1 }
    copy { print }
    /^}/ { copy = 0 }
' "$driver" > "$output"

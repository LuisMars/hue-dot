#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
lv=managed_components/lvgl__lvgl
fonts=managed_components/kodediy__kui/fonts/src
json=managed_components/espressif__cjson/cJSON
if [[ ! -f $lv/lvgl.h || ! -f $json/cJSON.c || ! -f $fonts/kui_font_title.c ]]; then
    echo "Fetch the app's dependencies with idf.py reconfigure first." >&2
    exit 1
fi
for tool in cmake ninja; do
    if ! command -v "$tool" >/dev/null; then
        for exe in "$HOME"/.espressif/tools/"$tool"/*/{bin/,}"$tool"; do
            if [[ -x "$exe" ]]; then export PATH="$(dirname "$exe"):$PATH"; break; fi
        done
    fi
done
flags=(-DLV_CONF_SKIP=1 -DLV_FONT_MONTSERRAT_18=1 -DLV_FONT_MONTSERRAT_24=1
       -DLV_FONT_MONTSERRAT_32=1 -DLV_FONT_MONTSERRAT_48=1 -DLV_MEM_SIZE=524288)
cmake -G Ninja -S "$lv" -B build-sim/lv -DLV_CONF_SKIP=ON -DCONFIG_LV_BUILD_DEMOS=OFF \
    -DCONFIG_LV_BUILD_EXAMPLES=OFF -DCONFIG_LV_USE_THORVG_INTERNAL=OFF \
    -DCONFIG_LV_USE_THORVG=OFF -DLV_BUILD_INSTALL=OFF -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
    "-DCMAKE_C_FLAGS=${flags[*]}"
cmake --build build-sim/lv --parallel 6
common=(-std=c11 -g -O1 -Wall -Wextra -Werror -I main -I "$json" -I "$lv" "${flags[@]}"
        main/hue.c main/color.c main/ui.c "$json"/cJSON.c
        "$fonts"/kui_font_{title,digits_34,name,digits_28}.c)
if [[ ${1:-} == --test ]]; then
    cc "${common[@]}" test/test.c build-sim/lv/liblvgl.a -lm -o build-sim/tests
    build-sim/tests build-sim
else
    cc -shared -fPIC "${common[@]}" sim/device.c build-sim/lv/liblvgl.a -lm -o build-sim/device.so
    python3 sim/desktop.py "$@"
fi

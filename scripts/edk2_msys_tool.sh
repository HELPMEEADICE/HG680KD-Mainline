#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
# MSYS translates command-line paths for the native Windows compiler. Translate
# paths inside GCC and GNU binutils response files before handing them over.
set -eo pipefail

tool=${0##*/}
arguments=()
responses=()
trap 'for response in "${responses[@]}"; do rm -f -- "$response"; done' EXIT

for argument; do
    case "$argument" in
        @/*|-Wl,*@/*)
            path=${argument##*@}
            path=${path%%,*}
            response=$(mktemp "${path}.win.XXXXXXXX")
            responses+=("$response")
            sed -E 's@(^|[ "])/([a-zA-Z])/@\1\2:/@g' "$path" > "$response"
            arguments+=("${argument%@*}@$(cygpath -m "$response")${argument#*@"$path"}")
            ;;
        -Wl,*)
            arguments+=("$(sed -E 's@([,=])/([a-zA-Z])/@\1\2:/@g' <<< "$argument")")
            ;;
        *)
            arguments+=("$argument")
            ;;
    esac
done

"${HG680KD_NATIVE_GCC_PREFIX}${tool#aarch64-none-elf-}.exe" "${arguments[@]}"

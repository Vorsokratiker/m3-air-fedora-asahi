# Sourced by the install scripts. grubby compares only the file name of a
# kernel, and every G15 kernel's file is called "Image": given a path it would
# also change the entries of another installed G15 kernel. So pass it indexes.

# g15_entries IMAGE [no-text]: indexes of the boot entries that start exactly
# IMAGE; with no-text without the text-mode entry (file name ending in -text)
g15_entries() {
    grubby --info=ALL | awk -F= -v kernel="\"$1\"" -v notext="${2:-}" '
        /^index=/  { i = $2; hit = 0 }
        /^kernel=/ { hit = ($2 == kernel) }
        /^id=/     { if (hit && !(notext != "" && $2 ~ /-text"$/)) print i }'
}

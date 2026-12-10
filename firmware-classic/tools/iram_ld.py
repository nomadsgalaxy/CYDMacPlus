# PlatformIO post-script: links with a copy of the Arduino SDK's sections.ld
# that leaves newlib's time, stdio and string-parsing functions in flash.
#
# Arduino's prebuilt SDK is configured for boards with PSRAM, and its cache
# workaround puts all of libc in IRAM, with its read-only data in DRAM. The
# CYD has no PSRAM, and none of these run from an interrupt or while the flash
# cache is off, so they can live in flash like any other code. That frees
# about 10 KB of IRAM for the 68000's hot instruction handlers (the Bluetooth
# build had no IRAM left) and gives their constants' DRAM back to the heap.
import os
import re

Import("env")  # noqa: F821 (PlatformIO's SCons global)

TO_FLASH = """strptime mktime tzset tzset_r lcltime lcltime_r gmtime gmtime_r tzcalc_limits gettzinfo
    month_lengths asctime asctime_r ctime ctime_r strftime timelocal fvwrite findfp fflush fclose
    ungetc refill makebuf wsetup stdio wbuf fwalk fputwc wcrtomb wctomb_r sccl getenv_r strtol
    strtoul quorem rshift strcasestr strtok_r strsep strdup strdup_r strndup strndup_r""".split()

sdk_ld = None
for d in env.get("LIBPATH", []):  # noqa: F821
    p = os.path.join(env.subst(str(d)), "sections.ld")  # noqa: F821
    if os.path.isfile(p):
        sdk_ld = p
        break
if not sdk_ld:
    raise SystemExit("iram_ld.py: the SDK's sections.ld wasn't on the library path")

text = open(sdk_ld).read()
for name in TO_FLASH:
    obj = re.escape("*libc.a:lib_a-%s.*" % name)
    # Its own lines in the IRAM and DRAM sections...
    text, n = re.subn(r"^[ \t]*%s\([^)\n]*\)[ \t]*\n" % obj, "", text, flags=re.M)
    # ...and its exclusion from the flash sections, so it lands there instead.
    text = re.sub(r"[ \t]%s(?=[ \t)])" % obj, "", text)
    if not n:
        raise SystemExit("iram_ld.py: lib_a-%s isn't in the SDK's sections.ld any more" % name)

out_dir = os.path.join(env.subst("$BUILD_DIR"), "ld")  # noqa: F821
os.makedirs(out_dir, exist_ok=True)
out = os.path.join(out_dir, "sections.ld")
if not os.path.exists(out) or open(out).read() != text:
    open(out, "w").write(text)
env.Prepend(LIBPATH=[out_dir])  # noqa: F821  found before the SDK's own

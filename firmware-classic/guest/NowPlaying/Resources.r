#include "Dialogs.r"
#include "Finder.r"
#include "Icons.r"

resource 'ALRT' (128) {
    {40, 20, 150, 300}, 128,
    { OK, visible, sound1; OK, visible, sound1; OK, visible, sound1; OK, visible, sound1 },
    noAutoCenter
};

resource 'DITL' (128) {
    {
        {80, 200, 100, 260}, Button { enabled, "OK" };
        {10, 60, 70, 270}, StaticText { disabled,
            "Now Playing for Tiny Mac Classic.\rShows what your Mac is playing and the weather." };
        {10, 14, 42, 46}, Icon { disabled, 128 }
    }
};

/* A little speaker in a box. */
data 'ICON' (128) {
    $"FFFFFFFF 80000001 80000001 80000001 80003001 80007001 8000F001 8001F001"
    $"801FF001 801FF241 801FF121 801FF091 801FF091 801FF091 801FF091 801FF121"
    $"801FF241 8001F001 8000F001 80007001 80003001 80000001 80000001 80000001"
    $"80000001 80000001 80000001 80000001 80000001 80000001 80000001 FFFFFFFF"
};

resource 'ICN#' (128) {
    {
        $"FFFFFFFF 80000001 80000001 80000001 80003001 80007001 8000F001 8001F001"
        $"801FF001 801FF241 801FF121 801FF091 801FF091 801FF091 801FF091 801FF121"
        $"801FF241 8001F001 8000F001 80007001 80003001 80000001 80000001 80000001"
        $"80000001 80000001 80000001 80000001 80000001 80000001 80000001 FFFFFFFF",
        $"FFFFFFFF FFFFFFFF FFFFFFFF FFFFFFFF FFFFFFFF FFFFFFFF FFFFFFFF FFFFFFFF"
        $"FFFFFFFF FFFFFFFF FFFFFFFF FFFFFFFF FFFFFFFF FFFFFFFF FFFFFFFF FFFFFFFF"
        $"FFFFFFFF FFFFFFFF FFFFFFFF FFFFFFFF FFFFFFFF FFFFFFFF FFFFFFFF FFFFFFFF"
        $"FFFFFFFF FFFFFFFF FFFFFFFF FFFFFFFF FFFFFFFF FFFFFFFF FFFFFFFF FFFFFFFF"
    }
};

resource 'FREF' (128) { 'APPL', 0, "" };
resource 'BNDL' (128) {
    'TMnp', 0,
    { 'ICN#', { 0, 128 }; 'FREF', { 0, 128 } }
};
type 'TMnp' as 'STR ';
resource 'TMnp' (0) { "Now Playing for Tiny Mac Classic" };

resource 'ALRT' (129) {
    {60, 60, 210, 452}, 129,
    { OK, visible, silent; OK, visible, silent; OK, visible, silent; OK, visible, silent },
    noAutoCenter
};

resource 'DITL' (129) {
    {
        {116, 296, 136, 376}, Button { enabled, "OK" };
        {116, 140, 136, 270}, Button { enabled, "Set Up Wi-Fi\0xC9" };
        {116, 20, 136, 120}, Button { enabled, "Forget" };
        {14, 20, 100, 376}, StaticText { disabled, "Network: ^0\rAddress: ^1\rSignal: ^2\r\rSet Up Wi-Fi restarts Tiny Mac into the setup screens." }
    }
};

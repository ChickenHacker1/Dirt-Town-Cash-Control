"""Check the cash and editor hooks against the supported executable."""
from pathlib import Path
import sys

from native_image import GAME, Image


image = Image(Path(sys.argv[1]) if len(sys.argv) > 1 else GAME)
for call, target, caller in (
    (0x930614, 0x909040, 0x91F850),
    (0x933B5A, 0x909040, 0x933AC0),
    (0x9091DF, 0xF5D1B0, 0x909040),
    (0x909591, 0xB112D0, 0x909040),
    (0xB0F899, 0x846C50, 0xB0F850),
    (0x846CA5, 0x1956C50, 0x846C50),
    (0x917BAA, 0xB0F850, 0x909040),
    (0x918C78, 0xB0F850, 0x909040),
    (0xB0F871, 0x797040, 0xB0F850),
    (0xACA8CF, 0xAACF50, 0xACA770),
    (0xAAE0B2, 0x17D0140, 0xAACF50),
    (0x98C739, 0x93A1A0, 0x98A8D0),
):
    image.call(call, target, caller)
image.match(0x9095A7, bytes.fromhex("c4c17b118424e80f0100"))  # The site's live balance gets the loaded credits.
image.match(0x1D03C19, b"/owned.toml\0")
image.match(0x1303770, bytes.fromhex("415741564155415455575653"))
image.match(0x12FF8E0, bytes.fromhex("4883ec28e8a7bd4b00"))
image.match(0x12FF920, bytes.fromhex("4883ec38c5f811742420"))
print(f"Verified {image.probes} native Cash Control wallet and editor bindings.")

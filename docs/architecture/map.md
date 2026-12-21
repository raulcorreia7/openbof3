# Field geometry on the USA disc

The legacy adapter reads the map from the AREA archive at 0x80104000 and builds the atlas and faces before play. The game receives coordinates in field units with positive Y up. A tile spans one unit in X and Z. Corner heights use sixteenths of a field unit.

## Static collision

The [field adapter](../../games/bof3/legacy/src/field_catalog.cpp) preserves each cell byte alongside its collision result. [Area_CellIsBlocked](../../games/bof3/compat/include/bof3/compat/cell.hpp) uses only the upper nibble. Values 1 through 5, A, B and F block the cell. Thresholds, ledges and hazard floors are passable in this test. Directional steps, jumping, climbing, height restrictions and damage checks need their own logic.

The USA disc contains 1,263,531 tiles. Of these, 275,084 have code zero and another 7,351 pass the original byte classification. AREA103 includes 215 cells with code 0x81. The [compatibility test](../../games/bof3/compat/tests/mine_test.cpp) checks all 256 inputs against the pinned C function when the reference is enabled.

Direct map selection uses the first entrance when available. AREA137 has an isolated cluster of four threshold cells surrounded by exits and walls. For this kind of cluster, the picker places the party on visible ground in the largest connected region. AREA103 has a smaller connected region with a path off the threshold. It keeps its authored entrance. Explicit warp coordinates and diary restores bypass the picker. This fallback applies to free exploration.

## Terrain faces

SLUS_004.22 at file offsets 0xbd4b4 and 0xbe358 selects the exposed walls and consumes the descriptors. The grid index selects the floor. If either south corner stands above its neighbor, the next descriptor supplies the south wall. The east wall follows under the same test. The south face runs west to east and the east face runs south to north. All four endpoints retain their individual slopes.

## Cell commands

Opcode 0x00 at 0xc0000 reads groups of five words. A vertex contains signed X and Z offsets in the upper two bytes and signed height in the lower halfword. The offsets use sixty-fourths of a tile from its center. Divide the height by −256 to get field Y. Four vertices precede one texture descriptor. The static mesh includes unconditional tag 0x4001. Conditional faces, object swaps and other command families remain outside this mesh.

Opcodes 0x3f through 0x4a at 0xc1ce4 draw fences. Pairs select one of four descriptors at 0xe98e0. Even indices run along the north edge and odd indices along the west. The last two pairs emit both edges with indices 0 and 1 or 2 and 3. If either neighboring endpoint stands higher, both base heights come from that neighbor. The upper edge rises 128 projected units, equivalent to half a field unit.

## Texture pages

The texture handler at 0xbf560 uses descriptor bits 28 and 29 to select a page. Bit 31 selects four-bit indices packed four per word. Bits 24 through 27 select a 16-color group in the first CLUT row. With bit 31 clear, each word holds two eight-bit indices and the same selector chooses a full 256-color row. The adapter bakes each face into a 16 by 16 RGBA atlas slot.

The USA catalog test checks all atlas references and probes both walls at AREA002 tile (52,13), the packed quad at (40,39) and the west fence at (37,26).

## Animated texture copies

SLUS_004.22 at 0xc24cc dispatches list opcode 0x82. The handler at 0xc2830 reads the condition from the low halfword of the first operand. A sequence of destination and source pairs follows. The low byte of the command header gives the final tick of a cycle, so the period is that byte plus one. The USA game advances its counter every two vertical blanks, or 30 ticks per second. The first destination whose high byte is at least the current tick supplies the active frame. For example, AREA104 slot 22 changes at ticks 8 and 16 and wraps at tick 24.

Destination bits 20 through 23 select the destination page. Bits 16 through 19 select the source page. Both words encode the horizontal coordinate in byte 1 and the row in byte 0. Divide horizontal coordinates by two for the word offset. The high byte of the source gives the width in words, and the next byte gives the height in rows minus one.

The USA archives contain 217 commands across 86 maps. All 1,557 source rectangles avoid writes in their own map. The adapter can therefore read the original upload directly. It appends atlas slots only for descriptors that touch a destination and shares identical frames within a command. The current static mesh yields 3,492 timelines across 61 maps. The other destinations have no matching face in the decoded descriptor set.

Tag 0x4001 always runs. For tags below 0x4000, the field checks a chapter-local flag and inverts the result when bit 13 is set. AREA038 uses the initial enabled state of 0xfc01. Tags 0xfe01 and 0xfe02 remain inactive until the runtime supports their scene register. A disabled animation leaves the base texture in place.

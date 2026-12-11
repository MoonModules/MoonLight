# MoonCube: hardware reference

A 7 x 7 x 7 cube of 343 addressable RGB LEDs, built from seven identical lattice boards. Four of them run as one picture in SuperSync on the bench, with the cube effects ([Rain](../../moonmodules/light/effects.md#rain), [Planes](../../moonmodules/light/effects.md#planes)) made for it.

**Source:** the cube's design files, in the product owner's private repository: its power model and README, with the figures a builder needs copied here. The version described is v0.3.

## Build

| | |
|---|---|
| LEDs | 343, seven layers of 7 x 7 |
| Board | 100 x 100 mm lattice PCB, one per layer, every other layer turned 180 degrees |
| Stacking | M3 brass male-female standoffs, 12 mm, which carry the power |
| Power on the standoffs | 5 V on two diagonal corners (top left, bottom right), GND on the other two |
| LED (v0.3) | Worldsemi WS2812B-2020-V6, 2.0 x 2.0 mm, LCSC C52917434; WS2812 protocol, GRB order; 12 mA per color, 36 mA per LED at full white |
| LED (v0.1) | XINGLIGHT XL-1010RGBC-WS2812B; 5 mA per color, 15 mA per LED |
| Layout in MoonLight | [Cube](../../moonmodules/light/layouts.md#cube), 7 x 7 x 7; the boards' stacking order sets which axis runs up |

## Power

At full white all 343 LEDs draw 12.3 A at 5 V, about 62 W (v0.1: 5.1 A, about 26 W). What a dark LED draws is left out (LCSC lists 1 µA, unchecked against the datasheet).

The 5 V track sets the limit. On each layer it is one 0.5 mm track along the whole snake, 650 mΩ from one 5 V standoff to the other. GND is a pour over the strips and ties, 34 mΩ.

The most the cube draws before its worst LED, on the top layer at the far end of the snake, falls below 4.5 V, with 5.0 V at the bottom standoffs:

| Feed | Tight joints (2 mΩ) | Mediocre joints (10 mΩ) |
|---|---|---|
| One 5 V corner, as on the pin expander | 8.8 A, 44 W | 5.2 A, 26 W |
| Both 5 V corners | 12.3 A, 62 W (all of it) | 9.5 A, 48 W |
| Standalone, one 5 V wire and one GND wire | 8.3 A, 42 W | 4.8 A, 24 W |

Past those currents the cube keeps running: the top layers run short of voltage, blue and green dim first, and white turns warm. One layer lit alone always stays at 4.6 to 4.8 V at its worst LED.

With one 5 V corner fed, all of the current goes through one standoff stack (0.3 W in the bottom joint if tight, 1.5 W if mediocre). Each layer's 5 V track carries 1.8 to 2.1 A at the fed end, about 17 to 23 °C warmer at full white, and the one supply wire needs 1.5 mm² or more.

On the pin expander the 5 V goes by wire to one bottom 5 V corner. Both GND corners sit on metal standoffs on the expander's ground, and the 5 V corners stand on nylon.

**Setting it up:** the LED driver's `maxCurrent` caps the draw: 5000 keeps full white at or under 5 A, the setting until the joints are known to be good, and 8000 at or under 8 A. The Drivers brightness caps it by hand: on the default CIE 1931 curve, brightness 178 of 255 keeps full white near 5 A, the setting until the joints are known to be good, and 215 keeps it near 8 A; on the linear curve the same currents sit at 104 and 166. Wiring the second 5 V corner makes the full 12.3 A usable on tight joints, and 9.5 A on mediocre ones. Rain and a thin plane light 5 to 20% of the LEDs, so in use they draw a fraction of these figures; a thick plane or a dense effect lights far more, and the brightness is what holds the line.

The numbers are calculated, none measured: joints of 2 or 10 mΩ, 1 oz copper, the expander's ground taken as perfect, and 4.5 V as the lowest an LED should see, taken from the 1010's datasheet since the V6 datasheet was unreadable.

## Larger cubes

A 14 x 14 x 14 cube is 2 x 2 boards a layer and 14 layers: 56 boards, 2,744 LEDs. At 36 mA an LED that is about 99 A at full white on paper, eight times the 7 x 7 x 7, so each layer is fed through its own standoffs and the brightness is set for the supply.

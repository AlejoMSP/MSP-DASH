# Hub carrier board, rev D

Everything for the hub in one box. On sockets (swappable): the hub's ESP32 DevKitC (USB-C at the top edge), the
SG-IO-E017 MCP23017 module, the Adafruit MAX31856 (EGT), the CC1101 (E07-M1101D-SMA, its SMA straight through the back
wall), the ADS1115 and the SN65HVD230 CAN board. Soldered on: the GT-U7 GPS (flat, by its edge pads), the Pololu
D36V28F5 (5 V 3.2 A, up to 50 V in) and a Pololu D36V6F3 (3.3 V for the outside devices). 200 x 140 mm, 2 layers,
108 parts, 0 unconnected pads in DRC. Power traces 1.5 mm (about 3 A), ground poured on both sides.

The gauge driver (ESP32-S3 + two DRV8833s + the LED strips) is no longer on this board: it gets its own board and box
later (FUTURE) and takes its power from POWER OUT. Rev C (gauge S3 and DRV8833s on the board, never ordered), rev B and
rev A are in git history.

Files: `hub-board.kicad_pro` (KiCad 7 or 8), `hub-board.kicad_sch`, `hub-board.kicad_pcb`, `fp-lib-table` +
`msp-dash.pretty/` (the GT-U7 footprint), `hub-board-schematic.pdf`, `hub-board-gerbers.zip` (JLCPCB: 2 layers,
1.6 mm, 1 oz), `gerbers/`, `drc.rpt`, `hub-board-preview.png`. Enclosure: `hardware/enclosure/`.

## Plugs: one Molex Mini-Fit Jr (right angle, 5569-xxA2) per device

Mini-Fit Jr comes in even sizes only. Every plug that could do harm in the wrong socket has its own size. The 4-pin
ones (CAN 1, CAN 2, OLED, MPU6050, DHT22) share one layout: pin 1 = 3.3 V (or empty), pin 2 = ground, pins 3-4 =
signals, so a mix-up only swaps signals and harms nothing. Pin numbers as printed on the Molex housing.

| Ref | Plug | Pins | Wiring |
|---|---|---|---|
| J20 | 12V IN | 2 | 1 +12 V (switched by the ignition), 2 GND |
| J22, J23 | CAN 1, CAN 2 | 4 | 1 empty, 2 GND, 3 CANH, 4 CANL (wired side by side: bus in and out) |
| J24 | OLED (dash) | 4 | 1 +3.3 V out, 2 GND, 3 SDA, 4 SCL |
| J25 | MPU6050 | 4 | 1 +3.3 V out, 2 GND, 3 SDA, 4 SCL |
| J26 | DHT22 | 4 | 1 +3.3 V out, 2 GND, 3 DATA, 4 empty |
| J12 | ADS1115 | 8 | 1-4 A0-A3, 5 +5 V, 6 +3.3 V, 7-8 sensor GND |
| J11 | INPUTS | 12 | 1 fuel, 2 knob, 3 lights (12 V), 4 dimmer (12 V), 5 page next, 6 page previous, 7 +3.3 V, 8 +5 V, 9-10 sensor GND, 11-12 GND |
| J21 | POWER OUT | 18 | 1-3 +12 V out, 4-6 +5 V out, 7-9 +3.3 V out; 10-18 GND (each output has the ground pin across from it) |
| J10 | MCP23017 | 20 | 1-8 A0-A7, 9-10 GND, 11-18 B0-B7, 19 +3.3 V, 20 GND |
| J5 | EGT | screw, 2 | thermocouple + (left, yellow on a US K-type), - (right, red) |

**Sensor ground (SGND):** its own traces, joined to ground at one point (R2, 0 ohm) next to the hub's ground pin, so
loads switching on and off do not shift the analog readings. Use it for the fuel sender, knob and ADS1115 sensors.

## Power outputs (J21)

Three of each, every group behind its own resettable fuse, so a short on one outside device trips only its group
(and resets itself once the short is gone); the hub, CAN and the screens keep running.

| Group | From | Fuse | For |
|---|---|---|---|
| +12 V (pins 1-3) | after the input fuse, diode and TVS (off with the key) | F2, MF-RHT200, 2 A | gauge board, relays, 12 V gear |
| +5 V (pins 4-6) | the Pololu D36V28F5 | F3, MF-RHT200, 2 A | screens, gauge board |
| +3.3 V (pins 7-9, and pin 1 of J24-J26) | its own Pololu D36V6F3 (from the 5 V rail) | F4, MF-RHT050, 0.5 A | OLED, MPU6050, DHT22, other sensors |

The outside 3.3 V has its own regulator so a pinched sensor wire cannot pull down the DevKitC's regulator and reset
the hub. Everything together still comes through the 3 A input fuse (F1).

## Modules on sockets

Fit female headers (2.54 mm) in the module footprints. Two-row sockets use the pin-header pad pattern (pin 2 to the
right seen from above), matching the module's own header seen from its top side.

| Module | Sockets | Wiring (hub GPIO) |
|---|---|---|
| SG-IO-E017 (MCP23017, 0x27 on its DIP switch) | 1x10 PA row (VCC GND PA7..PA0), 1x10 PB row (VCC GND PB0..PB7), 1x6 I2C row (VCC GND SDA SCL INTA INTB) | 3.3 V, I2C 5/15; each PA/PB pin through 2.2k to J10; INTA/INTB not used. 4 M2 holes |
| Adafruit MAX31856 (3263) | 1x9 (VIN 3Vo GND SCK SDO SDI CS FLT DRDY) + two single sockets under its + and - holes | VIN 3.3 V, SCK 18, SDO 19, SDI 12 (10k to ground: GPIO 12 must be LOW at power-up), CS 23. 2 M2.5 holes. Leave its screw terminal off: solder one pin into each of its + and - holes, pointing down |
| CC1101 E07-M1101D-SMA | 2x4 (1 GND, 2 VCC, 3 GDO0, 4 CSN, 5 SCK, 6 MOSI, 7 MISO, 8 GDO2) | 3.3 V, GDO0 33, CSN 27, SCK 14, MOSI 13, MISO 39; GDO2 not used |
| ADS1115 (Adafruit) | 1x10 (VDD GND SCL SDA ADDR ALRT A0-A3) | 3.3 V, I2C, ADDR to GND (0x48). 2 M2.5 holes |
| SN65HVD230 (CJMCU-230) | 1x6 (VCC GND CTX CRX CANH CANL) | 3.3 V, CTX 21, CRX 22. 2 M2.5 holes |
| GT-U7 GPS | soldered flat (VCC GND RXD TXD PPS) | VCC 5 V, RXD 17, TXD 16, PPS not used. M3 screw through its hole. No tracks, vias or copper under it on the top layer |

## Inputs and outputs

- **MCP23017:** each pin through 2.2k: takes 12 V on an input (the chip's clamp limits the current to 4 mA) and still
  drives about 1.5 mA as an output (a transistor, a relay driver input, an LED).
- **Hub inputs:** fuel 1k + 3.3 V clamp (pull-up position not fitted), knob 1k + clamp, lights and dimmer 47k/10k
  dividers + clamp + 100 nF (12 V signals), page buttons 1k (to ground, internal pull-up).
- **ADS1115:** per channel 1k in series (fitted); to ground and pull-up to 3.3 V not fitted. 0-3.3 V sensor: as built;
  0-5 V: fit the divider; resistive sender (fuel, temperature): fit the pull-up.
- **Outside I2C and DHT22:** 100 ohm in series on each line; 2.2k I2C pull-ups (good for wires up to about 1.5 m at
  100 kHz: twist SDA with ground and SCL with 3.3 V, Cat5e works), 10k DHT22 pull-up.

## Lights and button (seen and pressed through the lid)

| Ref | What |
|---|---|
| LED1 red | 12 V present (straight from the supply) |
| LED2 green | 5 V present |
| LED3 yellow | CAN: blinks while CAN frames come in (hub GPIO 2, hub build 80 on) |
| SW1 | Hub factory reset (parallel to the DevKitC's BOOT, GPIO 0) |

Reset: in the first 15 s after power-up hold the button 5 s, let go, press again within 10 s. Do not hold SW1 while
switching on (that starts the DevKitC's USB flashing mode).

## Power

12 V in -> MF-RG300 PTC fuse (3 A) -> 1N5822 reverse diode -> P6KE20A TVS + 470 uF -> Pololu D36V28F5 -> 5 V. The
hub's 5 V pin takes 5 V through a 1N5819, so a USB cable and the car supply never feed each other (USB can stay
plugged in with the key on). The hub and the modules on the board run on the DevKitC's own 3.3 V; the outside 3.3 V
comes from the D36V6F3 (see Power outputs).

## Check before ordering

None of these were measured against the real parts:

1. **DevKitC rows:** 25.4 mm between the two 19-pin rows, USB-C toward the top edge. Measure yours.
2. **Pololu pin orders:** D36V28F5 EN VIN GND GND VOUT PG; D36V6F3 EN VIN GND VOUT PG. Check on Pololu's page.
3. **SN65HVD230 holes:** taken from a photo (pins down the left edge, holes 14.3 mm to the right of the pins, 1.1 mm
   and 11.4 mm below pin 1). Hold your board over the print before ordering.
4. **CC1101:** the module's two holes are not used (no drawing); the 2x4 socket holds it. The SMA end sits at the top
   edge of the board and goes through the slot in the back wall.
5. **CAN termination:** fit JP1 only if this board is at one end of the bus. Many SN65HVD230 boards already carry a
   120 ohm resistor: remove it if the bus is terminated elsewhere.
6. **GPS antenna:** SMA bulkhead jack in the round hole in the enclosure's back wall, u.FL-to-SMA pigtail (about
   15 cm) to the GT-U7.
7. **Vibration:** a strap or a dab of neutral-cure silicone over the socketed DevKitC and modules.

DRC: 0 unconnected pads, no courtyard overlaps (the SG-IO-E017's M2 holes and the MAX31856's + and - sockets have
courtyards trimmed to the real parts: `TIGHT_COURTYARD` in the generator). Left on purpose: silkscreen notes (module
outlines over their sockets, labels at the edge). Ground pads join the pour solid (no thermal spokes): a hotter iron for those joints. A newer KiCad
also lists library-version warnings: the footprints in the board file are complete.

## Parts not on a usual shopping list

Molex Mini-Fit Jr right-angle headers 5569-02A2, -04A2 (x5), -08A2, -12A2, -18A2, -20A2; matching housings 5557-xx and
crimp pins 5556; Phoenix MKDS 1,5/2-5.08 terminal; Pololu D36V28F5 and D36V6F3; Bourns MF-RG300, MF-RHT200 (x2),
MF-RHT050; SG-IO-E017; Adafruit MAX31856 (3263); E07-M1101D-SMA; GT-U7; Adafruit ADS1115; CJMCU-230 (SN65HVD230);
female headers 2.54 mm (2 x 19, 3 x 10, 1 x 9, 2 x 6, 2 x 4, 2 x 1); 3 mm LEDs (red, green, yellow); 6 mm tact
switch; SMA bulkhead jack with u.FL pigtail; M2 and M2.5 standoffs.

## Regenerating

`tools/gen_hub_board.py` holds the parts list, placement and nets. With KiCad 7's Python:

```
python3 tools/gen_hub_board.py place                     # board with parts, and hub-board.dsn for the router
java -jar freerouting-2.0.1.jar -de hub-board.dsn -do hub-board.ses -mp 100 -mt 1
python3 tools/gen_hub_board.py finish                    # routes in, ground pours, DRC
```

Freerouting 2.0.1, single-threaded (`-mt 1`): rev D routed with 0 unconnected pads. The power width (1.5 mm) goes
into the DSN as a class (`dsn_classes()` in the generator); a 1 mm strip along the board edge and the area under the
GT-U7 are keep-outs for tracks and vias.

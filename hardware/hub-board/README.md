# Hub carrier board, rev C

Everything for the car in one box: the hub's ESP32 DevKitC and the gauge ESP32-S3 Super Mini on sockets (both
swappable, USB-C ports at the top edge for flashing), and soldered on: GPS, ADS1115, MCP23017, MAX6675, CAN
transceiver, both DRV8833 gauge drivers, and a Pololu D36V28F5 regulator (5 V 3.2 A, takes up to 50 V in). The
separate gauge board is no longer needed. 200 x 140 mm, 2 layers, all through-hole, 107 parts, 0 unconnected pads in
DRC. Power traces 1.5 mm (about 3 A), coil traces 0.8 mm, ground poured on both sides.

Rev B (pluggable 3.5 mm terminals, modules on headers) and rev A are in git history.

Files: `hub-board.kicad_pro` (KiCad 7 or 8), `hub-board.kicad_sch`, `hub-board.kicad_pcb`, `hub-board-schematic.pdf`,
`hub-board-gerbers.zip` (JLCPCB: 2 layers, 1.6 mm, 1 oz), `gerbers/`, `drc.rpt`, `hub-board-preview.png`.
Enclosure: `hardware/enclosure/`.

## Plugs: one Molex Mini-Fit Jr (right angle, 5569-xxA2) per device

Mini-Fit Jr comes in even sizes only. Every plug that could do harm in the wrong socket has its own size. The 4-pin
ones (CAN 1, CAN 2, OLED, MPU6050, DHT22) share one layout: pin 1 = 3.3 V (or empty), pin 2 = ground, pins 3-4 =
signals, so a mix-up only swaps signals and harms nothing. Pin numbers as printed on the Molex housing.

| Ref | Plug | Pins | Wiring |
|---|---|---|---|
| J20 | 12V IN | 2 | 1 +12 V (switched by the ignition), 2 GND |
| J21 | POWER OUT | 6 | 1 +12 V (after the fuse and protection, off with the key), 2 +5 V, 3 +3.3 V (200 mA max), 4 GND, 5 sensor GND, 6 GND |
| J22, J23 | CAN 1, CAN 2 | 4 | 1 empty, 2 GND, 3 CANH, 4 CANL (wired side by side: bus in and out) |
| J24 | OLED (dash) | 4 | 1 +3.3 V, 2 GND, 3 SDA, 4 SCL |
| J25 | MPU6050 | 4 | 1 +3.3 V, 2 GND, 3 SDA, 4 SCL |
| J26 | DHT22 | 4 | 1 +3.3 V, 2 GND, 3 DATA, 4 empty |
| J12 | ADS1115 | 8 | 1-4 A0-A3, 5 +5 V, 6 +3.3 V, 7-8 sensor GND |
| J14 | GAUGES | 10 | tach coil A+ A- B+ B- (1-4), speedo coil A+ A- B+ B- (5-8), 9-10 empty |
| J11 | INPUTS | 12 | 1 fuel, 2 knob, 3 lights (12 V), 4 dimmer (12 V), 5 page next, 6 page previous, 7 +3.3 V, 8 +5 V, 9-10 sensor GND, 11-12 GND |
| J13 | CC1101 | 14 | 1 +3.3 V, 2 GND, 3 SCK, 4 MOSI, 5 MISO, 6 CSN, 7 GDO0, 8 GND, 9-14 empty |
| J10 | MCP23017 | 20 | 1-8 A0-A7, 9-10 GND, 11-18 B0-B7, 19 +3.3 V, 20 GND |

Thermocouple: the only screw terminal, the one on the MAX6675 module itself (at the top edge), so nothing else
sits in the thermocouple circuit.

**Sensor ground (SGND):** its own traces, joined to ground at one point (R2, 0 ohm) next to the hub's ground pin, so
loads switching on and off do not shift the analog readings. Use it for the fuel sender, knob and ADS1115 sensors.

## Inputs and outputs

- **MCP23017 (0x27):** each pin through 2.2k: takes 12 V on an input (the chip's clamp limits the current to 4 mA)
  and still drives about 1.5 mA as an output (a transistor, a relay driver input, an LED).
- **Hub inputs:** fuel 1k + 3.3 V clamp (pull-up position not fitted), knob 1k + clamp, lights and dimmer 47k/10k
  dividers + clamp + 100 nF (12 V signals), page buttons 1k (to ground, internal pull-up).
- **ADS1115:** per channel 1k in series (fitted); to ground and pull-up to 3.3 V not fitted. 0-3.3 V sensor: as built;
  0-5 V: fit the divider; resistive sender (fuel, temperature): fit the pull-up.
- **Outside modules:** 100 ohm in series on each line; 2.2k I2C pull-ups (good for the OLED wire up to 1 m at 100 kHz:
  twist SDA and SCL each with a ground), 10k DHT22 pull-up.

## Lights and buttons (seen and pressed through the lid)

| Ref | What |
|---|---|
| LED1 red | 12 V present (straight from the supply) |
| LED2 green | 5 V present |
| LED3 yellow | CAN: blinks while CAN frames come in (hub GPIO 2, hub build 80 on) |
| LED4 blue | Gauges: short blink each second while the S3 hears the hub, fast blink when it does not, on during an update (S3 GPIO 9, aircore 14 on) |
| SW1 | Hub factory reset (parallel to the DevKitC's BOOT, GPIO 0) |
| SW2 | Gauge S3 factory reset (GPIO 10) |

Reset, both boards: in the first 15 s after power-up hold the button 5 s, let go, press again within 10 s. Do not
hold SW1 while switching on (that starts the DevKitC's USB flashing mode). A gauge reset clears its calibration:
`aircore\configure.ps1` puts `calibration.txt` back.

## Power

12 V in -> MF-RG300 PTC fuse (3 A) -> 1N5822 reverse diode -> P6KE20A TVS + 470 uF -> Pololu D36V28F5 -> 5 V. The
hub's and the S3's 5 V pins each take 5 V through a 1N5819, so a USB cable and the car supply never feed each other
(USB can stay plugged in with the key on). 3.3 V comes from the DevKitC's own regulator: light loads only.

## Check before ordering

1. **DevKitC rows:** 25.4 mm between the two 19-pin rows, USB-C toward the top edge. Measure yours.
2. **S3 Super Mini:** two 9-pin rows 15.24 mm apart, USB-C toward the top edge; left row TX, RX, GP1-GP7, right row
   5V, GND, 3V3, GP13-GP8 (top to bottom). Check against your board before soldering the sockets.
3. **Module pin orders** (square pad = pin 1): DRV8833 (IN side: IN1 IN2 IN3 IN4 GND VCC; OUT side: OUT1 OUT2 OUT3
   OUT4 nFAULT nSLEEP, rows 15.24 mm apart), Pololu (EN VIN GND GND VOUT PG), MAX6675 (GND VCC SCK CS SO), GPS (VCC RX
   TX GND), ADS1115 (VDD GND SCL SDA ADDR ALRT A0-A3), SN65HVD230 (3V3 GND CTX CRX; CANH CANL). Clones differ.
4. **CAN termination:** fit JP1 only if this board is at one end of the bus. Many SN65HVD230 modules already carry a
   120 ohm resistor: remove it if the bus is terminated elsewhere.
5. **GPS antenna:** SMA bulkhead jack in the enclosure's top wall, u.FL-to-SMA pigtail (about 10 cm) to the module.
6. **Vibration:** a strap or a dab of neutral-cure silicone over each socketed ESP32.

## Parts not on a usual shopping list

Molex Mini-Fit Jr right-angle headers 5569-02A2, -04A2 (x5), -06A2, -08A2, -10A2, -12A2, -14A2, -20A2; matching
housings 5557-xx and crimp pins 5556; Pololu D36V28F5; MCP23017-E/SP (DIP-28) and socket; two DRV8833 modules;
ESP32-S3 Super Mini; female headers for the two ESP32s (2 x 19, 2 x 9); 3 mm LEDs (red, green, yellow, blue); two
6 mm tact switches; SMA bulkhead jack with u.FL pigtail.

## Regenerating

`tools/gen_hub_board.py` holds the parts list, placement and nets. With KiCad 7's Python:

```
python3 tools/gen_hub_board.py place                     # board with parts, and hub-board.dsn for the router
java -jar freerouting-2.0.1.jar --gui.enabled=false -de hub-board.dsn -do run.ses -mp 25 -mt 1
python3 tools/gen_hub_board.py finish hardware/hub-board/run.ses   # routes in, ground pours, DRC
```

Freerouting 2.0.1 single-threaded (`-mt 1`): multi-threaded and 2.1.0 runs left connections out of the .ses. If DRC
still lists unconnected pads, export a DSN from that board and route it once more (the second pass keeps the first
pass's tracks and adds the rest); that is how this board's `hub-board.ses` was made.

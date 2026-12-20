# CAI-201 hardware

Sources in `docs/ref/` (fetched by `tools/setup.sh`):
`clock.pdf` (Banggood, STC8G1K17 schematic), `CAI-201_diyleyuan_7color.pdf` (STC15W schematic
and the **display module schematic**), `SM5166P_datasheet.pdf`, `STC8G-en.pdf`.

## MCU pins (U1, DIP16)
| Pin | Net | STC8G1K17 | STC15W4xxAS / IAP15W413AS | Function |
|----:|-----|-----------|---------------------------|----------|
| 1 | SDI | P1.0 | P1.2 | display data |
| 2 | EN | P1.1 | P1.3 | digit driver enable, active high |
| 3 | R-T | P1.6/ADC6 | P1.4/ADC4 | thermistor |
| 4 | R-P | P1.7/ADC7 | P1.5/ADC5 | photoresistor |
| 5 | D0 | P5.4 (RST) | P5.4 (RST) | digit select bit 0 |
| 7 | D1 | P5.5 | P5.5 | digit select bit 1 |
| 9 | S1 | P3.0/RxD | P3.0/RxD | SET button to GND |
| 10 | S2 | P3.1/TxD | P3.1/TxD | UP button to GND |
| 11 | R-B | P3.2 | P3.2 | buzzer through a PNP, on when low |
| 12 | SCLK | P3.3 | P3.3 | DS1302 clock |
| 13 | IO | P3.4 | P3.6 | DS1302 data, 10K pull-up |
| 14 | RST | P3.5 | P3.7 | DS1302 CE |
| 15 | LE | P3.6 | P1.0 | display latch |
| 16 | CLK | P3.7 | P1.1 | display clock |

Pin 6 is +5V and pin 8 is GND. The STC15W column is drawn for an STC15W401AS; the
IAP15W413AS is assumed to match because it is in the same family and uses the same PCB.

## Display modules
Two types fit the same 8-pin header. The firmware tells them apart at power-on.

### Single colour: TM1650 (the user's clock)
- Silkscreen: GND NC NC NC SDA SCL NC 5V. So SCL is on net D0 (P5.4) and SDA on net D1 (P5.5).
- I2C-like, MSB first, with acknowledge; it has no real device address. Two-byte messages:
  `48 ctl` (bits 6-4 brightness, 0 = 8 = brightest; bit 3 must be 0; bit 0 = on) and
  `68/6A/6C/6E seg` for digits 1 to 4, with bit 0 = a ... bit 7 = dp.
- The dp functions are assumed to match the RGB module below.

### RGB: MBI5024 + SM5166P
- U1 SM5166P switches the digit anodes. On when EN=1. D1:D0 = 00, 01, 10, 11 selects
  digit 1 (left) to digit 4 (right).
- U2 and U3 are MBI5024 16-bit constant-current sinks in series: MCU, then U2, then U3. Their OE
  is tied low, so EN is the only way to blank.
- A 1 bit lights the segment. Data is taken on the rising CLK edge; LE high passes it to the outputs.
- Shift 32 bits per digit, MSB first: `00`, `BLUE`, `GREEN`, `RED`.
  In each colour byte, bit 0 = a ... bit 6 = g, bit 7 = dp.
- The dp differs per digit: 1 = "PM", 2 = both colon dots, 3 = centre dash, 4 = degree dot.

## Analog
Both sensors are the lower leg of a divider with 10K to +5V, and the ADC reference is +5V.
- NTC 10K B3950: warmer gives a lower reading.
- GL5516: brighter gives a lower reading.

## Flashing (header P1, marked ISP)
Needs a **5V-logic** USB-serial adapter. P1 carries GND, S2 (P3.1/TxD), S1 (P3.0/RxD), +5V. The kit leaves P1 empty:
solder in a 4-pin 2.54 mm header.

| Clock P1 | Adapter |
|----------|---------|
| GND | GND |
| S2 (TxD) | RXD |
| S1 (RxD) | TXD |
| +5V | 5V, through a switch or a wire you can unplug |

1. Unplug the clock's own USB power lead. Never power it from both sides.
2. Run `make flash`. At "Waiting for MCU, please cycle power", disconnect +5V for about a
   second and reconnect it.
3. If it is not detected, the chip may be staying alive through the serial lines: unplug TXD
   as well during the power cycle. Do not press the clock's buttons; they share these lines.

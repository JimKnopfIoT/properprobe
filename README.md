# ProperProbe

Watch the pins of running chips over JTAG. ProperProbe uses boundary scan to
show the pins of JTAG devices as live waveforms, without probes and without
disturbing the board. It is a Linux desktop program, made for slow signals such
as power-up sequences, resets and status lines, not for decoding fast buses.

**Also for phones:** [harbour-properprobe](https://github.com/JimKnopfIoT/harbour-properprobe)
is the version for Sailfish OS, with the adapter on the USB port of the phone.

![Waveforms of a board starting up](media/waveforms.jpg)

> **Early version.** Tested on real hardware with a J-Link, an Olimex
> ARM-USB-TINY-H, a ChipWhisperer Husky, a JTAGulator, a Raspberry Pi Pico with
> blueTag and an STM32F1. Other FTDI based adapters are untested.

## Features

- Detects the JTAG chain and finds matching BSDL files by IDCODE and by the
  length of the boundary register, measured on the chip
- Finds the JTAG, SWD or UART pins of an unknown board with a JTAGulator
  or a Raspberry Pi Pico, works with them or tells how to connect a faster adapter to them (see below)
- Samples a single line much faster with a J-Link or an FT2232H adapter and shows
  its clock rate, pulse lengths or UART data (UART only tested with simulated signals)
- Recognises by itself what moving pins carry and writes it behind them: clock
  with its frequency, UART with its baud rate, I²C clock and data, or a signal
  too fast to read. Can be switched off; the recording then has no short gaps
- Records I²C messages, also from the moment the board is switched on, and
  shows address, direction and data (FT2232H adapters manage about 100 kHz)
- Queries an STM32F1 through its debug port: read protection (RDP), memory map
  and a dump of flash, RAM or option bytes. Only reads; with read protection
  the flash stays locked
- Shows the JTAG traffic between adapter and chips, with the changed digits of
  every scan marked
- Waveforms with separate traces for pin level and output driver, including
  high impedance and pull-ups
- Two cursors that snap to edges and show the time between them; jump to the
  next or previous edge, go to a time, or type in the visible time span
- Buses: several pins shown as one hexadecimal value
- Trigger on edges, levels and bus values, with adjustable time before and after
- View of the chip from above with the levels of all pins, also all chips of
  the chain side by side, with the instruction each one has loaded
- Choice of the package, if the BSDL file describes several
- Shows behind the pin names what a pin can do or what its signal looks like.
  For an STM32F1, *Pin functions* reads what its program really uses the pins
  for (USART, SPI, I²C, CAN, USB, timer, ADC, input, output, switched off) and
  how that changes while the board starts. Not with active read protection
- Watch list with change counters that can be set back to zero, pin search
  with wildcards, own pin names
- Pins without a boundary scan cell (supply, analog, JTAG) are listed in grey,
  so it is clear why they cannot be watched
- Properties of every chip: IDCODE decoded, BSDL file, cells, instructions
- Imports signal names from Quartus `.qsf`, ISE `.ucf` and Vivado `.xdc` files
- Notices when a chip loses power or resets its JTAG logic, marks the gap and
  reconnects by itself
- Projects and VCD export, for example for GTKWave; the JTAG log can be saved
  as text
- JTAG reset and detecting the chain again without losing names and waveforms
- Watches with `SAMPLE` and leaves chips out with `BYPASS`, so by default it
  never interferes. The exceptions all come after a warning: driving pins with
  `EXTEST`, the red section (both see below) and the query of an STM32F1, which
  switches on its debug port

## Screenshots

The first pictures show the real interface with invented data: a simulated board
with made-up chips. The interface is available in English and German.

<table>
  <tr>
    <td width="50%"><a href="media/trigger.jpg"><img src="media/trigger.jpg" alt="Trigger"></a></td>
    <td width="50%"><a href="media/power-loss.jpg"><img src="media/power-loss.jpg" alt="Power loss"></a></td>
  </tr>
  <tr>
    <td>Triggered when the reset is released, with some time before it</td>
    <td>The board has lost its power, the gap is hatched</td>
  </tr>
  <tr>
    <td><a href="media/package-qfp.jpg"><img src="media/package-qfp.jpg" alt="QFP"></a></td>
    <td><a href="media/package-bga.jpg"><img src="media/package-bga.jpg" alt="BGA"></a></td>
  </tr>
  <tr>
    <td>A chip with 100 pins from above, filled means high</td>
    <td>The same chip in a ball grid package</td>
  </tr>
</table>

Orange is driven by the chip itself, green comes from outside.

### On real hardware

A soldering station with an STM32F1, recorded through a J-Link while its buttons
were pressed:

<table>
  <tr>
    <td width="50%"><a href="media/hardware-waveforms.jpg"><img src="media/hardware-waveforms.jpg" alt="Waveforms of a soldering station"></a></td>
    <td width="50%"><a href="media/hardware-package.jpg"><img src="media/hardware-package.jpg" alt="Pins of its microcontroller"></a></td>
  </tr>
  <tr>
    <td>The wide dips are button presses</td>
    <td>The microcontroller from above with its current levels</td>
  </tr>
</table>

An STM32F103RB, read through a ChipWhisperer Husky, while a program loaded into
its RAM lets the pin PA5 blink:

<table>
  <tr>
    <td width="50%"><a href="media/husky-package.jpg"><img src="media/husky-package.jpg" alt="Pins of an STM32F103RB"></a></td>
    <td width="50%"><a href="media/husky-queries.jpg"><img src="media/husky-queries.jpg" alt="Queries window"></a></td>
  </tr>
  <tr>
    <td>All pins from above, supply and JTAG pins in grey</td>
    <td>Read protection, memory map and a dump of the RAM</td>
  </tr>
  <tr>
    <td><a href="media/husky-jtag.jpg"><img src="media/husky-jtag.jpg" alt="JTAG log"></a></td>
    <td></td>
  </tr>
  <tr>
    <td>The JTAG traffic between adapter and chip</td>
    <td></td>
  </tr>
</table>

## JTAGulator: unknown boards

A JTAGulator appears on the start page like the other adapters. Its page finds
out which of the 24 channels are connected to what. Set the signal level of the
board, connect the grounds and leave VADJ open; except for listening to UART,
the search puts signals on all chosen channels. *Simulation* shows it without
hardware. It works with the original firmware 1.12.

- **JTAG**: finds TCK, TMS, TDO and TDI in about a minute for all channels, reads
  the IDCODEs ten times and shows how often the answer was the same.
- **JTAG without IDCODE**: also finds chips that have none, by sending data
  through the chain. It tries every combination of four channels, which takes
  about a minute for 8 channels, 9 minutes for 12 and more than 3 hours for 24.
- **UART**: listens until the board sends something, then tries out on which
  channel it answers to the return key. *Open terminal* talks to it, with up to
  307200 baud. Many boards only send something when they are switched on.
- **SWD**: looks for SWCLK and SWDIO; ProperProbe itself only works with JTAG.
  Search for JTAG first: chips that have both switch to SWD and do not answer to
  JTAG until the board was switched off and on. With a JTAGulator of revision B,
  SWD was not found on an STM32F103RB, only in the simulation. The firmware
  itself warns that its input circuit does not suit many SWD chips.

*Connect with the JTAGulator* then shows the chips and pins as with any other
adapter, without moving a wire. That gives about 20 samples per second. For more,
a drawing shows which wire goes to which pin of an Olimex, a J-Link or a
ChipWhisperer Husky.

**The wiring decides how well this works.** If nothing is found, or the readings
differ or are wrong, the clock is probably disturbed by TDO:

- Use short single wires, not a ribbon cable, and keep TCK away from TDO.
- Plug them in far apart. On an STM32F103RB, TDI on channel 0, TCK on 7, TMS on
  11 and TDO on 22 gave the right IDCODEs every time, while channels 0 to 3 with
  longer wires gave wrong ones.
- Up to hardware revision B the JTAGulator has 1 kΩ in every line, which makes it
  sensitive to this. Its makers
  [describe](https://github.com/grandideastudio/jtagulator/wiki/Hardware-Modifications)
  how to replace the resistor arrays R11, R12 and R13 with three of 10 Ω, Bourns
  [4816P-1-100LF](https://www.digikey.com/en/products/detail/bourns-inc/4816P-1-100LF/2566200)
  ([data sheet](https://www.bourns.com/docs/Product-Datasheets/4800P.pdf)). This
  weakens the protection against too high voltages, is at your own risk, and has
  not been tried with ProperProbe yet.

While it is used as an adapter, the JTAGulator is in its OpenOCD mode. If
ProperProbe is killed then, the device stays in that mode; the next search ends it.

Tested on an STM32F103RB with a JTAGulator of revision B: finding JTAG and UART,
recording, and loading a program into the RAM of the chip.

<table>
  <tr>
    <td width="50%"><a href="media/pin-search.jpg"><img src="media/pin-search.jpg" alt="JTAG pins found"></a></td>
    <td width="50%"><a href="media/jtagulator-uart.jpg"><img src="media/jtagulator-uart.jpg" alt="UART found"></a></td>
  </tr>
  <tr>
    <td>JTAG found, with the way to move the wires to an Olimex</td>
    <td>UART found, with a line the board has sent</td>
  </tr>
  <tr>
    <td width="50%"><a href="media/jtagulator-package.jpg"><img src="media/jtagulator-package.jpg" alt="Pins of an STM32F103RB"></a></td>
    <td width="50%"><a href="media/jtagulator-waveforms.jpg"><img src="media/jtagulator-waveforms.jpg" alt="Waveforms of a blinking pin"></a></td>
  </tr>
  <tr>
    <td>Connected with the JTAGulator, 21 samples per second</td>
    <td>A program loaded into the RAM through the JTAGulator lets PA5 blink</td>
  </tr>
</table>

## Raspberry Pi Pico with blueTag

A Raspberry Pi Pico (RP2040) with the free firmware
[blueTag](https://github.com/Aodrulez/blueTag) 2.1 finds JTAG and SWD pins as
well, and is a much faster adapter than the JTAGulator afterwards. Hold *BOOTSEL*
while plugging it in and copy the `.uf2` file onto the drive that appears.

- 16 channels, GP0 to GP15. The search always begins with GP0, so use the first
  ones. The page shows where they are on the board. Four channels take less than
  a second, all 16 several minutes.
- **3.3 V only, and no protection.** Never connect it to 5 V signals.
- Finding a UART and the terminal need extended firmware, blueTag 2.1.2 cannot do
  it. Its source is in the branch
  [uart-scan](https://github.com/JimKnopfIoT/blueTag/tree/uart-scan) of a fork.
- *Connect with the Pico* takes about 7 seconds, as the firmware leaves the USB
  for a moment. With blueTag 2.1.2 it then stays an
  adapter: unplug it once before the next search.
- A search for JTAG or SWD cannot be stopped, only by unplugging.

Tested on a Pico H with an STM32F103RB: finding JTAG and watching the pins with
blueTag 2.1.2 and the extended firmware, finding a UART, the terminal and writing
the firmware from ProperProbe with the latter.

<table>
  <tr>
    <td width="50%"><a href="media/pico-jtag.jpg"><img src="media/pico-jtag.jpg" alt="JTAG found with a Pico"></a></td>
    <td width="50%"><a href="media/pico-uart.jpg"><img src="media/pico-uart.jpg" alt="UART found with a Pico"></a></td>
  </tr>
  <tr>
    <td>JTAG found, and where the wires are</td>
    <td>A UART with its baud rate and what the board sends</td>
  </tr>
  <tr>
    <td><a href="media/pico-package.jpg"><img src="media/pico-package.jpg" alt="Pins read through a Pico"></a></td>
    <td></td>
  </tr>
  <tr>
    <td>The pins of the STM32F103RB, read through the Pico</td>
    <td></td>
  </tr>
</table>

## New firmware for a JTAGulator, Husky or Pico

*Firmware …* on the start page updates the adapter itself. ProperProbe
recognises from the file which device it is for and refuses damaged files and
those for other ChipWhisperers.

- **JTAGulator**: `JTAGulator.eeprom` from
  [its repository](https://github.com/grandideastudio/jtagulator). *Only test in
  RAM* shows whether the file runs and changes nothing permanently. Writing
  permanently does the same test first, and stops if it fails.
- **ChipWhisperer Husky**: `mcufw.bin` from the ChipWhisperer software, folder
  `hardware/firmware/cwhusky`. It erases its old firmware first, so there is no
  test in RAM. If something fails, it stays in its boot loader and the update
  can be repeated. This needs the kernel driver `cdc_acm`.
- **Raspberry Pi Pico**: `blueTag-….uf2` from
  [its repository](https://github.com/Aodrulez/blueTag). For blueTag 2.1.2 and
  a Pico without firmware hold *BOOTSEL* while plugging it in. If something fails,
  it starts its boot loader by itself and the update can be repeated.

The old firmware cannot be read out before. The boot loaders of these devices are
fixed in their chips and are not touched.

Tested on a JTAGulator of revision B, which takes about half a minute, and on a
Husky, which takes a few seconds.

## Queries to an STM32F1

The window *Queries* reads the option bytes through the ARM debug port. It
writes nothing to memory and does not halt the processor. Still, switching on
the debug port of a chip with active read protection locks its flash, also for
the program running on it: the device may hang until it is switched off and on
again, with its outputs as they were. Disconnect heaters, motors and the like
before. The window warns about this before every check.

## The red section: halting the processor, running a program from RAM

Everything that changes the connected device is marked: a red and black
stripe, and buttons filled in red with a warning sign. The window *Intervene*
collects these functions. They stay locked until you confirm the warning, and
are locked again after disconnecting.

Unlocking also reads from the chip whether its original program is running or
one in RAM, as such a program goes on when you disconnect. A program in RAM that
moves its vector table to the flash is not recognised.

For an STM32F1 it can halt the processor, show its registers, resume it, and
load a program (`.elf`, `.hex`, `.bin`) into RAM and start it, without writing
to flash. The program has to be built for the start address `0x20000000`, with
its vector table first; ProperProbe refuses programs built for flash. A reset or
a power cycle brings back the original program. Chips with active read
protection are refused.

<table>
  <tr>
    <td width="50%"><a href="media/red-section.jpg"><img src="media/red-section.jpg" alt="The red section, unlocked"></a></td>
    <td width="50%"><a href="media/red-section-ram.jpg"><img src="media/red-section-ram.jpg" alt="A program runs from RAM"></a></td>
  </tr>
  <tr>
    <td>Unlocked, with a program chosen for the RAM</td>
    <td>The program runs from RAM, the red button in the main window says so</td>
  </tr>
</table>

While the original program stands still, nothing controls the device:
disconnect heaters, motors, power supplies and the like first. A halted
processor resumes when you disconnect in the program, but not if you just
unplug the adapter.

Tested on an STM32F103RB with an Olimex ARM-USB-TINY-H and a ChipWhisperer Husky.

## Driving pins (EXTEST)

A chip can be switched from *SAMPLE* to *EXTEST* in the chain panel. ProperProbe
then controls all of its pins, not its program. The outputs start with the
values the chip drove a moment before, so nothing jumps; after that single pins
can be set to 0, 1 or Z (click on their output value in the pin list, or
`Ctrl`+`0`, `1`, `Z`, `T` for the selected pin), buses to a hex value, or the
whole chip to the safe values of its BSDL file or to all drivers off. Pins
that share an enable bit are switched on and off together; the status line
says so.

This can damage a board: an output driving against another one, or a heater
that stays on. Disconnect such loads and check the schematic first. While a
chip drives its pins, fast sampling, signal recognition, the I²C recording and
the queries are locked, as their bursts would overwrite the driven values.
*Reset* (`F8`), switching back to *SAMPLE*, disconnecting or closing the
program give the pins back to the chip.

So far EXTEST has only been tested with the simulated board, not on real
hardware.

## What it can and cannot see

Each scan takes a snapshot of all pins at once. The rate depends on the clock
of the adapter and on the length of the chain, so pulses shorter than the time
between two scans can be missed. A pin is visible if the chip has a boundary
scan cell for it; supply and JTAG pins have none.

The I²C recording samples two pins in long bursts. With an Olimex
ARM-USB-TINY-H this reaches about 470 000 samples per second on real hardware,
enough for 100 kHz; a J-Link is only fast enough for buses up to about 10 kHz.
The I²C window itself has so far only been tested with a simulated board. Use the release build: a debug build
with sanitizers is too slow and misses most of the traffic.

The shape of a package is not part of a BSDL file. It is guessed from the pin
numbers and can be changed by hand. Rectangular packages are drawn as squares.

## Adapters

SEGGER J-Link, JTAGulator, Raspberry Pi Pico with blueTag, and FTDI based adapters in MPSSE mode: Olimex
ARM-USB-TINY(-H) and ARM-USB-OCD(-H), TUMPA, ChipWhisperer Husky, and FT2232D/H
boards.

How often they read all pins, measured with an STM32F1:

| Adapter | Samples per second | JTAG clock | I²C recording |
|---|---|---|---|
| SEGGER J-Link | about 3300 to 3700 | 6 to 15 MHz | up to about 10 kHz |
| Olimex ARM-USB-TINY-H | about 3300 to 3500 | 6 to 15 MHz | up to about 100 kHz |
| ChipWhisperer Husky | about 700 to 880 | fixed, about 500 kHz | too slow |
| Raspberry Pi Pico with blueTag | about 830 with blueTag 2.1.2, 910 to 920 with the extended firmware | set by its firmware | too slow |
| JTAGulator | about 21 | set by its firmware | too slow |

At 1 MHz, the setting on the start page, the J-Link reaches about 1900. Not all
adapters were measured on the same board, so small differences mean nothing. Longer chains are slower.

A ChipWhisperer Husky is switched to JTAG when connecting, which takes a few
seconds. This needs the file `bitstream.bit` from the ChipWhisperer software 7,
folder `hardware/firmware/cwhusky`, in the documents or download folder; it is
not included here. The upper header then is laid out like a 20-pin JTAG connector
(TDI = D7, TMS = D6, TCK = D5, TDO = D3), but its pin 1 supplies 3.3 V and must
not be connected to a powered board. The clock is fixed at about 500 kHz, too
slow for recording I²C.
Its firmware 1.8.0, which comes with ChipWhisperer 7.0.0, switches to this mode
but does not process any command in it, so JTAG does not work with it. Tested
with a build of 1.8.0 in which the main loop calls `MPSSE_main_sendrecv_byte()`
again.

## Build

Needs CMake, a C++20 compiler, Qt 6.8 or later, the Qt Linguist tools,
libftdi 1.x, libjaylink and, for the tests, GoogleTest.

    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build
    ctest --test-dir build

Without the tests: add `-DBUILD_TESTING=OFF`.

## Use

Try it without hardware:

    build/properprobe --demo           # simulated board
    build/properprobe --demo --arm     # wait for the trigger right away
    build/properprobe --demo --chip 1  # show a package

With an adapter:

1. Choose the folder with your BSDL files on the start page. You get them
   from the chip manufacturer or from [bsdl.info](https://bsdl.info). Take care
   to pick exactly the right chip family: different ones can share an IDCODE.
2. Click on the adapter. Chips whose IDCODE fits a file are assigned by
   themselves, others with the *BSDL* button.
3. Search for pins on the left and add them with *∿*, or several at once with
   *Show all* or *Bus …*.

The interface follows the language of the system. Another one can be chosen at
the top right of the start page, or for one start with `--language en`.

| Key | |
|---|---|
| `Space`, `F5` | start and stop recording |
| `T` | wait for the trigger |
| `F`, `L` | show everything, follow the end |
| `+`, `-`, `Ctrl`+wheel | zoom |
| click, `Shift`+click | cursor A, cursor B |
| `←`, `→` | previous, next edge of the clicked waveform, or of all |
| `G` | go to a time |
| `✕` in its label, right click on it | remove one cursor |
| `Esc` | remove both cursors, close the package view |
| `Ctrl+F`, `F3` | search |
| `Ctrl+S`, `Ctrl+O` | save and open a project |
| `F2` | detect the chain again |
| `F8` | JTAG reset, gives driven pins back |
| `Ctrl+0`, `Ctrl+1`, `Ctrl+Z`, `Ctrl+T` | set the selected pin to 0, 1, Z or toggle it (EXTEST only) |

There is also a command line tool:

    build/properprobe-cli list
    build/properprobe-cli detect
    build/properprobe-cli pins --volts 3.3   # with a JTAGulator or blueTag
    build/properprobe-cli firmware FILE [--trial | --write]   # for a JTAGulator, Husky or Pico itself
    build/properprobe-cli sample --bsdl 0=chip.bsd --count 100

## License

GPL-3.0-or-later. See [LICENSE](LICENSE).

LLM assisted development

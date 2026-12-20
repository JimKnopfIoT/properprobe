# ProperProbe

Watch the pins of running chips over JTAG. ProperProbe uses boundary scan to
show the pins of JTAG devices as live waveforms, without probes and without
disturbing the board. It is a Linux desktop program, made for slow signals such
as power-up sequences, resets and status lines, not for decoding fast buses.

![Waveforms of a board starting up](media/waveforms.jpg)

> **Early version.** Tested on real hardware with a J-Link, an Olimex
> ARM-USB-TINY-H and an STM32F1. Other FTDI based adapters are untested.

## Features

- Detects the JTAG chain and finds matching BSDL files by IDCODE and by the
  length of the boundary register, measured on the chip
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
- Two cursors that snap to edges and show the time between them
- Buses: several pins shown as one hexadecimal value
- Trigger on edges, levels and bus values, with adjustable time before and after
- View of the chip from above with the levels of all pins
- Choice of the package, if the BSDL file describes several
- Watch list with change counter, pin search with wildcards, own pin names
- Imports signal names from Quartus `.qsf`, ISE `.ucf` and Vivado `.xdc` files
- Notices when a chip loses power or resets its JTAG logic, marks the gap and
  reconnects by itself
- Projects and VCD export, for example for GTKWave
- Only loads the `SAMPLE` and `BYPASS` instructions, so it never drives pins.
  The one exception is the query of an STM32F1, which switches on its debug
  port and asks first

## Screenshots

The first pictures show the real interface with invented data: a simulated board
with made-up chips. The interface is available in English and German.

<table>
  <tr>
    <td width="50%"><a href="media/trigger.jpg"><img src="media/trigger.jpg" alt="Trigger"></a></td>
    <td width="50%"><a href="media/power-loss.jpg"><img src="media/power-loss.jpg" alt="Power loss"></a></td>
  </tr>
  <tr>
    <td>Triggered when the boot code reaches 2A, with two cursors</td>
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

## Queries to an STM32F1

The window *Queries* reads the option bytes through the ARM debug port. It
writes nothing to memory and does not halt the processor. Still, switching on
the debug port of a chip with active read protection locks its flash, also for
the program running on it: the device may hang until it is switched off and on
again, with its outputs as they were. Disconnect heaters, motors and the like
before. The window warns about this before every check.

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

SEGGER J-Link, and FTDI based adapters in MPSSE mode: Olimex ARM-USB-TINY(-H) and ARM-USB-OCD(-H),
TUMPA, ChipWhisperer Husky, and FT2232D/H boards.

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
| `Space` | start and stop recording |
| `T` | wait for the trigger |
| `F`, `L` | show everything, follow the end |
| `+`, `-`, `Ctrl`+wheel | zoom |
| click, `Shift`+click | cursor A, cursor B |
| `Esc` | remove the cursors, close the package view |
| `Ctrl+F`, `Ctrl+S`, `Ctrl+O` | search, save and open a project |

There is also a command line tool:

    build/properprobe-cli list
    build/properprobe-cli detect
    build/properprobe-cli sample --bsdl 0=chip.bsd --count 100

## License

GPL-3.0-or-later. See [LICENSE](LICENSE).

LLM assisted development

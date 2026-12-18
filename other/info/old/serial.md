# The serial port

A byte stream between the machine and something on the host. The port itself is generic; what is
on the other end is a *backend*, chosen in the machine config. The only one so far is a MIDI input
device.

```
MIDI keyboard -> osnd::MidiInput (RtMidi's thread) -> SerialPort's FIFO -> registers (MMIO)
  -> the kernel's /dev/serial -> std::fs::read -> std::midi::Input (events)
```

## Binding a device

In the machine config file:

```
serial = midi:Digital Piano MIDI 1
```

`dtools midi-devices` prints that line for every MIDI input device of the computer. The names leave
out the numbers ALSA adds on Linux ("... 28:0"), which change between boots; a part of the name is
enough when only one device has it. `serial = none`, or no line: nothing is bound. A device that
isn't there when the machine starts is a warning, and the port stays unbound until the next start
(there is no hot plugging). `drun` never binds anything.

## Registers (0x01000A00 - 0x01000A3F)

Big endian words, writable in supervisor mode only. SDK: `dr::SerialRegisters`, `SerialStatus`,
`SerialControl`, `SerialBackends`.

| Offset | Name | | |
|---|---|---|---|
| 0x00 | ID | R | `0x53455230` ("SER0") |
| 0x04 | Status | R | bit 0 RxAvailable, bit 1 TxReady, bit 2 RxOverflow (until ClearOverflow), bit 3 Bound |
| 0x08 | Control | RW | bit 0 Enable, bit 1 RxInterrupt (reserved: no effect yet), bit 2 FlushRx, bit 3 ClearOverflow (2 and 3 read back as 0) |
| 0x0C | RxData | R | reading takes the oldest byte out (bits 0-7); only bit 31 set: there was none |
| 0x10 | RxCount | R | bytes waiting |
| 0x14 | TxData | W | sends the low byte (a MIDI input ignores it) |
| 0x18 | Backend | R | 0 none, 1 MIDI input |
| 0x1C | | | reserved |
| 0x20 | Name | R | 32 bytes, 0 padded: the bound device's name (31 characters at most) |

- Until Enable is set, what arrives is thrown away.
- The FIFO holds 4096 bytes. A message that doesn't fit is dropped whole (RxOverflow), so the stream
  never has half a message in it.
- A reset disables the port and empties it; the device stays bound.

## In DragonOS programs

Programs run in user mode and can't touch the registers: the kernel gives them `/dev/serial`
(`dragon-os/dev/serial_dev.ds`), one program at a time. For MIDI, `std::midi::Input`:

```
var midi: std::midi::Input;
var r: i32 = midi.open();                 // NotConnected, Busy, ...
var e: std::midi::Event;
while (midi.read(e, false) == 0) {        // everything there is now; true (the default): waits
    if (e.is_note_on()) ...               // e.note(), e.velocity(), e.channel
    else if (e.is_note_off()) ...
    else if (e.is_control(std::midi::Controllers.Sustain)) ...   // e.data2
}
```

For the bytes themselves: `std::serial::open()`, then `std::fs::read(fd, buffer, size, flags)`
(`std::fs::ReadFlags.NoWait`: `WouldBlock` instead of waiting), `std::serial::get_info`, `flush`.
`user_programs/midimon` is a complete example.

## Adding a backend

A class implementing `hw::interface::ISerialBackend` (`src/hardware/SerialPort.hpp`): it calls
`SerialPort::receive()` with its bytes, from any thread. Then a prefix for it in
`bindSerialBackend` (`src/hardware/SerialBackends.cpp`) and a number in `ISerialBackend::eType`, the
SDK's `dr::SerialBackends` and libcore's `std::serial::Backends`.

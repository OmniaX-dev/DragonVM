#pragma once

#include "SerialPort.hpp"

namespace dragon
{
	namespace hw
	{
		// Plugs into the port what the machine config's "serial" says:
		//     none                  nothing (the same as leaving it out)
		//     midi:<device name>    a MIDI input device of the host, as "dtools midi-devices" names it:
		//                           the port receives its messages, as they come down a MIDI cable
		//                           (always with their status byte; SysEx, clock and active sensing
		//                           left out)
		// False (nothing plugged in, outError says why) when that isn't possible.
		bool bindSerialBackend(interface::SerialPort& port, const String& description, String& outError);
	}
}

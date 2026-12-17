#include "SerialBackends.hpp"
#include <osnd/midi/MidiInput.hpp>

namespace dragon
{
	namespace hw
	{
		namespace
		{
			class MidiInBackend : public interface::ISerialBackend
			{
				public:
					inline MidiInBackend(interface::SerialPort& port)
					{
						// (on RtMidi's thread, as each message arrives)
						m_input.setCallback([&port](const osnd::MidiMessage& message) {
							port.receive(message.data.data(), cast<u32>(message.data.size()));
						});
					}
					inline bool open(const String& device, String& outError)
					{
						if (m_input.open(device))
							return true;
						outError = m_input.getLastError();
						return false;
					}
					inline eType getType(void) const override { return eType::MidiIn; }
					inline String getName(void) const override { return m_input.getDevice().name; }

				private:
					osnd::MidiInput m_input;
			};
		}

		bool bindSerialBackend(interface::SerialPort& port, const String& description, String& outError)
		{
			port.unbind();
			String text = description;
			text.trim();
			if (text.empty() || text.new_toLower() == "none")
				return true;
			const std::string full = text.cpp_str();
			const size_t colon = full.find(':');
			String kind = full.substr(0, colon);
			kind.trim().toLower();
			if (kind == "midi" && colon != std::string::npos)
			{
				String device = full.substr(colon + 1);
				device.trim();
				auto backend = std::make_unique<MidiInBackend>(port);
				if (!backend->open(device, outError))
					return false;
				port.bind(std::move(backend));
				return true;
			}
			outError = String("Unknown serial device: ").add(text).add(" (expected none, or midi:<device name>)");
			return false;
		}
	}
}

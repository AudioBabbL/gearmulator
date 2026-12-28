// Boots an SC-8850 and talks to the test SysEx channel: probe the front-panel part, select one,
// and ask the firmware for that part's GS state. Needs the SC-8850 ROMs.
#include "88lib/boards/sc8850.h"
#include "88lib/gs/gs.h"
#include "88lib/hardwareDevice.h"
#include "88lib/rom/romloader.h"
#include "88lib/sc8850PartControl.h"
#include "baseLib/os.h"
#include "cpu/common/test_util.hpp"
#include "synthLib/romLoader.h"

#include <cstdlib>
#include <string>
#include <vector>

using namespace emu88Lib;

namespace
{
	constexpr uint32_t g_block = 256;

	void process(HardwareDevice& _device, const std::vector<synthLib::SMidiEvent>& _in,
	             std::vector<synthLib::SMidiEvent>& _out, const uint32_t _samples)
	{
		synthLib::TAudioOutputs outputs{};
		std::vector<float> left(_samples), right(_samples);
		outputs[0] = left.data();
		outputs[1] = right.data();
		_device.process({}, outputs, _samples, _in, _out);
	}

	synthLib::SMidiEvent sysexEvent(const synthLib::SysexBuffer& _sysex)
	{
		synthLib::SMidiEvent event(synthLib::MidiEventSource::Host);
		event.sysex = _sysex;
		return event;
	}

	const synthLib::SMidiEvent* findOurs(const std::vector<synthLib::SMidiEvent>& _out, const sc8850Part::Command _command)
	{
		for(const auto& event : _out)
		{
			if(sc8850Part::isOurs(event.sysex) &&
			   event.sysex[synthLib::fp::g_typeIndex + 1] == static_cast<uint8_t>(_command))
				return &event;
		}
		return nullptr;
	}

	bool hasDt1(const std::vector<synthLib::SMidiEvent>& _out, const uint32_t _address)
	{
		for(const auto& event : _out)
		{
			gs::Dt1 dt1;
			if(gs::parseDt1(event.sysex.data(), event.sysex.size(), dt1) && dt1.address == _address)
				return true;
		}
		return false;
	}

	int tabScore(const HardwareDevice::DisplaySnapshot& _display, const int _x0, const int _x1)
	{
		const auto& screen = _display.screens[0];
		if(screen.mono.size() < static_cast<size_t>(screen.width) * screen.height)
			return -1;
		int bits = 0;
		for(int y = 56; y < 64; ++y)
			for(int x = _x0; x < _x1; ++x)
				bits += screen.mono[static_cast<size_t>(y) * screen.width + x] ? 1 : 0;
		return bits;
	}

	int highlightedBank(const HardwareDevice& _device)
	{
		const auto display = _device.displaySnapshot();
		const int scores[] = {
			tabScore(display, 0, 40),
			tabScore(display, 40, 80),
			tabScore(display, 80, 120),
			tabScore(display, 120, 160)
		};
		int best = 0;
		for(int bank = 1; bank < 4; ++bank)
			if(scores[bank] < scores[best])
				best = bank;
		return best;
	}
}

int main(int _argc, char** _argv)
{
	baseLib::disableErrorDialogs();

	const char* folder = _argc > 1 ? _argv[1] : std::getenv("EMU88_SC8850_TEST_ROM_DIR");
	if(!folder)
		folder = "C:\\Users\\DSB\\Documents\\The Usual Suspects\\88emuPlayer";
	synthLib::RomLoader::addSearchPath(folder, true);
	if(!RomLoader::isDeviceAvailable(DeviceModel::Sc8850))
		return 77;

	synthLib::DeviceCreateParams params;
	params.customData = static_cast<uint32_t>(DeviceModel::Sc8850);
	BootOptions boot;
	boot.factoryReset = true;
	boot.fastBoot = true;
	HardwareDevice device(params, boot);
	CHECK(device.isValid());
	if(!device.isValid())
		return test::finish("sc8850PartControl");

	std::vector<synthLib::SMidiEvent> out;
	process(device, {}, out, g_block);

	const auto bootPart = device.selectedPart();
	CHECK(bootPart >= 0 && bootPart < 64);

	process(device, {sysexEvent(sc8850Part::probeSelected())}, out, g_block);
	uint8_t linear = 0xff, group = 0xff, part = 0xff;
	const auto* probe = findOurs(out, sc8850Part::Command::ProbeSelected);
	CHECK(probe);
	CHECK(probe && sc8850Part::parseSelectedReply(probe->sysex, linear, group, part));
	CHECK_EQ(static_cast<int>(linear), bootPart);

	// A reply fed back in on the same port must not start another answer.
	if(probe)
	{
		process(device, {sysexEvent(probe->sysex)}, out, g_block);
		CHECK(!findOurs(out, sc8850Part::Command::ProbeSelected));
	}

	process(device, {sysexEvent(sc8850Part::setSelected(18))}, out, 1024);
	probe = findOurs(out, sc8850Part::Command::ProbeSelected);
	CHECK(probe && sc8850Part::parseSelectedReply(probe->sysex, linear, group, part));
	CHECK_EQ(linear, 18);
	CHECK_EQ(group, 1);
	CHECK_EQ(part, 3);
	CHECK_EQ(device.selectedPart(), 18);
	process(device, {}, out, 3200);
	CHECK_EQ(highlightedBank(device), 1);

	process(device, {sysexEvent(sc8850Part::next())}, out, g_block);
	CHECK_EQ(device.selectedPart(), 19);

	process(device, {sysexEvent(sc8850Part::peekWorkRam(Sc8850::FrontPanelPartAddress, 1))}, out, g_block);
	const auto* peek = findOurs(out, sc8850Part::Command::PeekWorkRam);
	CHECK(peek);
	if(peek)
	{
		const auto* payload = peek->sysex.data() + synthLib::fp::g_typeIndex + 1;
		CHECK_EQ(payload[0], static_cast<uint8_t>(sc8850Part::Command::PeekWorkRam));
		CHECK_EQ(payload[1], 1);
		const auto value = static_cast<uint8_t>((payload[2] << 4) | payload[3]);
		CHECK_EQ(value, 19);
	}

	// Roland GS SysEx still reaches the firmware.
	synthLib::SMidiEvent gsReset(synthLib::MidiEventSource::Host);
	const auto reset = gs::dt1(gs::g_gsReset, 0);
	gsReset.sysex.assign(reset.begin(), reset.end());
	process(device, {gsReset}, out, g_block);
	CHECK(!findOurs(out, sc8850Part::Command::ProbeSelected));

	process(device, {sysexEvent(sc8850Part::setSelected(18))}, out, 1024);
	CHECK_EQ(device.selectedPart(), 18);

	std::vector<synthLib::SMidiEvent> stateOut;
	process(device, {sysexEvent(sc8850Part::probePartState(18))}, stateOut, 3200);
	const auto* state = findOurs(stateOut, sc8850Part::Command::ProbePartState);
	CHECK(state && sc8850Part::parseSelectedReply(state->sysex, linear, group, part));
	CHECK_EQ(linear, 18);
	CHECK(hasDt1(stateOut, gs::partAddress(2, gs::PartParam::ToneNumber)));
	CHECK(hasDt1(stateOut, gs::partAddress(2, gs::PartParam::Level)));

	const synthLib::SMidiEvent* toneDump = nullptr;
	for(const auto& event : stateOut)
	{
		gs::Dt1 dt1;
		if(gs::parseDt1(event.sysex.data(), event.sysex.size(), dt1) &&
		   dt1.address == gs::partAddress(2, gs::PartParam::ToneNumber))
		{
			toneDump = &event;
			break;
		}
	}
	CHECK(toneDump);

	// A later program change must survive the dumped DT1 looping back in.
	synthLib::SMidiEvent bankMsb(synthLib::MidiEventSource::Host);
	bankMsb.port = 1;
	bankMsb.a = 0xb2;
	bankMsb.b = 0;
	bankMsb.c = 0;
	synthLib::SMidiEvent bankLsb(synthLib::MidiEventSource::Host);
	bankLsb.port = 1;
	bankLsb.a = 0xb2;
	bankLsb.b = 32;
	bankLsb.c = 4;
	synthLib::SMidiEvent program(synthLib::MidiEventSource::Host);
	program.port = 1;
	program.a = 0xc2;
	program.b = 1;
	program.c = 0;
	process(device, {bankMsb, bankLsb, program}, out, 3200);
	std::vector<synthLib::SMidiEvent> afterPc;
	process(device, {sysexEvent(sc8850Part::probePartState(18))}, afterPc, 3200);
	bool changedTone = false;
	for(const auto& event : afterPc)
	{
		gs::Dt1 dt1;
		if(gs::parseDt1(event.sysex.data(), event.sysex.size(), dt1) &&
		   dt1.address == gs::partAddress(2, gs::PartParam::ToneNumber) && dt1.size >= 2)
			changedTone = dt1.data[1] == 1;
	}
	CHECK(changedTone);

	if(toneDump)
		process(device, {*toneDump}, out, 3200);

	std::vector<synthLib::SMidiEvent> afterLoop;
	process(device, {sysexEvent(sc8850Part::probePartState(18))}, afterLoop, 3200);
	bool keptNewTone = false;
	for(const auto& event : afterLoop)
	{
		gs::Dt1 dt1;
		if(gs::parseDt1(event.sysex.data(), event.sysex.size(), dt1) &&
		   dt1.address == gs::partAddress(2, gs::PartParam::ToneNumber) && dt1.size >= 2)
			keptNewTone = dt1.data[1] == 1;
	}
	CHECK(keptNewTone);

	// Bank-port notes play the part; they do not move the front panel.
	// Panel selection stays on the Part Bridge SysEx path.
	process(device, {sysexEvent(sc8850Part::setSelected(18))}, out, 1024);
	CHECK_EQ(device.selectedPart(), 18);
	process(device, {}, out, 3200);
	CHECK_EQ(highlightedBank(device), 1);

	auto noteOn = [](const uint8_t _port, const uint8_t _channel)
	{
		synthLib::SMidiEvent event(synthLib::MidiEventSource::Host);
		event.port = _port;
		event.a = static_cast<uint8_t>(0x90 | (_channel - 1));
		event.b = 60;
		event.c = 100;
		return event;
	};
	process(device, {noteOn(0, 1)}, out, 1024);
	CHECK_EQ(device.selectedPart(), 18);
	process(device, {}, out, 3200);
	CHECK_EQ(highlightedBank(device), 1);
	process(device, {noteOn(1, 3)}, out, 1024);
	CHECK_EQ(device.selectedPart(), 18);
	process(device, {noteOn(2, 16)}, out, 1024);
	CHECK_EQ(device.selectedPart(), 18);
	process(device, {noteOn(3, 2)}, out, 1024);
	CHECK_EQ(device.selectedPart(), 18);
	process(device, {}, out, 3200);
	CHECK_EQ(highlightedBank(device), 1);

	synthLib::SMidiEvent noteOff(synthLib::MidiEventSource::Host);
	noteOff.port = 0;
	noteOff.a = 0x80;
	noteOff.b = 60;
	noteOff.c = 0;
	process(device, {noteOff}, out, g_block);
	CHECK_EQ(device.selectedPart(), 18);
	CHECK_EQ(highlightedBank(device), 1);

	process(device, {sysexEvent(sc8850Part::setSelected(49))}, out, 1024);
	CHECK_EQ(device.selectedPart(), 49);
	process(device, {}, out, 3200);
	CHECK_EQ(highlightedBank(device), 3);

	// F pulses are real panel presses. On the play page they change the bank tab.
	process(device, {sysexEvent(sc8850Part::setSelected(0))}, out, 1024);
	process(device, {}, out, 3200);
	CHECK_EQ(device.selectedPart() / 16, 0);
	CHECK_EQ(highlightedBank(device), 0);

	process(device, {sysexEvent(sc8850Part::pulseFButton(2))}, out, 1024);
	CHECK(!findOurs(out, sc8850Part::Command::PulseFButton));
	process(device, {}, out, 3200);
	CHECK_EQ(device.selectedPart() / 16, 1);
	CHECK_EQ(highlightedBank(device), 1);

	process(device, {sysexEvent(sc8850Part::pulseFButton(4))}, out, 1024);
	process(device, {}, out, 3200);
	CHECK_EQ(device.selectedPart() / 16, 3);
	CHECK_EQ(highlightedBank(device), 3);

	CHECK(!device.pulseFButton(0));
	CHECK(!device.pulseFButton(5));

	const auto ledBit = [](const HardwareDevice& _device, const Sc8850::Led _led)
	{
		return (_device.displaySnapshot().leds & (1u << static_cast<uint8_t>(_led))) != 0;
	};

	CHECK(!ledBit(device, Sc8850::Led::Edit));
	process(device, {sysexEvent(sc8850Part::pulsePanelButton(static_cast<uint8_t>(Sc8850Button::Edit)))}, out, 1024);
	CHECK(!findOurs(out, sc8850Part::Command::PulsePanelButton));
	process(device, {}, out, 3200);
	CHECK(ledBit(device, Sc8850::Led::Edit));

	CHECK(device.pulsePanelButton(static_cast<int>(Sc8850Button::Edit)));
	process(device, {}, out, 3200);
	CHECK(!ledBit(device, Sc8850::Led::Edit));

	process(device, {sysexEvent(sc8850Part::pulsePanelButton(static_cast<uint8_t>(Sc8850Button::Effects)))}, out, 1024);
	process(device, {}, out, 3200);
	CHECK(ledBit(device, Sc8850::Led::Effects));
	CHECK(device.pulsePanelButton(static_cast<int>(Sc8850Button::Effects)));
	process(device, {}, out, 3200);
	CHECK(!ledBit(device, Sc8850::Led::Effects));

	CHECK(device.pulsePanelButton(static_cast<int>(Sc8850Button::Variation)));
	CHECK(device.pulsePanelButton(static_cast<int>(Sc8850Button::Instrument)));
	CHECK(device.pulsePanelButton(static_cast<int>(Sc8850Button::Dec)));
	CHECK(device.pulsePanelButton(static_cast<int>(Sc8850Button::Inc)));
	process(device, {}, out, 3200);

	CHECK(!device.pulsePanelButton(-1));
	CHECK(!device.pulsePanelButton(static_cast<int>(Sc8850Button::Count)));

	process(device, {sysexEvent(sc8850Part::turnEncoder(1))}, out, 1024);
	CHECK(!findOurs(out, sc8850Part::Command::TurnEncoder));
	process(device, {sysexEvent(sc8850Part::turnEncoder(-1))}, out, 1024);
	CHECK(!findOurs(out, sc8850Part::Command::TurnEncoder));

	return test::finish("sc8850PartControl");
}

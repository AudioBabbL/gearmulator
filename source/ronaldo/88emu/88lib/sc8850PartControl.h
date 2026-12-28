#pragma once

#include "synthLib/frontPanelSysex.h"
#include "synthLib/midiTypes.h"

#include <cstdint>
#include <vector>

namespace emu88Lib::sc8850Part
{
	// Test channel on the Gearmulator front-panel SysEx header. 0x7D is the MMA
	// non-commercial id, so these frames never collide with Roland GS (0x41).
	//
	//   F0 7D 54 75 53 60 <cmd> [payload] F7
	//
	// Payload bytes are 7-bit. Selected part is linear 0-63 (group = n/16, part = n%16+1).
	constexpr uint8_t g_type = 0x60;

	enum class Command : uint8_t
	{
		ProbeSelected	= 0x01,	// reply: cmd, linear, group, part
		SetSelected		= 0x02,	// linear, or group then part (1-16)
		Previous		= 0x03,
		Next			= 0x04,
		ProbePartState	= 0x05,	// optional linear; reply as ProbeSelected, then GS RQ1 on that group
		PeekWorkRam		= 0x10,	// 8 address nibbles, count 1-16; reply: cmd, count, two nibbles per byte
		PokeWorkRam		= 0x11,	// 8 address nibbles, two value nibbles
		PulseFButton	= 0x12,	// F number 1-4; pulses that panel switch
		PulsePanelButton = 0x13,	// Sc8850Button index; pulses that panel switch
		TurnEncoder	= 0x14	// detents as value-64, -63..+63; VALUE wheel
	};

	inline synthLib::SysexBuffer begin(const Command _command)
	{
		synthLib::SysexBuffer sysex;
		sysex.assign(std::begin(synthLib::fp::g_header), std::end(synthLib::fp::g_header));
		sysex.push_back(g_type);
		sysex.push_back(static_cast<uint8_t>(_command));
		return sysex;
	}

	inline void finish(synthLib::SysexBuffer& _sysex)
	{
		_sysex.push_back(0xf7);
	}

	inline synthLib::SysexBuffer probeSelected()
	{
		auto s = begin(Command::ProbeSelected);
		finish(s);
		return s;
	}

	inline synthLib::SysexBuffer setSelected(const uint8_t _linear)
	{
		auto s = begin(Command::SetSelected);
		s.push_back(_linear & 0x7f);
		finish(s);
		return s;
	}

	inline synthLib::SysexBuffer previous()
	{
		auto s = begin(Command::Previous);
		finish(s);
		return s;
	}

	inline synthLib::SysexBuffer next()
	{
		auto s = begin(Command::Next);
		finish(s);
		return s;
	}

	inline synthLib::SysexBuffer pulseFButton(const uint8_t _f)
	{
		auto s = begin(Command::PulseFButton);
		s.push_back(_f & 0x7f);
		finish(s);
		return s;
	}

	inline synthLib::SysexBuffer pulsePanelButton(const uint8_t _button)
	{
		auto s = begin(Command::PulsePanelButton);
		s.push_back(_button & 0x7f);
		finish(s);
		return s;
	}

	inline synthLib::SysexBuffer turnEncoder(const int _detents)
	{
		auto s = begin(Command::TurnEncoder);
		const auto clamped = _detents < -63 ? -63 : _detents > 63 ? 63 : _detents;
		s.push_back(static_cast<uint8_t>(clamped + 64));
		finish(s);
		return s;
	}

	inline synthLib::SysexBuffer probePartState()
	{
		auto s = begin(Command::ProbePartState);
		finish(s);
		return s;
	}

	inline synthLib::SysexBuffer probePartState(const uint8_t _linear)
	{
		auto s = begin(Command::ProbePartState);
		s.push_back(_linear & 0x7f);
		finish(s);
		return s;
	}

	inline void pushAddress(synthLib::SysexBuffer& _sysex, const uint32_t _address)
	{
		synthLib::fp::pushNibbles(_sysex, _address, 8);
	}

	inline synthLib::SysexBuffer peekWorkRam(const uint32_t _address, const uint8_t _count)
	{
		auto s = begin(Command::PeekWorkRam);
		pushAddress(s, _address);
		s.push_back(_count & 0x7f);
		finish(s);
		return s;
	}

	inline bool isOurs(const synthLib::SysexBuffer& _sysex)
	{
		return synthLib::fp::isFrontPanel(_sysex) && _sysex[synthLib::fp::g_typeIndex] == g_type;
	}

	inline bool parseSelectedReply(const synthLib::SysexBuffer& _sysex, uint8_t& _linear, uint8_t& _group, uint8_t& _part)
	{
		if(!isOurs(_sysex) || _sysex.size() != synthLib::fp::g_headerSize + 6)
			return false;
		const auto cmd = _sysex[synthLib::fp::g_typeIndex + 1];
		if(cmd != static_cast<uint8_t>(Command::ProbeSelected) &&
		   cmd != static_cast<uint8_t>(Command::ProbePartState))
			return false;
		_linear = _sysex[synthLib::fp::g_typeIndex + 2];
		_group = _sysex[synthLib::fp::g_typeIndex + 3];
		_part = _sysex[synthLib::fp::g_typeIndex + 4];
		return _linear < 64 && _group < 4 && _part >= 1 && _part <= 16;
	}
}

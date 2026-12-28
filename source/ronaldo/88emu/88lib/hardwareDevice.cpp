#include "88lib/hardwareDevice.h"

#include "88lib/gs/gs.h"
#include "88lib/rom/romloader.h"
#include "88lib/sc8850PartControl.h"
#include "synthLib/frontPanelSysex.h"
#include "88lib/boards/sc88.h"
#include "88lib/boards/sc8850.h"
#include "88lib/boards/sc8820.h"
#include "88lib/boards/cm32p.h"
#include "88lib/boards/laBoard.h"
#include "88lib/boards/cm64.h"
#include "88lib/boards/miig5.h"
#include "88lib/boards/mv30.h"
#include "88lib/boards/nu10b.h"
#include "88lib/boards/nu20b.h"
#include "88lib/boards/proe.h"
#include "hardwareLib/lcdfonts.h"
#include "88lib/boards/sc55Board.h"
#include "88lib/boards/sc88pro.h"
#include "88lib/boards/sc88types.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace emu88Lib
{
	namespace
	{
		constexpr float g_dacScale = 1.0f / static_cast<float>(xpLib::XP::outputFullScale);
		// A press and its release must remain visible to firmware even when a very
		// fast pointer click delivers both edges inside one host audio block.
		constexpr uint64_t g_minimumPanelEdgeSamples = 64;
		// Longer than any supported board's power-on intro.
		constexpr float g_fastBootSeconds = 10.0f;

		using Screen = HardwareDevice::DisplaySnapshot::Screen;

		// A character panel as a dot grid: 5x8 glyphs on a 6x9 pitch, the low 16 codes taken
		// from the controller's CGRAM and the rest from the shared font. The controllers differ
		// in how a cell is addressed, so the caller supplies the two lookups.
		template<typename CharacterFn, typename CgFn>
		void renderCharacterGrid(Screen& _screen, const unsigned _columns, const unsigned _lines,
		                         const bool _displayOn, CharacterFn&& _character, CgFn&& _cgCharacter)
		{
			_screen.type = HardwareDevice::DisplaySnapshot::Type::Graphic;
			_screen.width = static_cast<uint16_t>(_columns * 6);
			_screen.height = static_cast<uint16_t>(_lines * 9);
			_screen.displayOn = _displayOn;
			_screen.mono.assign(static_cast<size_t>(_screen.width) * _screen.height, 0);
			for(unsigned line = 0; line < _lines; ++line)
				for(unsigned column = 0; column < _columns; ++column)
				{
					const auto character = _character(line, column);
					const auto custom = _cgCharacter(character & 7);
					const auto* glyph = character < 16 ? custom.data() : hwLib::getCharacterData(character);
					for(unsigned y = 0; y < 8; ++y)
						for(unsigned x = 0; x < 5; ++x)
							_screen.mono[(line * 9 + y) * _screen.width + column * 6 + x] = (glyph[y] >> (4 - x)) & 1;
				}
		}

		// The CM-32P's HD44780, 16 columns over two lines.
		void renderCm32pDisplay(Screen& _screen, const hwLib::Hd44780& _lcd)
		{
			renderCharacterGrid(_screen, 16, 2, _lcd.isDisplayOn(),
				[&](const unsigned _line, const unsigned _column) { return _lcd.getVisibleCharacter(_line, _column); },
				[&](const unsigned _index) { return _lcd.getCgCharacter(_index); });
		}

		// The LA board's SED1200, one strip of 20: the MT-32's front-panel display, the CM-32L's
		// service screen.
		void renderLaDisplay(Screen& _screen, const hwLib::Sed1200& _lcd)
		{
			renderCharacterGrid(_screen, 20, 1, _lcd.isDisplayOn(),
				[&](unsigned, const unsigned _column) { return _lcd.getVisibleCharacter(_column); },
				[&](const unsigned _index) { return _lcd.getCgCharacter(_index); });
			_screen.text.assign(1, std::string());
			for(unsigned column = 0; column < 20; ++column)
				_screen.text[0] += static_cast<char>(_lcd.getVisibleCharacter(column));
		}

		// The visible window of an HD44780 as text, line by line.
		std::vector<std::string> lcdText(const hwLib::Hd44780& _lcd)
		{
			std::vector<std::string> lines(_lcd.getVisibleLines());
			for(unsigned line = 0; line < _lcd.getVisibleLines(); ++line)
				for(unsigned column = 0; column < _lcd.getVisibleColumns(); ++column)
					lines[line] += static_cast<char>(_lcd.getVisibleCharacter(line, column));
			return lines;
		}

		// The MT-32's VOLUME/VALUE knob moves a 32nd of its travel per detent.
		constexpr int32_t g_knobStepPerDetent = (LaBoard::KnobMaximum + 1) / 32;
	}

	HardwareDevice::HardwareDevice(const synthLib::DeviceCreateParams& _params, const BootOptions& _boot,
	                               const std::vector<uint8_t>& _pcmCard, const std::vector<uint8_t>& _styleCard)
		: synthLib::Device(_params)
	{
		if(!isDeviceModelValue(_params.customData))
			return;
		m_model = static_cast<DeviceModel>(_params.customData);
		m_dacBits = getDacBits(m_model);
		m_boardGain = getBoardOutputGain(m_model);
		const bool factoryReset = _boot.factoryReset && !_boot.initialPanelButtons;

		switch(m_model)
		{
		case DeviceModel::Sc88Pro:
		case DeviceModel::VeGsPro:
		case DeviceModel::Sk88Pro:
		case DeviceModel::Sc880:
		{
			// The VE-GS Pro is the SC-88Pro board without its panel sub-MCU; the
			// board finds that out from the control ROM's vector table.
			auto roms = RomLoader::findSc88ProRomSet(RomLoader::toRomDevice(m_model));
			if(!roms.isValid()) break;
			std::vector<uint8_t> waves;
			waves.reserve(Sc88ProRomSet::WaveSize);
			for(const auto* chip : {&roms.waveA, &roms.waveB, &roms.waveC})
				waves.insert(waves.end(), chip->begin(), chip->end());
			const auto variant = m_model == DeviceModel::Sk88Pro ? Sc88Pro::Variant::Sk88Pro
				: m_model == DeviceModel::Sc880                  ? Sc88Pro::Variant::Sc880
				                                                 : Sc88Pro::Variant::Sc88Pro;
			m_sc88Pro = std::make_unique<Sc88Pro>(std::move(roms.firmware), waves, factoryReset, variant);
			break;
		}
		case DeviceModel::Cm32p:
			m_cm32p = std::make_unique<Cm32p>(RomLoader::findCm32pRomSet(), _pcmCard);
			break;
		case DeviceModel::Cm32l:
		case DeviceModel::Cm32ln:
		case DeviceModel::Mt32Old:
		case DeviceModel::Mt32New:
			m_la = std::make_unique<LaBoard>(RomLoader::findLaRomSet(toLaModel(m_model)));
			break;
		case DeviceModel::Cm64:
			m_cm64 = std::make_unique<Cm64>(RomLoader::findLaRomSet(LaModel::Cm32l), RomLoader::findCm32pRomSet(),
			                                _pcmCard);
			break;
		case DeviceModel::Mv30:
		{
			// Boots from its system disk at construction, see Mv30::bootOffline().
			const auto roms = RomLoader::findMv30RomSet();
			if(!roms.isValid()) break;
			m_mv30 = std::make_unique<Mv30>(roms, _pcmCard);
			break;
		}
		case DeviceModel::ProE:
		{
			const auto roms = RomLoader::findProERomSet();
			const auto sound = RomLoader::findLaRomSet(LaModel::Cm32l);
			if(!roms.isValid() || !sound.isValid()) break;
			m_proe = std::make_unique<ProE>(roms, sound, _styleCard);
			break;
		}
		case DeviceModel::Sc8820:
		{
			const auto inventory = RomLoader::scan();
			std::vector<uint8_t> cpu, program, wave0, wave1;
			if(!inventory.read(cpu, RomDevice::Sc8820, RomSlot::Internal) ||
				!inventory.read(program, RomDevice::Sc8820, RomSlot::Program) ||
				!inventory.read(wave0, RomDevice::Sc8820, RomSlot::Wave, 0) ||
				!inventory.read(wave1, RomDevice::Sc8820, RomSlot::Wave, 1)) break;
			m_sc8820 = std::make_unique<Sc8820>(cpu, program, std::move(wave0), std::move(wave1));
			break;
		}
		case DeviceModel::Sc8850:
		{
			auto roms = RomLoader::findSc8850RomSet();
			auto waves = RomLoader::findSc8850WaveRomSet();
			if(!roms.isValid() || !waves.isValid()) break;
			m_sc8850 = std::make_unique<Sc8850>(std::move(roms.cpu), std::move(roms.program),
				std::move(roms.data), waves.romA, waves.romB, factoryReset);
			break;
		}
		case DeviceModel::Sc88:
		case DeviceModel::Sc88VL:
		case DeviceModel::Xpgs:
		{
			const auto model = m_model == DeviceModel::Sc88VL ? Model::Sc88VL : m_model == DeviceModel::Xpgs ? Model::Xpgs : Model::Sc88;
			auto rom = RomLoader::findROM(model);
			if(!rom.isValid() || rom.model() != model) break;
			auto waveData = m_model == DeviceModel::Xpgs
				? RomLoader::findXpgsWaveRom() : RomLoader::findWaveRom().takeData();
			if(waveData.empty()) break;
			m_sc88 = std::make_unique<Sc88>(rom.takeData(), std::move(waveData), model, factoryReset);
			break;
		}
		case DeviceModel::Sc55Mk2:
		case DeviceModel::Sc55Mk1:
		case DeviceModel::Sc55St:
		case DeviceModel::Cm300:
		case DeviceModel::Scc1a:
		case DeviceModel::Scb55:
		case DeviceModel::Rlp3237:
		case DeviceModel::Sc155:
		case DeviceModel::Sc155Mk2:
		{
			auto roms = RomLoader::findSc55RomSet(m_model);
			if(!roms.isValid()) break;
			m_sc55 = std::make_unique<Sc55Board>(std::move(roms), factoryReset);
			m_sc55->setSwitchPosition(Sc55Board::SwitchMidi);
			break;
		}
		case DeviceModel::Nu10b:
		{
			const auto inventory = RomLoader::scan();
			std::vector<uint8_t> cpu, program;
			std::array<std::vector<uint8_t>, WaveRom::ChipCount> chips;
			if(!inventory.read(cpu, RomDevice::Nu10b, RomSlot::Internal) ||
				!inventory.read(program, RomDevice::Nu10b, RomSlot::Program)) break;
			bool waves = true;
			for(uint8_t chip = 0; chip < chips.size(); ++chip)
				waves = waves && inventory.read(chips[chip], RomDevice::Nu10b, RomSlot::Wave, chip);
			if(!waves) break;
			// Four 2 MiB chips wired like the SC-88's, so the same de-scramble applies.
			m_nu10b = std::make_unique<Nu10b>(cpu, program, WaveRom(chips).takeData(), factoryReset);
			break;
		}
		case DeviceModel::Nu20b:
		{
			const auto inventory = RomLoader::scan();
			std::vector<uint8_t> cpu, program;
			std::array<std::vector<uint8_t>, WaveRom::ChipCount> chips;
			if(!inventory.read(cpu, RomDevice::Nu20b, RomSlot::Internal) ||
				!inventory.read(program, RomDevice::Nu20b, RomSlot::Program)) break;
			bool waves = true;
			for(uint8_t chip = 0; chip < chips.size(); ++chip)
				waves = waves && inventory.read(chips[chip], RomDevice::Nu20b, RomSlot::Wave, chip);
			if(!waves) break;
			// The JV-1080's four wave ROMs.
			m_nu20b = std::make_unique<Nu20b>(cpu, program, WaveRom(chips).takeData(), factoryReset);
			break;
		}
		case DeviceModel::Miig5:
		{
			const auto inventory = RomLoader::scan();
			std::vector<uint8_t> cpu, program, wave;
			if(!inventory.read(cpu, RomDevice::Miig5, RomSlot::Internal) ||
				!inventory.read(program, RomDevice::Miig5, RomSlot::Program) ||
				!inventory.read(wave, RomDevice::Miig5, RomSlot::Wave)) break;
			m_miig5 = std::make_unique<Miig5>(cpu, program, std::move(wave), factoryReset);
			break;
		}
		}

		if(!isValid())
			return;

		if(m_sc55)
		{
			// Pace host bursts before the board's finite serial arrival buffer.
			// Retain events here so transport jumps can cancel obsolete traffic.
			m_sc55MidiIn = std::make_unique<synthLib::MidiRateLimiter>(
				[this](const uint8_t _byte) { m_sc55->sendMidiByte(_byte); });
			m_sc55MidiIn->setSamplerate(static_cast<float>(m_sc55->sampleRate()));
			m_sc55MidiIn->setDefaultRateLimit();
			m_sc55MidiIn->setPreserveEventOrder(true);
			m_sc55MidiIn->setResetPause(0.05f);
		}

		if(_boot.initialPanelButtons)
		{
			// Only the PRO-E has switches past the first 32.
			const auto buttons = static_cast<uint32_t>(_boot.initialPanelButtons);
			if(m_sc88Pro) m_sc88Pro->setButtons(buttons);
			else if(m_sc88) m_sc88->setButtons(buttons);
			else if(m_sc8850) setSc8850Buttons(buttons);
			else if(m_sc55) m_sc55->setButtons(buttons);
			else if(m_la) m_la->setButtons(buttons);
			else if(m_cm64) m_cm64->setButtons(buttons);
			else if(m_proe) m_proe->setButtons(_boot.initialPanelButtons);
		}

		if(_boot.fastBoot && !_boot.initialPanelButtons)
		{
			// What the board sends out meanwhile is dropped; its display is published so the panel
			// starts on the screen the board is now showing.
			for(auto samples = static_cast<uint64_t>(g_fastBootSeconds * dacSamplerate()); samples > 0; --samples)
				renderBoardFrame();
			std::vector<synthLib::SMidiEvent> discarded;
			readMidiOutFromBoard(discarded);
			publishDisplaySnapshot();
		}
	}

	HardwareDevice::~HardwareDevice() = default;

	bool HardwareDevice::isPcmCardImage(const std::vector<uint8_t>& _image)
	{
		return !Cm32p::decodeCard(_image).empty();
	}

	size_t HardwareDevice::styleCardCount(const std::vector<uint8_t>& _image)
	{
		return ProE::cardCount(_image);
	}

	float HardwareDevice::getSamplerate() const
	{
		return dacSamplerate() * static_cast<float>(m_analogOutput.oversampling());
	}

	void HardwareDevice::getSupportedSamplerates(std::vector<float>& _dst) const
	{
		_dst.push_back(dacSamplerate() * static_cast<float>(getAnalogOversampling(m_selectedAnalogModel)));
	}

	bool HardwareDevice::setSamplerate(const float _samplerate)
	{
		if(!isSamplerateSupported(_samplerate))
			return false;
		if(m_analogOutput.model() != m_selectedAnalogModel)
			activateAnalogModel(m_selectedAnalogModel);
		return true;
	}

	void HardwareDevice::setAnalogOutputMode(const AnalogOutputMode _mode)
	{
		m_selectedAnalogModel = resolveAnalogModel(_mode, m_model);
		if(m_selectedAnalogModel != m_analogOutput.model() &&
		   getAnalogOversampling(m_selectedAnalogModel) == m_analogOutput.oversampling())
			activateAnalogModel(m_selectedAnalogModel);
	}

	void HardwareDevice::activateAnalogModel(const AnalogModel _model)
	{
		m_analogOutput.setModel(_model, dacSamplerate());
		m_holdPhase = 0;
	}

	float HardwareDevice::dacSamplerate() const
	{
		if(m_sc8850) return static_cast<float>(Sc8850::SampleRate);
		if(m_sc8820) return static_cast<float>(Sc8820::SampleRate);
		if(m_cm32p) return static_cast<float>(Cm32p::SampleRate);
		if(m_la) return static_cast<float>(LaBoard::SampleRate);
		if(m_cm64) return static_cast<float>(Cm64::SampleRate);
		if(m_sc55) return static_cast<float>(m_sc55->sampleRate());
		if(m_nu10b) return static_cast<float>(Nu10b::SampleRate);
		if(m_nu20b) return static_cast<float>(Nu20b::SampleRate);
		if(m_miig5) return static_cast<float>(Miig5::SampleRate);
		if(m_mv30) return static_cast<float>(Mv30::SampleRate);
		if(m_proe) return static_cast<float>(ProE::SampleRate);
		return static_cast<float>(g_sampleRate);
	}

	uint64_t HardwareDevice::getDspClockHz() const
	{
		if(m_sc8850) return Sc8850::CpuClockHz;
		if(m_sc8820) return Sc8820::CpuClockHz;
		if(m_cm32p) return Cm32p::CpuStateRate * 3;
		if(m_la) return LaBoard::CpuClock;
		if(m_cm64) return LaBoard::CpuClock;
		if(m_sc55) return m_sc55->cpuClockHz();
		if(m_nu10b) return Nu10b::CpuClockHz;
		if(m_nu20b) return Nu20b::CpuClockHz;
		if(m_miig5) return Miig5::CpuClockHz;
		if(m_mv30) return Mv30::CpuClock;
		if(m_proe) return ProE::CpuClock;
		return g_cpuClockHz;
	}

	bool HardwareDevice::isValid() const
	{
		return (m_sc88 && m_sc88->isValid()) || (m_sc88Pro && m_sc88Pro->isValid()) ||
		       (m_sc8850 && m_sc8850->isValid()) || (m_sc8820 && m_sc8820->isValid()) || (m_cm32p && m_cm32p->isValid()) ||
		       (m_la && m_la->isValid()) || (m_cm64 && m_cm64->isValid()) ||
		       (m_sc55 && m_sc55->isValid()) || (m_nu10b && m_nu10b->isValid()) || (m_nu20b && m_nu20b->isValid()) ||
		       (m_miig5 && m_miig5->isValid()) ||
		       (m_mv30 && m_mv30->isValid()) || (m_proe && m_proe->isValid());
	}

	void HardwareDevice::setPanelButtons(const uint64_t _buttons)
	{
		std::lock_guard lock(m_panelMutex);
		if(!m_pendingPanelCommands.empty() &&
		   m_pendingPanelCommands.back().type == PanelCommandType::Buttons &&
		   m_pendingPanelCommands.back().wide == _buttons)
			return;
		m_pendingPanelCommands.push_back({PanelCommandType::Buttons, 0, _buttons});
	}

	void HardwareDevice::setMv30Panel(const uint64_t _buttons, const bool _footswitch)
	{
		std::lock_guard lock(m_panelMutex);
		const PanelCommand command{PanelCommandType::Mv30Panel, _footswitch ? 1 : 0, _buttons};
		if(!m_pendingPanelCommands.empty() && m_pendingPanelCommands.back().type == command.type &&
		   m_pendingPanelCommands.back().value == command.value && m_pendingPanelCommands.back().wide == command.wide)
			return;
		m_pendingPanelCommands.push_back(command);
	}

	void HardwareDevice::turnPanelEncoder(const int32_t _detents)
	{
		if(_detents == 0)
			return;
		std::lock_guard lock(m_panelMutex);
		m_pendingPanelCommands.push_back({PanelCommandType::Encoder, _detents});
	}

	HardwareDevice::DisplaySnapshot HardwareDevice::displaySnapshot() const
	{
		std::lock_guard lock(m_displayMutex);
		return m_display;
	}

	Mv30Parts HardwareDevice::mv30Parts(uint64_t& _revision) const
	{
		std::lock_guard lock(m_displayMutex);
		_revision = m_mv30PartsRevision;
		return m_mv30Parts;
	}

	int HardwareDevice::selectedPart() const
	{
		if(m_pendingPart >= 0)
			return m_pendingPart;
		return m_sc8850 ? m_sc8850->selectedFrontPanelPart() : -1;
	}

	bool HardwareDevice::selectPart(const int _linear)
	{
		if(!m_sc8850 || _linear < 0 || _linear > 63)
			return false;

		const auto current = m_sc8850->selectedFrontPanelPart();
		const auto currentBank = current >= 0 ? current / 16 : -1;
		const auto newBank = _linear / 16;
		m_pendingPart = _linear;
		if(currentBank == newBank)
		{
			cancelPartBankSwitch();
			m_pendingPart = -1;
			return m_sc8850->setSelectedFrontPanelPart(static_cast<uint8_t>(_linear));
		}

		if(m_partBankSwitchPhase != PartBankSwitchPhase::Idle && m_partBankSwitchBank == newBank)
			return true;
		startPartBankSwitch(newBank);
		return true;
	}

	bool HardwareDevice::pulseFButton(const int _f)
	{
		if(_f < 1 || _f > 4)
			return false;
		return pulsePanelButton(static_cast<int>(Sc8850Button::F1) + _f - 1);
	}

	bool HardwareDevice::pulsePanelButton(const int _button)
	{
		if(!m_sc8850 || _button < 0 || _button >= static_cast<int>(Sc8850Button::Count))
			return false;
		startPanelButtonPulse(_button);
		return true;
	}

	uint32_t HardwareDevice::partBankSwitchButtonMask() const
	{
		if(m_partBankSwitchPhase != PartBankSwitchPhase::Hold || m_partBankSwitchBank < 0 || m_partBankSwitchBank > 3)
			return 0;
		return sc8850ButtonBit(static_cast<Sc8850Button>(static_cast<uint8_t>(Sc8850Button::F1) + m_partBankSwitchBank));
	}

	uint32_t HardwareDevice::panelButtonPulseMask() const
	{
		if(m_panelButtonPulsePhase != PanelButtonPulsePhase::Hold ||
		   m_panelButtonPulse < 0 || m_panelButtonPulse >= static_cast<int>(Sc8850Button::Count))
			return 0;
		return sc8850ButtonBit(static_cast<Sc8850Button>(m_panelButtonPulse));
	}

	uint32_t HardwareDevice::remotePanelButtonMask() const
	{
		return partBankSwitchButtonMask() | panelButtonPulseMask();
	}

	void HardwareDevice::applySc8850Buttons()
	{
		if(!m_sc8850)
			return;
		m_sc8850->setButtons(m_hostPanelButtons | remotePanelButtonMask());
	}

	void HardwareDevice::setSc8850Buttons(uint32_t _buttons)
	{
		if(!m_sc8850)
			return;
		m_hostPanelButtons = _buttons;
		applySc8850Buttons();
	}

	void HardwareDevice::startPartBankSwitch(const int _bank)
	{
		cancelPartBankSwitch();
		m_partBankSwitchBank = _bank;
		m_partBankSwitchPhase = PartBankSwitchPhase::Hold;
		m_partBankSwitchUntil = m_renderedSamples + g_minimumPanelEdgeSamples;
		applySc8850Buttons();
	}

	void HardwareDevice::cancelPartBankSwitch()
	{
		const auto wasHold = m_partBankSwitchPhase == PartBankSwitchPhase::Hold;
		m_partBankSwitchPhase = PartBankSwitchPhase::Idle;
		m_partBankSwitchBank = -1;
		m_partBankSwitchUntil = 0;
		if(wasHold)
			applySc8850Buttons();
	}

	void HardwareDevice::servicePartBankSwitch()
	{
		if(!m_sc8850 || m_pendingPart < 0 || m_partBankSwitchPhase == PartBankSwitchPhase::Idle)
			return;

		const auto firmwarePart = m_sc8850->selectedFrontPanelPart();
		const auto firmwareBank = firmwarePart >= 0 ? firmwarePart / 16 : -1;
		switch(m_partBankSwitchPhase)
		{
		case PartBankSwitchPhase::Hold:
			if(m_renderedSamples < m_partBankSwitchUntil)
				return;
			if(firmwareBank == m_partBankSwitchBank || m_renderedSamples >= m_partBankSwitchUntil + 512)
			{
				m_partBankSwitchPhase = PartBankSwitchPhase::Release;
				m_partBankSwitchUntil = m_renderedSamples + g_minimumPanelEdgeSamples;
				applySc8850Buttons();
			}
			return;
		case PartBankSwitchPhase::Release:
			if(m_renderedSamples < m_partBankSwitchUntil)
				return;
			m_partBankSwitchPhase = PartBankSwitchPhase::Write;
			[[fallthrough]];
		case PartBankSwitchPhase::Write:
			m_sc8850->setSelectedFrontPanelPart(static_cast<uint8_t>(m_pendingPart));
			m_pendingPart = -1;
			m_partBankSwitchPhase = PartBankSwitchPhase::Idle;
			m_partBankSwitchBank = -1;
			m_partBankSwitchUntil = 0;
			return;
		case PartBankSwitchPhase::Idle:
			return;
		}
	}

	void HardwareDevice::startPanelButtonPulse(const int _button)
	{
		cancelPanelButtonPulse();
		m_panelButtonPulse = _button;
		m_panelButtonPulsePhase = PanelButtonPulsePhase::Hold;
		// Hold long enough for firmware to see the press, matching the bank-switch timeout.
		m_panelButtonPulseUntil = m_renderedSamples + g_minimumPanelEdgeSamples + 512;
		applySc8850Buttons();
	}

	void HardwareDevice::cancelPanelButtonPulse()
	{
		const auto wasHold = m_panelButtonPulsePhase == PanelButtonPulsePhase::Hold;
		m_panelButtonPulsePhase = PanelButtonPulsePhase::Idle;
		m_panelButtonPulse = -1;
		m_panelButtonPulseUntil = 0;
		if(wasHold)
			applySc8850Buttons();
	}

	void HardwareDevice::servicePanelButtonPulse()
	{
		if(!m_sc8850 || m_panelButtonPulsePhase == PanelButtonPulsePhase::Idle)
			return;

		switch(m_panelButtonPulsePhase)
		{
		case PanelButtonPulsePhase::Hold:
			if(m_renderedSamples < m_panelButtonPulseUntil)
				return;
			m_panelButtonPulsePhase = PanelButtonPulsePhase::Release;
			m_panelButtonPulseUntil = m_renderedSamples + g_minimumPanelEdgeSamples;
			applySc8850Buttons();
			return;
		case PanelButtonPulsePhase::Release:
			if(m_renderedSamples < m_panelButtonPulseUntil)
				return;
			m_panelButtonPulsePhase = PanelButtonPulsePhase::Idle;
			m_panelButtonPulse = -1;
			m_panelButtonPulseUntil = 0;
			return;
		case PanelButtonPulsePhase::Idle:
			return;
		}
	}

	void HardwareDevice::replySelectedPart(std::vector<synthLib::SMidiEvent>& _midiOut, const uint8_t _command,
	                                       const synthLib::SMidiEvent& _request)
	{
		const auto linear = selectedPart();
		if(linear < 0)
			return;
		auto& event = _midiOut.emplace_back(synthLib::MidiEventSource::Device);
		event.sysex = sc8850Part::begin(static_cast<sc8850Part::Command>(_command));
		event.sysex.push_back(static_cast<uint8_t>(linear));
		event.sysex.push_back(static_cast<uint8_t>(linear / 16));
		event.sysex.push_back(static_cast<uint8_t>(linear % 16 + 1));
		sc8850Part::finish(event.sysex);
		event.port = _request.port;
		event.offset = _request.offset;
		event.replyTo = _request.source;
	}

	bool HardwareDevice::handlePartControlSysex(const synthLib::SMidiEvent& _event,
	                                            std::vector<synthLib::SMidiEvent>& _midiOut)
	{
		if(_event.sysex.empty() || !synthLib::fp::isFrontPanel(_event.sysex))
			return false;

		// Emulator-only frames never go to firmware, whether this board understands them or not.
		if(!m_sc8850 || !sc8850Part::isOurs(_event.sysex) ||
		   _event.sysex.size() < synthLib::fp::g_headerSize + 2)
			return true;

		const auto* payload = _event.sysex.data() + synthLib::fp::g_typeIndex + 1;
		const auto payloadSize = _event.sysex.size() - synthLib::fp::g_typeIndex - 2;
		if(payloadSize < 1)
			return true;

		const auto command = static_cast<sc8850Part::Command>(payload[0]);
		const auto linearNow = selectedPart();

		auto queueRq1 = [this, &_event](const int _linear)
		{
			if(_linear < 0)
				return;
			const auto part = static_cast<uint8_t>(_linear % 16);
			const auto port = static_cast<uint8_t>(_linear / 16);
			auto send = [&](const uint32_t _address, const uint32_t _size)
			{
				synthLib::SMidiEvent request(synthLib::MidiEventSource::Internal);
				const auto message = gs::rq1(_address, _size);
				request.sysex.assign(message.begin(), message.end());
				request.port = port;
				request.offset = _event.offset;
				m_midiIn.push_back(std::move(request));
			};
			send(gs::partAddress(part, gs::PartParam::ToneNumber), 2);
			send(gs::partAddress(part, gs::PartParam::Level), 1);
			send(gs::partAddress(part, gs::PartParam::Pan), 1);
			send(gs::partAddress(part, gs::PartParam::RxChannel), 1);
			send(gs::partAddress(part, gs::PartParam::UseForRhythm), 1);
		};

		switch(command)
		{
		case sc8850Part::Command::ProbeSelected:
			// Replies reuse command 01 and add linear/group/part. A same-port MIDI loop
			// feeds those replies back in; only the bare request may answer.
			if(payloadSize == 1)
				replySelectedPart(_midiOut, payload[0], _event);
			break;
		case sc8850Part::Command::SetSelected:
			{
				int linear = -1;
				if(payloadSize == 2)
					linear = payload[1];
				else if(payloadSize == 3 && payload[1] < 4 && payload[2] >= 1 && payload[2] <= 16)
					linear = payload[1] * 16 + payload[2] - 1;
				if(linear >= 0 && linear < 64)
					selectPart(linear);
				if(payloadSize == 2 || payloadSize == 3)
					replySelectedPart(_midiOut, static_cast<uint8_t>(sc8850Part::Command::ProbeSelected), _event);
			}
			break;
		case sc8850Part::Command::Previous:
			if(payloadSize == 1)
			{
				if(linearNow >= 0)
					selectPart((linearNow + 63) % 64);
				replySelectedPart(_midiOut, static_cast<uint8_t>(sc8850Part::Command::ProbeSelected), _event);
			}
			break;
		case sc8850Part::Command::Next:
			if(payloadSize == 1)
			{
				if(linearNow >= 0)
					selectPart((linearNow + 1) % 64);
				replySelectedPart(_midiOut, static_cast<uint8_t>(sc8850Part::Command::ProbeSelected), _event);
			}
			break;
		case sc8850Part::Command::ProbePartState:
			{
				if(payloadSize != 1 && payloadSize != 2)
					break;
				int linear = linearNow;
				if(payloadSize == 2)
					linear = payload[1] < 64 ? payload[1] : -1;
				if(linear >= 0)
				{
					auto& event = _midiOut.emplace_back(synthLib::MidiEventSource::Device);
					event.sysex = sc8850Part::begin(sc8850Part::Command::ProbePartState);
					event.sysex.push_back(static_cast<uint8_t>(linear));
					event.sysex.push_back(static_cast<uint8_t>(linear / 16));
					event.sysex.push_back(static_cast<uint8_t>(linear % 16 + 1));
					sc8850Part::finish(event.sysex);
					event.port = _event.port;
					event.offset = _event.offset;
					event.replyTo = _event.source;
					queueRq1(linear);
				}
			}
			break;
		case sc8850Part::Command::PeekWorkRam:
			if(payloadSize == 10)
			{
				const auto address = static_cast<uint32_t>(synthLib::fp::readNibbles(payload + 1, 8));
				const auto count = payload[9];
				if(count >= 1 && count <= 16)
				{
					auto& event = _midiOut.emplace_back(synthLib::MidiEventSource::Device);
					event.sysex = sc8850Part::begin(sc8850Part::Command::PeekWorkRam);
					event.sysex.push_back(count);
					for(uint8_t i = 0; i < count; ++i)
					{
						const auto value = m_sc8850->workRamRead8(address + i);
						event.sysex.push_back(static_cast<uint8_t>((value >> 4) & 0x0f));
						event.sysex.push_back(static_cast<uint8_t>(value & 0x0f));
					}
					sc8850Part::finish(event.sysex);
					event.port = _event.port;
					event.offset = _event.offset;
					event.replyTo = _event.source;
				}
			}
			break;
		case sc8850Part::Command::PokeWorkRam:
			if(payloadSize == 11)
			{
				const auto address = static_cast<uint32_t>(synthLib::fp::readNibbles(payload + 1, 8));
				const auto value = static_cast<uint8_t>(synthLib::fp::readNibbles(payload + 9, 2));
				m_sc8850->workRamWrite8(address, value);
			}
			break;
		case sc8850Part::Command::PulseFButton:
			if(payloadSize == 2)
				pulseFButton(payload[1]);
			break;
		case sc8850Part::Command::PulsePanelButton:
			if(payloadSize == 2)
				pulsePanelButton(payload[1]);
			break;
		case sc8850Part::Command::TurnEncoder:
			if(payloadSize == 2)
				turnPanelEncoder(static_cast<int>(payload[1]) - 64);
			break;
		default:
			break;
		}
		return true;
	}

	void HardwareDevice::rememberOutgoingGsDt1(const synthLib::SMidiEvent& _event)
	{
		if(!m_sc8850 || _event.sysex.empty())
			return;
		gs::Dt1 dt1;
		if(!gs::parseDt1(_event.sysex.data(), _event.sysex.size(), dt1))
			return;
		m_recentGsDt1.push_back(_event.sysex);
		while(m_recentGsDt1.size() > 32)
			m_recentGsDt1.pop_front();
	}

	bool HardwareDevice::isLoopedGsDt1(const synthLib::SMidiEvent& _event) const
	{
		if(!m_sc8850 || _event.sysex.empty() || m_recentGsDt1.empty())
			return false;
		gs::Dt1 dt1;
		if(!gs::parseDt1(_event.sysex.data(), _event.sysex.size(), dt1))
			return false;
		for(const auto& recent : m_recentGsDt1)
		{
			if(recent == _event.sysex)
				return true;
		}
		return false;
	}

	bool HardwareDevice::sendMidi(const synthLib::SMidiEvent& _event,
	                              std::vector<synthLib::SMidiEvent>& _midiOut)
	{
		if(handlePartControlSysex(_event, _midiOut))
			return true;
		// Shared MIDI ports feed GS dumps back into the board. A DT1 that matches one
		// just sent would rewrite the tone that dump described and undo a later change.
		if(isLoopedGsDt1(_event))
			return true;
		m_midiIn.push_back(_event);
		return true;
	}

	void HardwareDevice::sendMidiToBoard(const synthLib::SMidiEvent& _event)
	{
		if(m_sc88Pro)
			m_sc88Pro->addMidiEvent(_event, _event.port);
		else if(m_sc8850)
		{
			if(!_event.sysex.empty())
				m_sc8850->usbMidiIn(_event.port, _event.sysex.data(), _event.sysex.size());
			else
			{
				const uint8_t bytes[3] = {_event.a, _event.b, _event.c};
				m_sc8850->usbMidiIn(_event.port, bytes,
					static_cast<size_t>(synthLib::MidiBufferParser::lengthFromStatusByte(_event.a)));
			}
		}
		else if(m_sc8820)
			m_sc8820->addMidiEvent(_event, _event.port);
		else if(m_cm32p)
			m_cm32p->addMidiEvent(_event);
		else if(m_la)
			m_la->addMidiEvent(_event);
		else if(m_cm64)
			m_cm64->addMidiEvent(_event);
		else if(m_sc88)
			m_sc88->addMidiEvent(_event, _event.port);
		else if(m_sc55MidiIn)
			m_sc55MidiIn->write(synthLib::SMidiEvent(_event));
		else if(m_nu10b)
			m_nu10b->addMidiEvent(_event);
		else if(m_nu20b)
			m_nu20b->addMidiEvent(_event);
		else if(m_miig5)
			m_miig5->addMidiEvent(_event);
		else if(m_mv30)
			m_mv30->addMidiEvent(_event);
		else if(m_proe)
			m_proe->addMidiEvent(_event);
		else
			return;
	}

	void HardwareDevice::readMidiOut(std::vector<synthLib::SMidiEvent>& _midiOut)
	{
		if(_midiOut.empty())
			std::swap(_midiOut, m_midiOut);
		else
		{
			_midiOut.insert(_midiOut.end(), m_midiOut.begin(), m_midiOut.end());
			m_midiOut.clear();
		}
	}

	void HardwareDevice::readMidiOutFromBoard(std::vector<synthLib::SMidiEvent>& _midiOut)
	{
		if(m_sc88Pro)
		{
			m_sc88Pro->readMidiOut(_midiOut);
			for(size_t port = 0; port < m_sc88ProMidiOut.size(); ++port)
			{
				const auto& bytes = m_sc88Pro->serialOut(static_cast<uint8_t>(port));
				auto& offset = m_sc88ProMidiOutOffsets[port];
				if(offset > bytes.size())
				{
					// The firmware cleared its UART capture during a board reset.
					offset = 0;
					m_sc88ProMidiOut[port] = synthLib::MidiBufferParser{synthLib::MidiEventSource::Device};
				}
				for(auto i = offset; i < bytes.size(); ++i)
					m_sc88ProMidiOut[port].write(bytes[i]);
				offset = bytes.size();

				std::vector<synthLib::SMidiEvent> events;
				m_sc88ProMidiOut[port].getEvents(events);
				for(auto& event : events)
				{
					event.port = static_cast<uint8_t>(port);
					_midiOut.emplace_back(std::move(event));
				}
			}
		}
		else if(m_sc8850)
			m_sc8850->readMidiOut(_midiOut);
		else if(m_sc8820)
			m_sc8820->readMidiOut(_midiOut);
		else if(m_cm32p)
			m_cm32p->readMidiOut(_midiOut);
		else if(m_la)
			m_la->readMidiOut(_midiOut);
		else if(m_cm64)
			m_cm64->readMidiOut(_midiOut);
		else if(m_sc55)
		{
			m_sc55MidiOutBytes.clear();
			m_sc55->readMidiOut(m_sc55MidiOutBytes);
			m_sc55MidiOut.write(m_sc55MidiOutBytes);
			m_sc55MidiOut.getEvents(_midiOut);
		}
		else if(m_sc88)
		{
			m_sc88MidiOut.clear();
			m_sc88->readMidiOut(m_sc88MidiOut);
			for(auto& event : m_sc88MidiOut)
			{
				_midiOut.emplace_back(std::move(event));
			}
		}
		else if(m_nu10b)
			m_nu10b->readMidiOut(_midiOut);
		else if(m_nu20b)
			m_nu20b->readMidiOut(_midiOut);
		else if(m_miig5)
			m_miig5->readMidiOut(_midiOut);
		else if(m_mv30)
			m_mv30->readMidiOut(_midiOut);
		else if(m_proe)
			m_proe->readMidiOut(_midiOut);
	}

	void HardwareDevice::collectPanelCommands()
	{
		std::unique_lock lock(m_panelMutex, std::try_to_lock);
		if(!lock.owns_lock())
			return; // Leave pending input for the next audio block.
		while(!m_pendingPanelCommands.empty())
		{
			m_panelCommands.emplace_back(m_pendingPanelCommands.front());
			m_pendingPanelCommands.pop_front();
		}
	}

	void HardwareDevice::applyDuePanelCommand()
	{
		if(m_panelCommands.empty() || m_renderedSamples < m_nextPanelCommandSample)
			return;
		const auto command = m_panelCommands.front();
		m_panelCommands.pop_front();
		if(command.type == PanelCommandType::Buttons)
		{
			// Only the PRO-E has switches past the first 32.
			const auto buttons = static_cast<uint32_t>(command.wide);
			if(m_sc88Pro) m_sc88Pro->setButtons(buttons);
			else if(m_sc88) m_sc88->setButtons(buttons);
			else if(m_sc8850) setSc8850Buttons(buttons);
			else if(m_sc55) m_sc55->setButtons(buttons);
			else if(m_la) m_la->setButtons(buttons);
			else if(m_cm64) m_cm64->setButtons(buttons);
			else if(m_proe) m_proe->setButtons(command.wide);
			m_nextPanelCommandSample = m_renderedSamples + g_minimumPanelEdgeSamples;
		}
		else if(command.type == PanelCommandType::Mv30Panel)
		{
			if(m_mv30)
			{
				m_mv30->setButtons(command.wide);
				m_mv30->setFootswitch(command.value != 0);
			}
			// The panel gate array scans every millisecond: an edge has to last longer than that
			m_nextPanelCommandSample = m_renderedSamples + g_minimumPanelEdgeSamples;
		}
		else if(m_sc8850)
		{
			m_sc8850->turnEncoder(static_cast<int8_t>(std::clamp(command.value, -64, 63)));
		}
		else if(m_sc88Pro)
		{
			m_sc88Pro->turnDial(std::clamp(command.value, -64, 64));
		}
		else if(m_la && hasPanelKnob(m_model))
		{
			m_la->turnKnob(std::clamp(command.value, -64, 64) * g_knobStepPerDetent);
		}
		else if(m_mv30)
		{
			m_mv30->turnDial(command.value);
		}
		else if(m_proe)
		{
			m_proe->turnDial(std::clamp(command.value, -64, 64));
		}
	}

	void HardwareDevice::renderBoardFrame()
	{
		if(m_sc55MidiIn)
			m_sc55MidiIn->processSample();
		applyDuePanelCommand();
		m_heldFrame = {};
		if(m_sc8850) m_heldFrame = m_sc8850->renderSample();
		else if(m_sc8820) m_heldFrame = m_sc8820->renderSample();
		else if(m_cm32p) m_heldFrame = m_cm32p->renderSample();
		else if(m_la) m_heldFrame = m_la->renderSample();
		// The CM-64's halves are read through analogSample() by writeOutputSample(); what
		// renderFrames() returns as integers is the compatibility form nobody here needs.
		else if(m_cm64) m_cm64->renderFrames();
		else if(m_sc88Pro) m_heldFrame = m_sc88Pro->renderSample();
		else if(m_sc88) m_heldFrame = m_sc88->renderSample();
		else if(m_sc55) m_heldFrame = m_sc55->renderSample();
		else if(m_nu10b) m_heldFrame = m_nu10b->renderSample();
		else if(m_nu20b) m_heldFrame = m_nu20b->renderSample();
		else if(m_miig5) m_heldFrame = m_miig5->renderSample();
		else if(m_mv30) m_heldFrame = m_mv30->renderSample();
		else if(m_proe) m_heldFrame = m_proe->renderSample();
		++m_renderedSamples;
	}

	void HardwareDevice::publishDisplaySnapshot()
	{
		DisplaySnapshot next;
		auto& first = next.screens[0];
		if(m_sc88Pro && m_sc88Pro->hasGraphicLcd())
		{
			// The SC-880's 136 x 34 dot matrix; it has no character controller to hand over.
			const auto& lcd = m_sc88Pro->graphicLcd();
			first.type = DisplaySnapshot::Type::Graphic;
			first.width = static_cast<uint16_t>(Sc880Lcd::Width);
			first.height = static_cast<uint16_t>(Sc880Lcd::Height);
			first.displayOn = lcd.isDisplayOn();
			lcd.renderMono(first.mono, first.dseg);
			next.leds = m_sc88Pro->leds();
			first.hasDigitalSegment = true;
		}
		else if(deviceHasLcd(m_model) && (m_sc88Pro || m_sc88 || (m_sc55 && m_sc55->hasDisplay())))
		{
			const auto& lcd = m_sc88Pro ? m_sc88Pro->lcd() : m_sc88 ? m_sc88->lcd() : m_sc55->lcd();
			first.type = DisplaySnapshot::Type::Character;
			std::copy(lcd.getDdRam().begin(), lcd.getDdRam().end(), first.ddRam.begin());
			std::copy(lcd.getCgRam().begin(), lcd.getCgRam().end(), first.cgRam.begin());
			first.text = lcdText(lcd);
			first.powered = (!m_sc88Pro || m_sc88Pro->lcdEnabled()) && (!m_sc88 || m_sc88->lcdEnabled()) &&
			                (!m_sc55 || m_sc55->lcdEnabled());
			first.displayOn = lcd.isDisplayOn() && first.powered;
			first.width = 209;
			first.height = 76;
			next.leds = m_sc88Pro ? m_sc88Pro->leds()
			          : m_sc88   ? m_sc88->leds()
			          : m_sc55   ? m_sc55->leds() : 0;
		}
		else if(m_cm32p)
		{
			renderCm32pDisplay(first, m_cm32p->lcd());
			first.text = lcdText(m_cm32p->lcd());
			next.leds = m_cm32p->leds();
		}
		else if(m_la)
		{
			renderLaDisplay(first, m_la->lcd());
			next.leds = m_la->leds();
		}
		else if(m_cm64)
		{
			// Two boards, two service displays: the PCM half's above the LA half's, as the
			// bezel has them.
			renderCm32pDisplay(first, m_cm64->pcm().lcd());
			first.text = lcdText(m_cm64->pcm().lcd());
			renderLaDisplay(next.screens[1], m_cm64->la().lcd());
			next.leds = m_cm64->leds();
		}
		else if(m_sc8850)
		{
			first.type = DisplaySnapshot::Type::Graphic;
			first.width = static_cast<uint16_t>(m_sc8850->lcd().width());
			first.height = static_cast<uint16_t>(m_sc8850->lcd().height());
			first.displayOn = m_sc8850->lcd().isDisplayEnabled();
			next.leds = m_sc8850->leds();
			m_sc8850->lcd().renderMono(first.mono);
		}
		else if(m_mv30)
		{
			// The 240 x 64 T6963C module. Mode bits 2/3 turn text and graphics on.
			const auto& lcd = m_mv30->lcd();
			first.type = DisplaySnapshot::Type::Graphic;
			first.width = static_cast<uint16_t>(lcd.width());
			first.height = static_cast<uint16_t>(lcd.height());
			first.displayOn = (lcd.displayMode() & 0x0c) != 0;
			lcd.renderMono(first.mono);
		}
		else if(m_proe)
		{
			// The 2 x 16 HD44780, in the CM-32P's window size.
			renderCm32pDisplay(first, m_proe->lcd());
			first.text = lcdText(m_proe->lcd());
			next.leds = m_proe->leds();
		}
		if(m_mv30)
			m_mv30->readParts(m_mv30PartsScratch);
		std::unique_lock lock(m_displayMutex, std::try_to_lock);
		if(!lock.owns_lock())
			return; // The UI can keep its previous snapshot if it is busy.
		next.revision = m_display.revision + 1;
		m_display = std::move(next);
		if(m_mv30 && m_mv30PartsScratch != m_mv30Parts)
		{
			m_mv30Parts = m_mv30PartsScratch;
			++m_mv30PartsRevision;
		}
	}

	void HardwareDevice::processAudio(const synthLib::TAudioInputs&,
	                                  const synthLib::TAudioOutputs& _outputs,
	                                  const size_t _samples)
	{
		collectPanelCommands();
		std::stable_sort(m_midiIn.begin(), m_midiIn.end(), [](const auto& a, const auto& b) { return a.offset < b.offset; });
		size_t next = 0;
		for(size_t i = 0; i < _samples; ++i)
		{
			while(next < m_midiIn.size() && m_midiIn[next].offset <= i)
			{
				const auto& event = m_midiIn[next++];
				if(event.type == synthLib::MidiEventType::TransportDiscontinuity)
					handleTransportDiscontinuity(event.transportGeneration);
				else if(!synthLib::isTransportBound(event) || event.transportGeneration >= m_transportGeneration)
				{
					sendMidiToBoard(event);
					trackMidiActivity(event);
				}
			}
			servicePartBankSwitch();
			servicePanelButtonPulse();
			// With an analogue model each DAC frame is held for several output samples.
			if(m_holdPhase == 0)
			{
				if(isValid()) renderBoardFrame();
				else m_heldFrame = {};
				const auto firstOutput = m_midiOut.size();
				readMidiOutFromBoard(m_midiOut);
				for(auto j = firstOutput; j < m_midiOut.size(); ++j)
				{
					m_midiOut[j].offset = static_cast<uint32_t>(i);
					rememberOutgoingGsDt1(m_midiOut[j]);
				}
			}
			writeOutputSample(_outputs, i);
		}
		m_midiIn.erase(m_midiIn.begin(), m_midiIn.begin() + static_cast<ptrdiff_t>(next));
		for(auto& event : m_midiIn) event.offset -= static_cast<uint32_t>(_samples);
		if(_samples && isValid()) publishDisplaySnapshot();
	}

	void HardwareDevice::writeOutputSample(const synthLib::TAudioOutputs& _outputs, const size_t _index)
	{
		const auto word = [this](const int32_t _v)
		{
			return static_cast<float>(synthLib::quantiseDacWord(_v, m_dacBits)) * g_dacScale;
		};
		// The board's amplifiers are linear and sit after the filters, so scaling here rather
		// than at the end of the chain comes to the same thing - and keeps the level right when
		// there is no chain at all.
		auto left = word(m_heldFrame.first) * m_boardGain.a;
		auto right = word(m_heldFrame.second) * m_boardGain.a;
		// The CM and LA boards' renderSample() retains an integer compatibility interface. The
		// DAC words have already been converted before their analog bus sum and VCA:
		// quantising again invents low-level distortion and clips a sum of otherwise valid
		// buses.
		if(m_la || m_cm32p || m_cm64 || m_proe)
		{
			const auto& sample = m_cm64 ? m_cm64->la().analogSample()
				: m_la ? m_la->analogSample() : m_proe ? m_proe->analogSample() : m_cm32p->analogSample();
			left = sample.first * (1.0f / 32768.0f) * m_boardGain.a;
			right = sample.second * (1.0f / 32768.0f) * m_boardGain.a * m_boardGain.rightA;
		}
		// The CM-64 is two boards that meet at one mixer, so its halves are summed here rather
		// than on the board: each passes its own circuit first.
		if(m_cm64)
		{
			const auto& pcm = m_cm64->pcm().analogSample();
			m_analogOutput.processSplit(left, right, pcm.first * (1.0f / 32768.0f) * m_boardGain.b,
			                            pcm.second * (1.0f / 32768.0f) * m_boardGain.b * m_boardGain.rightB);
		}
		else
			m_analogOutput.process(left, right);
		if(_outputs[0]) _outputs[0][_index] = left;
		if(_outputs[1]) _outputs[1][_index] = right;
		if(++m_holdPhase == m_analogOutput.oversampling())
			m_holdPhase = 0;
	}

	void HardwareDevice::handleTransportDiscontinuity(uint32_t generation)
	{
		m_transportGeneration = std::max(m_transportGeneration, generation);
		if(m_sc55MidiIn) m_sc55MidiIn->transportDiscontinuity(m_transportGeneration);
		if(m_sc88) m_sc88->transportDiscontinuity(m_transportGeneration);
		if(m_sc8820) m_sc8820->transportDiscontinuity(m_transportGeneration);
		if(m_cm32p) m_cm32p->transportDiscontinuity(m_transportGeneration);
		if(m_la) m_la->transportDiscontinuity(m_transportGeneration);
		if(m_cm64) m_cm64->transportDiscontinuity(m_transportGeneration);
		if(m_nu10b) m_nu10b->transportDiscontinuity(m_transportGeneration);
		if(m_nu20b) m_nu20b->transportDiscontinuity(m_transportGeneration);
		if(m_miig5) m_miig5->transportDiscontinuity(m_transportGeneration);
		if(m_mv30) m_mv30->transportDiscontinuity(m_transportGeneration);
		if(m_proe) m_proe->transportDiscontinuity(m_transportGeneration);
		silenceActiveChannels();
	}

	std::vector<std::pair<uint8_t, uint8_t>> HardwareDevice::silenceControllers(const DeviceModel _model)
	{
		// The LA and CM boards' firmware predates All Sound Off and ignores it; their manuals'
		// way is All Notes Off, which honours a held sustain pedal, so the pedal comes up first.
		if(isRolandLaFamily(_model))
			return {{synthLib::MC_SUSTAINPEDAL, 0}, {synthLib::MC_ALLNOTESOFF, 0}};
		// The MV-30's and the PRO-E's MIDI implementations have not been checked for All Sound Off:
		// send that and the LA boards' way both.
		if(_model == DeviceModel::Mv30 || _model == DeviceModel::ProE)
			return {{synthLib::MC_SUSTAINPEDAL, 0}, {synthLib::MC_ALLNOTESOFF, 0}, {synthLib::MC_ALLSOUNDOFF, 0}};
		return {{synthLib::MC_ALLSOUNDOFF, 0}};
	}

	void HardwareDevice::silenceActiveChannels()
	{
		const auto controllers = silenceControllers(m_model);
		for(int port = 3; port >= 0; --port)
		{
			for(int channel = 15; channel >= 0; --channel)
			{
				const auto channelBit = static_cast<uint8_t>(port * 16 + channel);
				if((m_activeChannels & (uint64_t{1} << channelBit)) == 0)
					continue;
				for(const auto& [controller, value] : controllers)
				{
					synthLib::SMidiEvent event(synthLib::MidiEventSource::Internal,
						static_cast<uint8_t>(synthLib::M_CONTROLCHANGE | channel), controller, value);
					event.port = static_cast<uint8_t>(port);
					event.transportGeneration = m_transportGeneration;
					sendMidiToBoard(event);
				}
			}
		}
		m_activeChannels = 0;
	}

	void HardwareDevice::trackMidiActivity(const synthLib::SMidiEvent& _event)
	{
		if(!synthLib::isTransportBound(_event) || _event.a < 0x80 || _event.a >= 0xf0)
			return;
		const auto status = _event.a & 0xf0;
		if(_event.port >= 4)
			return;
		const auto channelBit = static_cast<uint8_t>(_event.port * 16 + (_event.a & 0x0f));
		const auto channelMask = uint64_t{1} << channelBit;
		if(status == synthLib::M_CONTROLCHANGE && _event.b == synthLib::MC_SUSTAINPEDAL)
		{
			if(_event.c >= 64) m_heldChannels |= channelMask; else m_heldChannels &= ~channelMask;
		}
		if(status == synthLib::M_NOTEON && _event.c != 0)
			m_activeChannels |= channelMask;
		else if(status == synthLib::M_CONTROLCHANGE && _event.b == synthLib::MC_ALLSOUNDOFF)
			m_activeChannels &= ~channelMask;
		// On the boards without All Sound Off, All Notes Off is the end of a channel's sound
		// only while its pedal is up.
		else if(status == synthLib::M_CONTROLCHANGE && _event.b == synthLib::MC_ALLNOTESOFF &&
		        isRolandLaFamily(m_model) && (m_heldChannels & channelMask) == 0)
			m_activeChannels &= ~channelMask;
	}
}

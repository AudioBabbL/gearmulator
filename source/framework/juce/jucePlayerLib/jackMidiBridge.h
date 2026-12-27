#pragma once

#include "synthLib/midiTypes.h"

#include "juce_audio_devices/juce_audio_devices.h"
#include "juce_core/juce_core.h"
#include "juce_data_structures/juce_data_structures.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace jucePlayer
{
    // Linux JACK MIDI for the 88emu standalone. JUCE's JACK backend is audio-only, so this
    // publishes the same virtual A-D ports as PortMidi and opens other JACK MIDI ports.
    class JackMidiBridge final
    {
    public:
        using VirtualInputCallback = std::function<void(synthLib::SMidiEvent)>;
        using LiveInputCallback = std::function<void(const juce::MidiMessage&, uint8_t)>;

        static constexpr bool isSupported()
        {
#if JUCE_PLAYER_JACK_MIDI
            return true;
#else
            return false;
#endif
        }

        static constexpr const char* identifierPrefix() { return "jack:"; }

        static bool isJackIdentifier(const juce::String& _identifier);
        static juce::String identifierForPort(const juce::String& _portName);
        static juce::String portNameForIdentifier(const juce::String& _identifier);

        // JACK MIDI sources that 88emu can receive from, and sinks it can send to.
        // _excludeClient hides this process's own ports.
        static juce::Array<juce::MidiDeviceInfo> getInputDevices(const juce::String& _excludeClient = {});
        static juce::Array<juce::MidiDeviceInfo> getOutputDevices(const juce::String& _excludeClient = {});

        JackMidiBridge(VirtualInputCallback _virtualInput, LiveInputCallback _liveInput, std::string _clientName,
                       uint8_t _portCount, juce::PropertiesFile& _config);
        ~JackMidiBridge();

        juce::String clientName() const;
        bool isOwnPortName(const juce::String& _name) const;

        void setVirtualPortsEnabled(bool _enabled);
        bool virtualPortsEnabled() const;

        uint8_t groups(const juce::String& _identifier) const;
        void setGroups(const juce::MidiDeviceInfo& _input, uint8_t _groups);

        juce::String outputIdentifier() const;
        void setOutputIdentifier(const juce::String& _identifier);

        void enqueueOutput(const synthLib::SMidiEvent& _event);
        void restore();
        void persist() const;

        // CLI --midi-in replaces saved JACK routes when it is present.
        void applyCliInputs(const juce::Array<juce::MidiDeviceInfo>& _inputs, const std::vector<uint8_t>& _groups);
        void applyCliOutput(const juce::String& _identifier);

    private:
        class Impl;
        std::unique_ptr<Impl> m_impl;
        juce::String m_clientName;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(JackMidiBridge)
    };
} // namespace jucePlayer

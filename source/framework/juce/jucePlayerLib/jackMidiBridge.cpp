#include "jackMidiBridge.h"

#include "synthLib/midiBufferParser.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <map>
#include <mutex>
#include <stdexcept>
#include <utility>
#include <vector>

#if JUCE_PLAYER_JACK_MIDI
#include <dlfcn.h>
#include <jack/jack.h>
#include <jack/midiport.h>
#endif

namespace jucePlayer
{
    bool JackMidiBridge::isJackIdentifier(const juce::String& _identifier)
    {
        return _identifier.startsWith(identifierPrefix());
    }

    juce::String JackMidiBridge::identifierForPort(const juce::String& _portName)
    {
        return juce::String(identifierPrefix()) + _portName;
    }

    juce::String JackMidiBridge::portNameForIdentifier(const juce::String& _identifier)
    {
        return isJackIdentifier(_identifier) ? _identifier.substring(static_cast<int>(std::strlen(identifierPrefix())))
                                             : _identifier;
    }

#if !JUCE_PLAYER_JACK_MIDI

    class JackMidiBridge::Impl
    {
    };

    juce::Array<juce::MidiDeviceInfo> JackMidiBridge::getInputDevices(const juce::String&) { return {}; }
    juce::Array<juce::MidiDeviceInfo> JackMidiBridge::getOutputDevices(const juce::String&) { return {}; }

    JackMidiBridge::JackMidiBridge(VirtualInputCallback, LiveInputCallback, std::string _clientName, uint8_t,
                                   juce::PropertiesFile&) :
        m_clientName(std::move(_clientName))
    {
    }

    JackMidiBridge::~JackMidiBridge() = default;
    juce::String JackMidiBridge::clientName() const { return m_clientName; }
    bool JackMidiBridge::isOwnPortName(const juce::String&) const { return false; }
    void JackMidiBridge::setVirtualPortsEnabled(bool) {}
    bool JackMidiBridge::virtualPortsEnabled() const { return false; }
    uint8_t JackMidiBridge::groups(const juce::String&) const { return 0; }
    void JackMidiBridge::setGroups(const juce::MidiDeviceInfo&, uint8_t) {}
    juce::String JackMidiBridge::outputIdentifier() const { return {}; }
    void JackMidiBridge::setOutputIdentifier(const juce::String&) {}
    void JackMidiBridge::enqueueOutput(const synthLib::SMidiEvent&) {}
    void JackMidiBridge::restore() {}
    void JackMidiBridge::persist() const {}
    void JackMidiBridge::applyCliInputs(const juce::Array<juce::MidiDeviceInfo>&, const std::vector<uint8_t>&) {}
    void JackMidiBridge::applyCliOutput(const juce::String&) {}

#else

    namespace
    {
        constexpr auto g_inputConfigKey = "jackMidiInputGroups";
        constexpr auto g_outputConfigKey = "jackMidiOutput";
        constexpr size_t kPacketBytes = 256;
        constexpr size_t kPacketQueue = 1024;
        constexpr size_t kOutputQueue = 1024;

        std::string portSuffix(const size_t _port) { return " " + std::string(1, static_cast<char>('A' + _port)); }

        struct MidiPacket
        {
            uint8_t live = 0;
            uint8_t index = 0;
            uint16_t size = 0;
            uint8_t data[kPacketBytes]{};
        };

        template <typename T, size_t Capacity> class SpscQueue
        {
        public:
            bool tryPush(const T& _value)
            {
                const auto write = m_write.load(std::memory_order_relaxed);
                const auto next = (write + 1) % Capacity;
                if (next == m_read.load(std::memory_order_acquire))
                    return false;
                m_data[write] = _value;
                m_write.store(next, std::memory_order_release);
                return true;
            }

            bool tryPop(T& _value)
            {
                const auto read = m_read.load(std::memory_order_relaxed);
                if (read == m_write.load(std::memory_order_acquire))
                    return false;
                _value = m_data[read];
                m_read.store((read + 1) % Capacity, std::memory_order_release);
                return true;
            }

            void clear()
            {
                m_read.store(0, std::memory_order_relaxed);
                m_write.store(0, std::memory_order_relaxed);
            }

        private:
            std::array<T, Capacity> m_data{};
            std::atomic<size_t> m_read{0};
            std::atomic<size_t> m_write{0};
        };

        struct JackApi
        {
            void* handle = nullptr;
            jack_client_t* (*clientOpen)(const char*, jack_options_t, jack_status_t*, ...) = nullptr;
            int (*clientClose)(jack_client_t*) = nullptr;
            int (*activate)(jack_client_t*) = nullptr;
            int (*deactivate)(jack_client_t*) = nullptr;
            void (*onShutdown)(jack_client_t*, JackShutdownCallback, void*) = nullptr;
            void* (*portGetBuffer)(jack_port_t*, jack_nframes_t) = nullptr;
            jack_port_t* (*portRegister)(jack_client_t*, const char*, const char*, unsigned long, unsigned long) = nullptr;
            int (*portUnregister)(jack_client_t*, jack_port_t*) = nullptr;
            int (*setProcessCallback)(jack_client_t*, JackProcessCallback, void*) = nullptr;
            const char** (*getPorts)(jack_client_t*, const char*, const char*, unsigned long) = nullptr;
            int (*connect)(jack_client_t*, const char*, const char*) = nullptr;
            int (*disconnect)(jack_client_t*, const char*, const char*) = nullptr;
            const char* (*portName)(const jack_port_t*) = nullptr;
            int (*portConnected)(const jack_port_t*) = nullptr;
            void (*freePorts)(void*) = nullptr;
            const char* (*getClientName)(jack_client_t*) = nullptr;
            uint32_t (*midiGetEventCount)(void*) = nullptr;
            int (*midiEventGet)(jack_midi_event_t*, void*, uint32_t) = nullptr;
            void (*midiClearBuffer)(void*) = nullptr;
            jack_midi_data_t* (*midiEventReserve)(void*, jack_nframes_t, size_t) = nullptr;

            bool load()
            {
                if (handle)
                    return clientOpen != nullptr;
                handle = dlopen("libjack.so.0", RTLD_LAZY);
                if (!handle)
                    handle = dlopen("libjack.so", RTLD_LAZY);
                if (!handle)
                    return false;
                const auto loadSym = [this](auto& _fn, const char* _name)
                {
                    _fn = reinterpret_cast<std::decay_t<decltype(_fn)>>(dlsym(handle, _name));
                    return _fn != nullptr;
                };
                return loadSym(clientOpen, "jack_client_open") && loadSym(clientClose, "jack_client_close") &&
                    loadSym(activate, "jack_activate") && loadSym(deactivate, "jack_deactivate") &&
                    loadSym(onShutdown, "jack_on_shutdown") && loadSym(portGetBuffer, "jack_port_get_buffer") &&
                    loadSym(portRegister, "jack_port_register") && loadSym(portUnregister, "jack_port_unregister") &&
                    loadSym(setProcessCallback, "jack_set_process_callback") && loadSym(getPorts, "jack_get_ports") &&
                    loadSym(connect, "jack_connect") && loadSym(disconnect, "jack_disconnect") &&
                    loadSym(portName, "jack_port_name") && loadSym(portConnected, "jack_port_connected") &&
                    loadSym(freePorts, "jack_free") && loadSym(getClientName, "jack_get_client_name") &&
                    loadSym(midiGetEventCount, "jack_midi_get_event_count") &&
                    loadSym(midiEventGet, "jack_midi_event_get") && loadSym(midiClearBuffer, "jack_midi_clear_buffer") &&
                    loadSym(midiEventReserve, "jack_midi_event_reserve");
            }
        };

        JackApi& jackApi()
        {
            static JackApi api;
            api.load();
            return api;
        }

        juce::Array<juce::MidiDeviceInfo> listJackMidiPorts(const bool _forInput, const juce::String& _excludeClient)
        {
            juce::Array<juce::MidiDeviceInfo> devices;
            auto& api = jackApi();
            if (!api.clientOpen)
                return devices;

            jack_status_t status{};
            auto* client = api.clientOpen("88emu-scan", JackNoStartServer, &status);
            if (!client)
                return devices;

            const auto flags = _forInput ? JackPortIsOutput : JackPortIsInput;
            if (const auto** ports = api.getPorts(client, nullptr, JACK_DEFAULT_MIDI_TYPE, flags))
            {
                for (int i = 0; ports[i]; ++i)
                {
                    const juce::String name(ports[i]);
                    const auto clientName = name.upToFirstOccurrenceOf(":", false, false);
                    if (_excludeClient.isNotEmpty() && clientName == _excludeClient)
                        continue;
                    if (clientName == "88emu-scan")
                        continue;
                    devices.add({name, JackMidiBridge::identifierForPort(name)});
                }
                api.freePorts(ports);
            }
            api.clientClose(client);
            return devices;
        }

        juce::MidiMessage messageFromEvent(const synthLib::SMidiEvent& _event)
        {
            if (!_event.sysex.empty())
            {
                if (_event.sysex.size() >= 2)
                    return juce::MidiMessage::createSysExMessage(_event.sysex.data() + 1,
                                                                 static_cast<int>(_event.sysex.size() - 2));
                return {};
            }
            const uint8_t bytes[3]{_event.a, _event.b, _event.c};
            const int length = synthLib::MidiBufferParser::lengthFromStatusByte(_event.a);
            if (length <= 0 || length > 3)
                return {};
            return juce::MidiMessage(bytes, length);
        }
    } // namespace

    class JackMidiBridge::Impl final : private juce::Thread
    {
    public:
        Impl(VirtualInputCallback _virtualInput, LiveInputCallback _liveInput, std::string _clientName,
             const uint8_t _portCount, juce::PropertiesFile& _config) :
            juce::Thread(_clientName + " JACK MIDI"), m_virtualInput(std::move(_virtualInput)),
            m_liveInput(std::move(_liveInput)), m_clientName(std::move(_clientName)), m_portCount(_portCount),
            m_config(_config)
        {
            if (m_portCount == 0 || m_portCount > 16)
                throw std::invalid_argument("JACK MIDI needs 1..16 ports");
            startThread();
        }

        ~Impl() override
        {
            signalThreadShouldExit();
            notify();
            stopThread(2000);
            closeClient();
        }

        std::string clientName() const { return m_clientName; }

        bool isOwnPortName(const juce::String& _name) const
        {
            const auto prefix = juce::String(m_clientName) + ":";
            if (_name.startsWith(prefix))
                return true;
            for (uint8_t port = 0; port < m_portCount; ++port)
            {
                const auto suffix = portSuffix(port);
                if (_name == juce::String(m_clientName + " MIDI IN" + suffix) ||
                    _name == juce::String(m_clientName + " MIDI OUT" + suffix) ||
                    _name == juce::String("MIDI IN" + suffix) || _name == juce::String("MIDI OUT" + suffix))
                    return true;
            }
            return _name == juce::String(m_clientName) + ":MIDI OUT" || _name == "MIDI OUT";
        }

        void setVirtualPortsEnabled(const bool _enabled)
        {
            m_virtualEnabled.store(_enabled, std::memory_order_release);
            notify();
        }

        bool virtualPortsEnabled() const { return m_virtualEnabled.load(std::memory_order_acquire); }

        uint8_t groups(const juce::String& _identifier) const
        {
            const std::lock_guard lock(m_mutex);
            const auto it = m_routes.find(_identifier);
            return it != m_routes.end() ? it->second : 0;
        }

        void setGroups(const juce::MidiDeviceInfo& _input, const uint8_t _groups)
        {
            {
                const std::lock_guard lock(m_mutex);
                if (_groups)
                    m_routes[_input.identifier] = _groups;
                else
                    m_routes.erase(_input.identifier);
                m_routesDirty = true;
            }
            persistInputs();
            notify();
        }

        juce::String outputIdentifier() const
        {
            const std::lock_guard lock(m_mutex);
            return m_outputIdentifier;
        }

        void setOutputIdentifier(const juce::String& _identifier)
        {
            {
                const std::lock_guard lock(m_mutex);
                m_outputIdentifier = _identifier;
                m_outputDirty = true;
            }
            m_config.setValue(g_outputConfigKey, _identifier);
            m_config.saveIfNeeded();
            notify();
        }

        void enqueueOutput(const synthLib::SMidiEvent& _event) { m_output.tryPush(_event); }

        void restore()
        {
            {
                const std::lock_guard lock(m_mutex);
                m_routes.clear();
                if (const auto saved = m_config.getXmlValue(g_inputConfigKey))
                {
                    for (const auto* input : saved->getChildWithTagNameIterator("INPUT"))
                    {
                        const auto groups = static_cast<uint8_t>(input->getIntAttribute("groups") & 0x0f);
                        if (groups)
                            m_routes[input->getStringAttribute("identifier")] = groups;
                    }
                }
                m_outputIdentifier = m_config.getValue(g_outputConfigKey);
                m_routesDirty = true;
                m_outputDirty = true;
            }
            notify();
        }

        void persist() const { persistInputs(); }

        void applyCliInputs(const juce::Array<juce::MidiDeviceInfo>& _inputs, const std::vector<uint8_t>& _groups)
        {
            {
                const std::lock_guard lock(m_mutex);
                m_routes.clear();
                for (int i = 0; i < _inputs.size(); ++i)
                    if (i < static_cast<int>(_groups.size()) && _groups[static_cast<size_t>(i)])
                        m_routes[_inputs[i].identifier] = _groups[static_cast<size_t>(i)];
                m_routesDirty = true;
            }
            persistInputs();
            notify();
        }

        void applyCliOutput(const juce::String& _identifier) { setOutputIdentifier(_identifier); }

        int process(const jack_nframes_t _nframes)
        {
            auto& api = jackApi();
            if (m_virtualPortsOpen.load(std::memory_order_acquire))
            {
                for (uint8_t port = 0; port < m_portCount; ++port)
                    readPort(api, m_virtualIn[port], 0, port, _nframes);
            }
            for (size_t i = 0; i < m_livePorts.size(); ++i)
                if (m_livePorts[i].port)
                    readPort(api, m_livePorts[i].port, 1, static_cast<uint8_t>(i), _nframes);

            if (m_virtualPortsOpen.load(std::memory_order_acquire))
            {
                for (uint8_t port = 0; port < m_portCount; ++port)
                    if (m_virtualOut[port])
                        api.midiClearBuffer(api.portGetBuffer(m_virtualOut[port], _nframes));
            }
            if (m_outputPort)
                api.midiClearBuffer(api.portGetBuffer(m_outputPort, _nframes));

            synthLib::SMidiEvent event;
            while (m_output.tryPop(event))
                writeEvent(api, event, _nframes);
            return 0;
        }

        void markDisconnected() { m_disconnected.store(true, std::memory_order_release); }

    private:
        struct LivePort
        {
            juce::String identifier;
            jack_port_t* port = nullptr;
            uint8_t groups = 0;
        };

        void run() override
        {
            std::array<synthLib::MidiBufferParser, 16> virtualParsers{
                synthLib::MidiBufferParser(synthLib::MidiEventSource::Physical),
                synthLib::MidiBufferParser(synthLib::MidiEventSource::Physical),
                synthLib::MidiBufferParser(synthLib::MidiEventSource::Physical),
                synthLib::MidiBufferParser(synthLib::MidiEventSource::Physical),
                synthLib::MidiBufferParser(synthLib::MidiEventSource::Physical),
                synthLib::MidiBufferParser(synthLib::MidiEventSource::Physical),
                synthLib::MidiBufferParser(synthLib::MidiEventSource::Physical),
                synthLib::MidiBufferParser(synthLib::MidiEventSource::Physical),
                synthLib::MidiBufferParser(synthLib::MidiEventSource::Physical),
                synthLib::MidiBufferParser(synthLib::MidiEventSource::Physical),
                synthLib::MidiBufferParser(synthLib::MidiEventSource::Physical),
                synthLib::MidiBufferParser(synthLib::MidiEventSource::Physical),
                synthLib::MidiBufferParser(synthLib::MidiEventSource::Physical),
                synthLib::MidiBufferParser(synthLib::MidiEventSource::Physical),
                synthLib::MidiBufferParser(synthLib::MidiEventSource::Physical),
                synthLib::MidiBufferParser(synthLib::MidiEventSource::Physical)};
            std::vector<synthLib::MidiBufferParser> liveParsers;
            std::vector<synthLib::SMidiEvent> events;

            while (!threadShouldExit())
            {
                if (m_disconnected.exchange(false, std::memory_order_acq_rel) || !m_client)
                    reconnect();

                applyVirtualPorts();
                applyRoutes(liveParsers);
                applyOutput();
                if (++m_retryTicks >= 500)
                {
                    m_retryTicks = 0;
                    retryConnections();
                }

                MidiPacket packet;
                while (m_input.tryPop(packet))
                {
                    auto& parser = packet.live ? liveParsers[packet.index] : virtualParsers[packet.index];
                    for (uint16_t i = 0; i < packet.size; ++i)
                        parser.write(packet.data[i]);
                    events.clear();
                    parser.getEvents(events);
                    if (packet.live)
                    {
                        uint8_t groups = 0;
                        {
                            const std::lock_guard lock(m_mutex);
                            if (packet.index < m_livePorts.size())
                                groups = m_livePorts[packet.index].groups;
                        }
                        if (!groups || !m_liveInput)
                            continue;
                        for (const auto& event : events)
                        {
                            const auto message = messageFromEvent(event);
                            if (message.getRawDataSize() > 0 || message.isSysEx())
                                m_liveInput(message, groups);
                        }
                    }
                    else if (m_virtualInput)
                    {
                        for (auto& event : events)
                        {
                            event.port = packet.index;
                            m_virtualInput(std::move(event));
                        }
                    }
                }

                wait(1);
            }
        }

        static int processCallback(const jack_nframes_t _nframes, void* _arg)
        {
            return static_cast<Impl*>(_arg)->process(_nframes);
        }

        static void shutdownCallback(void* _arg) { static_cast<Impl*>(_arg)->markDisconnected(); }

        void reconnect()
        {
            closeClient();
            auto& api = jackApi();
            if (!api.clientOpen)
                return;
            jack_status_t status{};
            m_client = api.clientOpen(m_clientName.c_str(), JackNoStartServer, &status);
            if (!m_client)
                return;
            if (const auto* actual = api.getClientName(m_client))
                m_clientName = actual;
            api.onShutdown(m_client, shutdownCallback, this);
            api.setProcessCallback(m_client, processCallback, this);
            if (api.activate(m_client) != 0)
            {
                closeClient();
                return;
            }
            m_virtualPortsOpen.store(false, std::memory_order_release);
            m_needVirtualPorts = true;
            {
                const std::lock_guard lock(m_mutex);
                m_routesDirty = true;
                m_outputDirty = true;
            }
        }

        void closeClient()
        {
            auto& api = jackApi();
            m_virtualPortsOpen.store(false, std::memory_order_release);
            if (m_client && api.deactivate)
                api.deactivate(m_client);
            m_virtualIn.fill(nullptr);
            m_virtualOut.fill(nullptr);
            m_livePorts.clear();
            m_outputPort = nullptr;
            m_connectedOutput.clear();
            if (m_client && api.clientClose)
                api.clientClose(m_client);
            m_client = nullptr;
            m_input.clear();
        }

        void applyVirtualPorts()
        {
            if (!m_client)
                return;
            const bool want = m_virtualEnabled.load(std::memory_order_acquire);
            if (!m_needVirtualPorts && want == m_virtualPortsOpen.load(std::memory_order_acquire))
                return;
            auto& api = jackApi();
            api.deactivate(m_client);
            m_virtualPortsOpen.store(false, std::memory_order_release);
            for (uint8_t port = 0; port < m_portCount; ++port)
            {
                if (m_virtualIn[port])
                    api.portUnregister(m_client, m_virtualIn[port]);
                if (m_virtualOut[port])
                    api.portUnregister(m_client, m_virtualOut[port]);
                m_virtualIn[port] = nullptr;
                m_virtualOut[port] = nullptr;
            }
            if (want)
            {
                for (uint8_t port = 0; port < m_portCount; ++port)
                {
                    const auto inName = "MIDI IN" + portSuffix(port);
                    const auto outName = "MIDI OUT" + portSuffix(port);
                    m_virtualIn[port] =
                        api.portRegister(m_client, inName.c_str(), JACK_DEFAULT_MIDI_TYPE, JackPortIsInput, 0);
                    m_virtualOut[port] =
                        api.portRegister(m_client, outName.c_str(), JACK_DEFAULT_MIDI_TYPE, JackPortIsOutput, 0);
                }
                m_virtualPortsOpen.store(true, std::memory_order_release);
            }
            m_needVirtualPorts = false;
            api.activate(m_client);
        }

        void applyRoutes(std::vector<synthLib::MidiBufferParser>& _liveParsers)
        {
            if (!m_client)
                return;
            std::map<juce::String, uint8_t> routes;
            {
                const std::lock_guard lock(m_mutex);
                if (!m_routesDirty)
                {
                    // Keep groups current even without a topology change.
                    for (auto& live : m_livePorts)
                    {
                        const auto it = m_routes.find(live.identifier);
                        live.groups = it != m_routes.end() ? it->second : 0;
                    }
                    return;
                }
                routes = m_routes;
                m_routesDirty = false;
            }

            auto& api = jackApi();
            api.deactivate(m_client);
            for (auto& live : m_livePorts)
                if (live.port)
                    api.portUnregister(m_client, live.port);
            m_livePorts.clear();
            _liveParsers.clear();

            int index = 0;
            for (const auto& [identifier, groups] : routes)
            {
                if (!groups)
                    continue;
                const auto source = portNameForIdentifier(identifier);
                const auto portName = "IN " + std::to_string(index++);
                auto* port = api.portRegister(m_client, portName.c_str(), JACK_DEFAULT_MIDI_TYPE, JackPortIsInput, 0);
                if (!port)
                    continue;
                const auto* dest = api.portName(port);
                if (dest)
                    api.connect(m_client, source.toRawUTF8(), dest);
                m_livePorts.push_back({identifier, port, groups});
                _liveParsers.emplace_back(synthLib::MidiEventSource::Physical);
            }
            api.activate(m_client);
        }

        void applyOutput()
        {
            if (!m_client)
                return;
            juce::String identifier;
            {
                const std::lock_guard lock(m_mutex);
                if (!m_outputDirty && m_outputPort)
                    return;
                identifier = m_outputIdentifier;
                m_outputDirty = false;
            }
            auto& api = jackApi();
            if (!m_outputPort)
            {
                api.deactivate(m_client);
                m_outputPort = api.portRegister(m_client, "MIDI OUT", JACK_DEFAULT_MIDI_TYPE, JackPortIsOutput, 0);
                api.activate(m_client);
                if (!m_outputPort)
                    return;
            }
            if (const auto* source = api.portName(m_outputPort); source && m_connectedOutput.isNotEmpty())
            {
                api.disconnect(m_client, source, m_connectedOutput.toRawUTF8());
                m_connectedOutput.clear();
            }
            const auto dest = portNameForIdentifier(identifier);
            if (dest.isEmpty())
                return;
            if (const auto* source = api.portName(m_outputPort))
            {
                api.connect(m_client, source, dest.toRawUTF8());
                m_connectedOutput = dest;
            }
        }

        void retryConnections()
        {
            if (!m_client)
                return;
            auto& api = jackApi();
            for (auto& live : m_livePorts)
            {
                if (!live.port || api.portConnected(live.port) > 0)
                    continue;
                if (const auto* dest = api.portName(live.port))
                    api.connect(m_client, portNameForIdentifier(live.identifier).toRawUTF8(), dest);
            }
            if (m_outputPort && m_connectedOutput.isNotEmpty() && api.portConnected(m_outputPort) == 0)
                if (const auto* source = api.portName(m_outputPort))
                    api.connect(m_client, source, m_connectedOutput.toRawUTF8());
        }

        void readPort(JackApi& _api, jack_port_t* _port, const uint8_t _live, const uint8_t _index,
                      const jack_nframes_t _nframes)
        {
            if (!_port)
                return;
            auto* buffer = _api.portGetBuffer(_port, _nframes);
            const auto count = _api.midiGetEventCount(buffer);
            for (uint32_t i = 0; i < count; ++i)
            {
                jack_midi_event_t event{};
                if (_api.midiEventGet(&event, buffer, i) != 0 || !event.buffer || event.size == 0)
                    continue;
                size_t offset = 0;
                while (offset < event.size)
                {
                    MidiPacket packet;
                    packet.live = _live;
                    packet.index = _index;
                    packet.size = static_cast<uint16_t>(std::min(kPacketBytes, event.size - offset));
                    std::memcpy(packet.data, event.buffer + offset, packet.size);
                    if (!m_input.tryPush(packet))
                        return;
                    offset += packet.size;
                }
            }
        }

        void writeEvent(JackApi& _api, const synthLib::SMidiEvent& _event, const jack_nframes_t _nframes)
        {
            const auto writeTo = [&](jack_port_t* _port)
            {
                if (!_port)
                    return;
                auto* buffer = _api.portGetBuffer(_port, _nframes);
                if (!_event.sysex.empty())
                {
                    if (auto* dest = _api.midiEventReserve(buffer, 0, _event.sysex.size()))
                        std::memcpy(dest, _event.sysex.data(), _event.sysex.size());
                    return;
                }
                const int length = synthLib::MidiBufferParser::lengthFromStatusByte(_event.a);
                if (length <= 0 || length > 3)
                    return;
                if (auto* dest = _api.midiEventReserve(buffer, 0, static_cast<size_t>(length)))
                {
                    dest[0] = _event.a;
                    if (length > 1)
                        dest[1] = _event.b;
                    if (length > 2)
                        dest[2] = _event.c;
                }
            };

            if (m_virtualPortsOpen.load(std::memory_order_acquire) && _event.port < m_portCount)
                writeTo(m_virtualOut[_event.port]);
            writeTo(m_outputPort);
        }

        void persistInputs() const
        {
            juce::XmlElement saved("JACKMIDIINPUTGROUPS");
            {
                const std::lock_guard lock(m_mutex);
                for (const auto& [identifier, groups] : m_routes)
                {
                    auto* input = saved.createNewChildElement("INPUT");
                    input->setAttribute("identifier", identifier);
                    input->setAttribute("name", portNameForIdentifier(identifier));
                    input->setAttribute("groups", groups);
                }
            }
            m_config.setValue(g_inputConfigKey, &saved);
            m_config.saveIfNeeded();
        }

        VirtualInputCallback m_virtualInput;
        LiveInputCallback m_liveInput;
        std::string m_clientName;
        const uint8_t m_portCount;
        juce::PropertiesFile& m_config;

        jack_client_t* m_client = nullptr;
        std::array<jack_port_t*, 16> m_virtualIn{};
        std::array<jack_port_t*, 16> m_virtualOut{};
        std::vector<LivePort> m_livePorts;
        jack_port_t* m_outputPort = nullptr;
        juce::String m_connectedOutput;

        SpscQueue<MidiPacket, kPacketQueue> m_input;
        SpscQueue<synthLib::SMidiEvent, kOutputQueue> m_output;

        std::atomic<bool> m_virtualEnabled{false};
        std::atomic<bool> m_virtualPortsOpen{false};
        std::atomic<bool> m_disconnected{false};
        bool m_needVirtualPorts = true;

        mutable std::mutex m_mutex;
        std::map<juce::String, uint8_t> m_routes;
        juce::String m_outputIdentifier;
        bool m_routesDirty = true;
        bool m_outputDirty = true;
        int m_retryTicks = 0;
    };

    juce::Array<juce::MidiDeviceInfo> JackMidiBridge::getInputDevices(const juce::String& _excludeClient)
    {
        return listJackMidiPorts(true, _excludeClient);
    }

    juce::Array<juce::MidiDeviceInfo> JackMidiBridge::getOutputDevices(const juce::String& _excludeClient)
    {
        return listJackMidiPorts(false, _excludeClient);
    }

    JackMidiBridge::JackMidiBridge(VirtualInputCallback _virtualInput, LiveInputCallback _liveInput,
                                   std::string _clientName, const uint8_t _portCount, juce::PropertiesFile& _config) :
        m_impl(std::make_unique<Impl>(std::move(_virtualInput), std::move(_liveInput), _clientName, _portCount, _config)),
        m_clientName(std::move(_clientName))
    {
        restore();
    }

    JackMidiBridge::~JackMidiBridge() = default;

    juce::String JackMidiBridge::clientName() const
    {
        return m_impl ? juce::String(m_impl->clientName()) : m_clientName;
    }

    bool JackMidiBridge::isOwnPortName(const juce::String& _name) const
    {
        return m_impl && m_impl->isOwnPortName(_name);
    }

    void JackMidiBridge::setVirtualPortsEnabled(const bool _enabled)
    {
        if (m_impl)
            m_impl->setVirtualPortsEnabled(_enabled);
    }

    bool JackMidiBridge::virtualPortsEnabled() const { return m_impl && m_impl->virtualPortsEnabled(); }

    uint8_t JackMidiBridge::groups(const juce::String& _identifier) const
    {
        return m_impl ? m_impl->groups(_identifier) : 0;
    }

    void JackMidiBridge::setGroups(const juce::MidiDeviceInfo& _input, const uint8_t _groups)
    {
        if (m_impl)
            m_impl->setGroups(_input, _groups);
    }

    juce::String JackMidiBridge::outputIdentifier() const { return m_impl ? m_impl->outputIdentifier() : juce::String{}; }

    void JackMidiBridge::setOutputIdentifier(const juce::String& _identifier)
    {
        if (m_impl)
            m_impl->setOutputIdentifier(_identifier);
    }

    void JackMidiBridge::enqueueOutput(const synthLib::SMidiEvent& _event)
    {
        if (m_impl)
            m_impl->enqueueOutput(_event);
    }

    void JackMidiBridge::restore()
    {
        if (m_impl)
            m_impl->restore();
    }

    void JackMidiBridge::persist() const
    {
        if (m_impl)
            m_impl->persist();
    }

    void JackMidiBridge::applyCliInputs(const juce::Array<juce::MidiDeviceInfo>& _inputs,
                                        const std::vector<uint8_t>& _groups)
    {
        if (m_impl)
            m_impl->applyCliInputs(_inputs, _groups);
    }

    void JackMidiBridge::applyCliOutput(const juce::String& _identifier)
    {
        if (m_impl)
            m_impl->applyCliOutput(_identifier);
    }

#endif
} // namespace jucePlayer

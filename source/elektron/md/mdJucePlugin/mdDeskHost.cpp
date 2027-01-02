#include "mdDeskHost.h"

#include "mdController.h"
#include "mdDeskSession.h"
#include "mdMachineMidiOut.h"
#include "mdNativeDevice.h"
#include "mdPluginProcessor.h"
#include "nativeSounds.h"
#include "nativeStarterSets.h"
#include "nativeWaves.h"
#if MDMM_EDITFLOW_DRIVER
#include "mdEditFlowDriver.h"
#endif

#include "baseLib/binarystream.h"
#include "juceUiLib/messageRoute.h"
#include "jucePluginLib/dummydevice.h"

#include <algorithm>
#include <array>
#include <optional>

namespace mdJucePlugin
{
	bool isNoRomDevice(const synthLib::Device* const _device)
	{
		return dynamic_cast<const pluginLib::DummyDevice*>(_device) != nullptr;
	}

	DeskHost::DeskHost(AudioPluginAudioProcessor& _processor) : m_processor(_processor)
	{
		mdNative::provideStarterSets();		// a new beat's sounds, whichever engine plays
		mdNative::provideSounds();			// and finished sounds for a track
		mdNative::provideWaves();			// and the DigiPRO waves as they are, for their pictures
		genericUI::messageRoute::enable();	// no native alerts: the page shows what the plug-in has to say
	}

	DeskHost::~DeskHost()
	{
		genericUI::messageRoute::forget(static_cast<const void*>(&m_processor));	// its notices that wait for a window
		m_editFlowDriver.reset();
	}

	std::vector<uint8_t> DeskHost::automationSnapshot() const
	{
		// our own engine's values are its content's (NATV): in AUTO they would be edits of the ROM machine's kit
		if(!m_processor.hasController() || m_processor.machineFacts().kind == MachineFacts::Kind::Native)
			return {};
		return dynamic_cast<const Controller&>(m_processor.getController()).createAutomationSnapshot();
	}

	namespace
	{
		// The project's chunks that live without a machine: the editor's setup, the DAW's automation parameters, an
		// alpha project's MIDI mapping (read only), what our own engine keeps, the DAW's values on their way to it, and that it was
		// chosen. The rest (the device state "MIDI", the machine
		// memory's mark "MMEM", ...) is the machine's or is taken from the project when the machine comes.
		// The plug-in's own settings live without a machine too: the gain, the sample rate conversion, the MIDI ports and
		// routes, the program's name, the RAM recorders' way (AudioPluginAudioProcessor::saveOwnSettings).
		constexpr std::array<std::array<char, 4>, 14> g_machineFree{
			pluginLib::fourCC("GAIN"), pluginLib::fourCC("DSPC"), pluginLib::fourCC("DSSR"), pluginLib::fourCC("RSMP"), pluginLib::fourCC("mpIO"),
			pluginLib::fourCC("MiRM"), pluginLib::fourCC("PROG"), pluginLib::fourCC("RAMF"),
			pluginLib::fourCC("MDSK"), pluginLib::fourCC("NATV"), pluginLib::fourCC("NATP"), pluginLib::fourCC("ENGN"),
			pluginLib::fourCC("AUTO"), pluginLib::fourCC("MDLN")};
	}

	// Those chunks as the plug-in writes them now (the processor's own writers: saveChunks, pluginLib's MIDI learn).
	std::vector<pluginLib::ProjectChunk> DeskHost::machineFreeChunks() const
	{
		baseLib::BinaryStream s;
		m_processor.saveOwnSettings(s);
		saveChunks(s);
		std::vector<uint8_t> block;
		s.toVector(block);
		auto chunks = pluginLib::parseChunks(block);
		return chunks ? std::move(*chunks) : std::vector<pluginLib::ProjectChunk>{};
	}

	// A project's chunks of those kinds, read by the processor's own readers (none: the setup is the default, the others
	// stay as they are, as with any project load).
	void DeskHost::applyMachineFreeChunks(const pluginLib::ProjectState& _project)
	{
		std::vector<pluginLib::ProjectChunk> given;
		for(const auto& k : g_machineFree)
			if(const auto* c = pluginLib::findChunk(_project.chunks, k))
				given.push_back(*c);
		beginProjectLoad();
		baseLib::BinaryStream s(pluginLib::writeChunks(given));
		baseLib::ChunkReader reader(s);
		const machineMidiOut::RouteAfterLoad machineMidiRoute(m_processor.getMidiRoutingMatrix());	// B-037, as in loadCustomData
		m_processor.loadChunkData(reader);	// with this host's own readers
		(void)reader.tryRead();
		if(!pluginLib::findChunk(_project.chunks, pluginLib::fourCC("RAMF")))
			m_processor.setRamRecordingMode(md::RamRecordingMode::Original);	// a project from before that choice, as in loadCustomData
	}

	bool DeskHost::holdState(const void* const _data, const int _size)
	{
		if(!m_processor.machineFacts().withoutRom())
			return false;
		std::vector<uint8_t> project(static_cast<const uint8_t*>(_data), static_cast<const uint8_t*>(_data) + std::max(_size, 0));
		// What lives without a machine follows the project at once: the editor's setup, the DAW's parameters, the MIDI mapping.
		if(const auto p = pluginLib::parseProject(project))
			applyMachineFreeChunks(*p);
		auto free = machineFreeChunks();
		const std::lock_guard lock(m_heldMutex);
		m_held = std::move(project);
		m_heldFree = std::move(free);
		return true;
	}

	// The held project with every machine-free chunk that moved since it was given rewritten (the rest byte for byte);
	// none when something moved and no project is held.
	std::optional<std::vector<uint8_t>> DeskHost::heldProject() const
	{
		std::vector<uint8_t> held;
		std::vector<pluginLib::ProjectChunk> heldFree;
		{
			const std::lock_guard lock(m_heldMutex);
			held = m_held;
			heldFree = m_heldFree;
		}
		const auto now = machineFreeChunks();
		if(held.empty())
		{
			// no project to keep: the plug-in's own state saves what moved, and nothing is saved when nothing did
			const bool asNew = std::all_of(now.begin(), now.end(), [this](const pluginLib::ProjectChunk& _c)
			{
				const auto* const c = pluginLib::findChunk(m_newSettings, _c.fourCC);
				return c && *c == _c;
			});
			return asNew ? std::optional<std::vector<uint8_t>>(std::vector<uint8_t>{}) : std::nullopt;
		}
		if(now == heldFree)
			return held;
		auto project = pluginLib::parseProject(held);
		if(!project)
			return held;
		pluginLib::putMoved(project->chunks, heldFree, now);
		return pluginLib::writeProject(*project);
	}

	bool DeskHost::heldState(juce::MemoryBlock& _out) const
	{
		if(!m_processor.machineFacts().withoutRom())
			return false;
		const auto project = heldProject();
		if(!project)
			return false;
		_out.append(project->data(), project->size());
		return true;
	}

	bool DeskHost::takeHeldState(std::vector<uint8_t>& _out)
	{
		// what moved while it was held goes to the machine with it
		auto project = heldProject();
		const std::lock_guard lock(m_heldMutex);
		_out = project && !m_held.empty() ? std::move(*project) : std::move(m_held);
		m_held.clear();
		m_heldFree.clear();
		return !_out.empty();
	}

	std::string DeskHost::heldRomName() const
	{
		std::vector<uint8_t> held;
		{
			const std::lock_guard lock(m_heldMutex);
			held = m_held;
		}
		const auto project = pluginLib::parseProject(held);
		const auto* const c = project ? pluginLib::findChunk(project->chunks, pluginLib::fourCC("ROMC")) : nullptr;
		if(!c)
			return {};
		baseLib::BinaryStream s(c->data);
		return s.readString();
	}

	bool DeskHost::hasMachineState(const pluginLib::ProjectState& _project)
	{
		const auto* const c = pluginLib::findChunk(_project.chunks, pluginLib::fourCC("MIDI"));
		return c && !c->data.empty();
	}

	bool DeskHost::playsOwnEngine(const pluginLib::ProjectState& _project)
	{
		const auto* const c = pluginLib::findChunk(_project.chunks, pluginLib::fourCC("ENGN"));
		return c && !c->data.empty() && c->data.front() == 1;
	}

	void DeskHost::startSession()
	{
		{
			baseLib::BinaryStream s;
			m_processor.saveOwnSettings(s);
			std::vector<uint8_t> block;
			s.toVector(block);
			if(auto chunks = pluginLib::parseChunks(block))
				m_newSettings = std::move(*chunks);
		}
		m_session = DeskSession::create(m_processor);
#if MDMM_EDITFLOW_DRIVER
		m_editFlowDriver = startEditFlowDriver(m_processor, *m_session);
#endif
	}

	void DeskHost::saveChunks(baseLib::BinaryStream& _stream) const
	{
		if(const auto s = setup(); !s.empty())
		{
			baseLib::ChunkWriter chunk(_stream, "MDSK", 1);
			_stream.write(s);
		}
		std::vector<uint8_t> pending;
		if(const auto content = nativeContent(&pending); !content.empty())
		{
			baseLib::ChunkWriter chunk(_stream, "NATV", 1);
			_stream.write(content);
		}
		if(!pending.empty())
		{
			baseLib::ChunkWriter chunk(_stream, "NATP", 1);		// after NATV: these win over its kit
			_stream.write(pending);
		}
		if(m_processor.ownEngineChosen())
		{
			baseLib::ChunkWriter chunk(_stream, "ENGN", 1);		// read before the rest (AudioPluginAudioProcessor::engineOf)
			_stream.write(static_cast<uint8_t>(1));
		}
		if(const auto snapshot = automationSnapshot(); !snapshot.empty())
		{
			baseLib::ChunkWriter chunk(_stream, "AUTO", 1);
			_stream.write(snapshot);
		}
	}

	std::vector<uint8_t> DeskHost::nativeContent(std::vector<uint8_t>* const _pending) const
	{
		// Read before the content: a value the engine takes in between is in both, never in neither.
		std::vector<uint8_t> snapshot;
		if(_pending && m_processor.hasController() && m_processor.machineFacts().kind == MachineFacts::Kind::Native)
			snapshot = dynamic_cast<const Controller&>(m_processor.getController()).createAutomationSnapshot();
		auto live = m_processor.getPlugin().withDeviceLocked([&](synthLib::Device* const _device) -> std::optional<std::vector<uint8_t>>
		{
			const auto* const device = dynamic_cast<const NativeDevice*>(_device);
			if(!device)
				return std::nullopt;
			if(!snapshot.empty())
				*_pending = Controller::pendingOf(std::move(snapshot),
					[&](const uint8_t _page, const uint8_t _part, const uint8_t _index) { return device->parameter(_page, _part, _index); });
			return device->content();
		});
		const std::lock_guard lock(m_nativeMutex);
		if(live)
			m_native = std::move(*live);
		return m_native;
	}

	void DeskHost::setNativeContent(std::vector<uint8_t> _content)
	{
		auto* const controller = m_processor.hasController() ? dynamic_cast<Controller*>(&m_processor.getController()) : nullptr;
		const auto values = m_processor.getPlugin().withDeviceLocked([&](synthLib::Device* const _device) -> std::vector<uint8_t>
		{
			auto* const device = dynamic_cast<NativeDevice*>(_device);
			if(!device)
				return {};
			device->setContent(_content);
			return !controller ? std::vector<uint8_t>{} : controller->automationSnapshotOf(device->baseChannel(), device->kitSlot(),
				[&](const uint8_t _page, const uint8_t _part, const uint8_t _index) { return device->parameter(_page, _part, _index); });
		});
		{
			const std::lock_guard lock(m_nativeMutex);
			m_native = std::move(_content);
		}
		// the DAW's parameters follow the kit that came, as from a ROM project's AUTO chunk
		if(!values.empty())
			(void)controller->restoreAutomationSnapshot(values);
	}

	void DeskHost::addChunkReaders(baseLib::ChunkReader& _reader)
	{
		_reader.add("NATV", 1, [this](baseLib::BinaryStream& _stream, uint32_t)
		{
			std::vector<uint8_t> content;
			_stream.read(content);
			setNativeContent(std::move(content));
		});
		// What the DAW had moved and the engine not taken yet when the project was saved (no audio ran in between).
		_reader.add("NATP", 1, [this](baseLib::BinaryStream& _stream, uint32_t)
		{
			std::vector<uint8_t> pending;
			_stream.read(pending);
			if(m_processor.hasController() && m_processor.machineFacts().kind == MachineFacts::Kind::Native)
				(void)dynamic_cast<Controller&>(m_processor.getController()).restoreAutomationSnapshot(pending);
		});
		_reader.add("MDSK", 1, [this](baseLib::BinaryStream& _stream, uint32_t)
		{
			setSetup(_stream.readString());
		});
		// An alpha project's MIDI mapping (the pluginLib translator's chunk, versions 1 and 2: the preset's JSON text first;
		// the input sources of version 2 are not used). Read only: it is imported into the setup once, never written.
		_reader.add("MDLN", 2, [this](baseLib::BinaryStream& _stream, uint32_t)
		{
			auto text = _stream.readString();
			const std::lock_guard lock(m_setupMutex);
			m_legacyMapping = std::move(text);
			m_setupVersion.fetch_add(1, std::memory_order_release);	// the session looks at the setup again
		});
		_reader.add("AUTO", 1, [this](baseLib::BinaryStream& _stream, uint32_t)
		{
			std::vector<uint8_t> snapshot;
			_stream.read(snapshot);
			// a held ROM project's values stay in it, for its machine
			if(m_processor.hasController() && m_processor.machineFacts().kind != MachineFacts::Kind::Native)
				(void)dynamic_cast<Controller&>(m_processor.getController()).restoreAutomationSnapshot(snapshot);
		});
	}

	void DeskHost::beginProjectLoad()
	{
		{
			const std::lock_guard lock(m_setupMutex);
			m_legacyMapping.clear();
		}
		setSetup({});
		setNativeContent({});
	}

	void DeskHost::clearLegacyMapping()
	{
		const std::lock_guard lock(m_setupMutex);
		m_legacyMapping.clear();
	}

	std::string DeskHost::legacyMapping() const
	{
		const std::lock_guard lock(m_setupMutex);
		return m_legacyMapping;
	}

	std::string DeskHost::setup() const
	{
		const std::lock_guard lock(m_setupMutex);
		return m_setup;
	}

	void DeskHost::setSetup(std::string _json)
	{
		const std::lock_guard lock(m_setupMutex);
		m_setup = std::move(_json);
		// The session picks it up on the message thread, whichever thread set it.
		m_setupVersion.fetch_add(1, std::memory_order_release);
	}
}

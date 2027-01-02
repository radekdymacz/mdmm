#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>
#include <mutex>

#include "bypassBuffer.h"
#include "controller.h"
#include "midiLearnTranslator.h"
#include "externalMidi.h"
#include "midiports.h"
#include "programChangeRouter.h"

#include "synthLib/midiRoutingMatrix.h"
#include "synthLib/plugin.h"

namespace baseLib
{
	class BinaryStream;
	class ChunkReader;
}

namespace synthLib
{
	struct DeviceCreateParams;
	class Plugin;
	struct SMidiEvent;
}

namespace pluginLib
{
	class Processor : public juce::AudioProcessor, private juce::AsyncUpdater
	{
	public:
		struct BinaryDataRef
		{
			uint32_t listSize = 0;
			const char** originalFileNames = nullptr;
			const char** namedResourceList = nullptr;
			const char* (*getNamedResourceFunc)(const char*, int&) = nullptr;
		};

		struct Properties
		{
			const std::string name;
			const std::string vendor;
			const bool isSynth;
			const bool wantsMidiInput;
			const bool producesMidiOut;
			const bool isMidiEffect;
			const std::string plugin4CC;
			const std::string lv2Uri;
			BinaryDataRef binaryData;
			const std::string dataFolderName{};
			// Optional device-channel offsets for each physical JUCE bus. Products
			// with independently enabled buses must provide these explicitly because
			// JUCE flattens disabled buses out of the processBlock buffer.
			const std::vector<size_t> logicalInputBusOffsets{};
			const std::vector<size_t> logicalOutputBusOffsets{};
			// Optional name of the config file in the config folder (empty: "<product name>.xml"), for a
			// product that must not share its settings with another build of the same data folder.
			const std::string configFileName{};
		};

		Processor(const BusesProperties& _busesProperties, Properties _properties);
		~Processor() override;

		void addMidiEvent(const synthLib::SMidiEvent& _ev);
		bool tryAddRealtimeMidiEvent(const synthLib::SMidiEvent& _ev);
		// Several legacy controllers batch preset parameter updates and then ask the
		// wrapper to republish the finished program in one host-visible operation.
		void notifyHostOfProgramChange();

		void handleIncomingMidiMessage(juce::MidiInput* _source, const juce::MidiMessage& _message);

	    Controller& getController();
		bool isPluginValid() { return getPlugin().isValid(); }

		synthLib::Plugin& getPlugin();

		ProgramChangeRouter& getProgramChangeRouter() { return m_programChangeRouter; }

		virtual synthLib::Device* createDevice() = 0;
		synthLib::Device* createDevice(DeviceType _type);

		bool hasController() const
		{
			return m_controller.get();
		}

		virtual bool setLatencyBlocks(uint32_t _blocks);
		virtual void updateLatencySamples();

		virtual void saveCustomData(std::vector<uint8_t>& _targetBuffer);
		virtual void saveChunkData(baseLib::BinaryStream& s);
		// The part of saveChunkData that is the plug-in's own and not the machine's: the gain, the sample rate conversion,
		// the MIDI ports and routes, the program's name
		void saveSettingsChunks(baseLib::BinaryStream& s);
		virtual bool loadCustomData(const std::vector<uint8_t>& _sourceBuffer);
		virtual void loadChunkData(baseLib::ChunkReader& _cr);

		void readGain(baseLib::BinaryStream& _s);

		// The output gain on every output (I-021: the editors' volume in the LCD). A change is ramped across the block,
		// from the gain the previous block ended on to the one set now, so moving it (the page's volume, the
		// standalone's fade on quit) never steps. Audio thread.
		template<size_t N> void applyOutputGain(std::array<float*, N>& _buffers, const size_t _numSamples)
		{
			if(!_numSamples)
				return;
			// HW MIDI: the real machine is heard, not the built-in one behind the editor
			const float target = m_externalMidi.isOn() ? 0.0f : getOutputGain();
			const float from = m_appliedOutputGain;
			m_appliedOutputGain = target;
			if(from == target)
			{
				applyGain(_buffers, _numSamples, target);
				return;
			}
			applyGainRamp(_buffers, _numSamples, from, target);
		}

		// _from to _to in equal steps, the last sample at _to
		template<size_t N> static void applyGainRamp(std::array<float*, N>& _buffers, const size_t _numSamples, const float _from, const float _to)
		{
			const float step = (_to - _from) / static_cast<float>(_numSamples);
			for(float* buf : _buffers)
			{
				if(!buf)
					continue;
				for(size_t i = 0; i < _numSamples; ++i)
					buf[i] *= i + 1 == _numSamples ? _to : _from + step * static_cast<float>(i + 1);
			}
		}

		template<size_t N> static void applyGain(std::array<float*, N>& _buffers, const size_t _numSamples, const float _gain)
		{
			if(_gain == 1.0f)
				return;

			if(!_numSamples)
				return;

			for (float* buf : _buffers)
			{
				if (buf)
				{
					for (size_t i = 0; i < _numSamples; ++i)
						buf[i] *= _gain;
				}
			}
		}
		
		float getOutputGain() const
		{
			return m_outputGain.load(std::memory_order_relaxed);
		}
		void setOutputGain(const float _gain)
		{
			m_outputGain.store(_gain, std::memory_order_relaxed);
		}
		
		bool setDspClockPercent(uint32_t _percent = 100);
		uint32_t getDspClockPercent() const;
		uint64_t getDspClockHz() const;
		bool canModifyDspClock() const;

		bool setPreferredDeviceSamplerate(float _samplerate);
		float getPreferredDeviceSamplerate() const;
		std::vector<float> getDeviceSupportedSamplerates() const;
		std::vector<float> getDevicePreferredSamplerates() const;

		void setResamplerMode(synthLib::Resampler::Mode _mode);
		synthLib::Resampler::Mode getResamplerMode() const { return m_resamplerMode; }

		float getHostSamplerate() const { return m_hostSamplerate; }
		// Arbitrary-size host SysEx uses dynamically sized storage on the audio
		// callback. This counter makes that exceptional, non-RT-safe path observable;
		// channel messages remain part of the allocation-free prepared path.
		uint64_t getRealtimeMidiAllocationFallbackCount() const
		{
			return m_realtimeMidiAllocationFallbackCount.load();
		}

		const Properties& getProperties() const { return m_properties; }

		virtual void processBpm(float _bpm) {}
		// A hook: a transport of the processor's own in place of the host's for this block (audio thread; the editors'
		// standalone apps with Ableton Link on, mdLinkClock.h). True: _bpm, _ppq (at the block's first sample) and
		// _playing are set. _hostTimeNs: the driver's time stamp of the block, 0 when the host gives none.
		virtual bool ownTransport(int /*_frames*/, uint64_t /*_hostTimeNs*/, double& /*_bpm*/, double& /*_ppq*/, bool& /*_playing*/) { return false; }
		// A hook: every audio callback the host makes, as it starts (audio thread; _bypassed: processBlockBypassed).
		virtual void processBlockStarted(int /*_frames*/, bool /*_bypassed*/) {}
		// A hook: processBlock (not the bypassed one) is about to return (audio thread; I-018, the editors' CPU meter).
		virtual void processBlockEnded(int /*_frames*/) {}
		// A hook: processBlock's outputs after the output gain (audio thread; I-021, the editors' output meter). Null
		// pointers are outputs the host did not enable.
		virtual void processBlockOutput(const synthLib::TAudioOutputs& /*_outputs*/, size_t /*_frames*/) {}
		// A hook: a MIDI message from outside (the host's MIDI in or a physical port) as addMidiEvent takes it, before it
		// is routed (audio thread for the host's, the MIDI thread for a port's; 0.6, the editors' midiIn message).
		virtual void midiInReceived(const synthLib::SMidiEvent& /*_ev*/) {}
		// A hook: the MIDI inputs changed (a port opened, closed or switched; message thread), so a note held on the old
		// input will get no note off (0.6, the editors' held notes).
		virtual void midiInputsChanged() {}

		// 0.8 (WP3, the MIDI monitor): where a message went through the processor. A hook, audio thread;
		// it must not allocate or wait. What comes in from outside is midiInReceived's.
		enum class MidiTraffic : uint8_t
		{
			ToFirmware,		// into the device's MIDI input (the routing allowed it)
			FromMachine,	// out of the device, before the routing
			ToHost			// into the host's MIDI out (the routing allowed it)
		};
		virtual void midiTraffic(MidiTraffic /*_where*/, const synthLib::SMidiEvent& /*_ev*/) {}

		// A hook: MIDI from outside (any source but the device) before it is routed, from addMidiEvent on whichever
		// thread called it. True: consumed (MIDI Learn took it); it does not reach the firmware, the program change
		// router or the ports. Default: the pluginLib MIDI learn translator (none: nothing is consumed). 0.8 (MIDI Learn
		// L1, doc/midilearn/DESIGN-learn-0.8.md): the editors put their realtime router here for the host's MIDI.
		virtual bool consumeMidiIn(const synthLib::SMidiEvent& _ev);

		bool rebootDevice();

		auto& getMidiPorts() { return m_midiPorts; }
		ExternalMidi& getExternalMidi() { return m_externalMidi; }

		static std::optional<std::pair<const char*, uint32_t>> findResource(const BinaryDataRef& _binaryData, const std::string& _filename);
		std::optional<std::pair<const char*, uint32_t>> findResource(const std::string& _filename) const;

		std::string getDataFolder(bool _useFxFolder = false) const;
		std::string getPublicRomFolder() const;
		std::string getConfigFolder(bool _useFxFolder = false) const;
		std::string getPatchManagerDataFolder(bool _useFxFolder = false) const;
		std::string getConfigFile(bool _useFxFolder = false) const;
		std::string getProductName(bool _useFxName = false) const;

		void setDeviceType(DeviceType _type, bool _forceChange = false);

		auto getDeviceType() const { return m_deviceType; }

		const synthLib::MidiRoutingMatrix& getMidiRoutingMatrix() const { return m_midiRoutingMatrix; }
		synthLib::MidiRoutingMatrix& getMidiRoutingMatrix() { return m_midiRoutingMatrix; }

		// Null when the plug-in runs without MIDI learn (usesMidiLearn) and before the controller exists.
		MidiLearnTranslator* getMidiLearnTranslator() { return m_midiLearnTranslator.get(); }
		// False: no MIDI learn translator is made, so incoming MIDI never runs through the learn code (which is not
		// thread-safe) and no learn preset is loaded, applied or saved. Read once, when the controller is made.
		virtual bool usesMidiLearn() const { return true; }

		std::string getMidiLearnFolder() const;
		void saveDefaultMidiLearnPreset();
		void loadDefaultMidiLearnPreset();

	protected:
		void destroyController();
		void handleAsyncUpdate() override;

	private:
		// into the device if the routing lets the message through (and the MIDI monitor's hook, midiTraffic)
		void midiToFirmware(const synthLib::SMidiEvent& _ev, bool _realtimeInsert);
		void prepareToPlay(double sampleRate, int maximumExpectedSamplesPerBlock) override;
		void releaseResources() override;

		//==============================================================================
		bool isBusesLayoutSupported(const BusesLayout&) const override;
	protected:	// mdJucePlugin's processor keeps the project while there is no ROM (doc/modern-ux/UPSTREAM.md)
	    void getStateInformation (juce::MemoryBlock& destData) override;
	    void setStateInformation (const void* _data, int _sizeInBytes) override;
	private:
	    void getCurrentProgramStateInformation (juce::MemoryBlock& destData) override;
	    void setCurrentProgramStateInformation (const void* data, int sizeInBytes) override;
		const juce::String getName() const override;
		bool acceptsMidi() const override;
		bool producesMidi() const override;
		bool isMidiEffect() const override;
		void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) override;
		void processBlockBypassed(juce::AudioBuffer<float>& _buffer, juce::MidiBuffer& _midiMessages) override;
		void numChannelsChanged() override;

#if !SYNTHLIB_DEMO_MODE
		void setState(const void *_data, size_t _sizeInBytes);
#endif

	    //==============================================================================
		int getNumPrograms() override;
		int getCurrentProgram() override;
		void setCurrentProgram(int _index) override;
		const juce::String getProgramName(int _index) override;
		void changeProgramName(int _index, const juce::String &_newName) override;

	    //==============================================================================
		double getTailLengthSeconds() const override;
		//==============================================================================
		virtual Controller *createController() = 0;

	    std::unique_ptr<Controller> m_controller{};

		synthLib::DeviceError getDeviceError() const { return m_deviceError; }

		void onDeviceInvalid(synthLib::Device* _device);

	protected:
		synthLib::DeviceError m_deviceError = synthLib::DeviceError::None;
		// The machine state a host save captures; a test replaces it to make a capture fail
		virtual bool captureMachineState(std::vector<uint8_t>& _state);
		// False while a machine runs that keeps its content in a chunk of its own: no state here is no failed save.
		virtual bool machineStateExpected() const { return true; }
		// A project's machine state put in (load): also the state a failed save falls back to
		void restoreMachineState(const std::vector<uint8_t>& _state);
		std::unique_ptr<synthLib::Device> m_device;
		std::unique_ptr<synthLib::Plugin> m_plugin;
		std::vector<synthLib::SMidiEvent> m_midiOut;

	public:
		// A device or ROM change: the kept state belonged to the machine that is gone
		void clearLastGoodMachineState();

	private:
		// saveChunkData: kept when a capture fails. Saves run on the host's thread and the message thread.
		std::mutex m_lastGoodMutex;
		std::vector<uint8_t> m_lastGoodMachineState;

		void requestLatencyUpdate();
		void recoverInvalidDevice();
		void addHostMidiFeedback(const synthLib::SMidiEvent& _event);

		const Properties m_properties;
		static_assert(std::atomic<float>::is_always_lock_free,
			"Realtime output gain publication requires lock-free float atomics");
		std::atomic<float> m_outputGain{1.0f};
		float m_appliedOutputGain = 1.0f;	// audio thread: the gain the last block ended on (applyOutputGain)
		float m_inputGain = 1.0f;
		uint32_t m_dspClockPercent = 100;
		float m_preferredDeviceSamplerate = 0.0f;
		synthLib::Resampler::Mode m_resamplerMode = synthLib::Resampler::Mode::Legacy;
		float m_hostSamplerate = 0.0f;
		MidiPorts m_midiPorts;
		ExternalMidi m_externalMidi;
		BypassBuffer m_bypassBuffer;
		DeviceType m_deviceType = DeviceType::Local;
		synthLib::MidiRoutingMatrix m_midiRoutingMatrix;
		std::string m_programName;
		std::unique_ptr<MidiLearnTranslator> m_midiLearnTranslator;
		ProgramChangeRouter m_programChangeRouter;

		// Host MIDI feedback queue (filled from parameter listeners, drained in processBlock)
		std::mutex m_hostFeedbackMutex;
		std::vector<synthLib::SMidiEvent> m_hostFeedbackQueue;
		std::atomic<bool> m_deviceRecoveryPending{false};
		std::atomic<uint64_t> m_realtimeMidiAllocationFallbackCount{0};
	};
}

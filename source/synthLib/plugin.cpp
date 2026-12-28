#include "plugin.h"
#include "sampleRateTime.h"
#include "device.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <thread>

#include "baseLib/os.h"

using namespace synthLib;

namespace
{
	uint64_t nowNanoseconds() noexcept
	{
		return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
			std::chrono::steady_clock::now().time_since_epoch()).count());
	}
}

namespace synthLib
{
	Plugin::Plugin(Device* _device, CallbackDeviceInvalid _callbackDeviceInvalid)
	: m_resampler(_device->getChannelCountIn(), _device->getChannelCountOut())
	, m_device(_device)
	, m_midiClock(*this)
	, m_extraLatencyBlocks(_device->getDefaultLatencyBlocks())
	, m_deviceSamplerate(_device->getSamplerate())
	, m_callbackDeviceInvalid(std::move(_callbackDeviceInvalid))
	{
	}

	void Plugin::addMidiEvent(const SMidiEvent& _ev)
	{
		std::lock_guard lock(m_lockAddMidiEvent);

		if(m_midiInRingBuffer.full())
		{
			const LockScope l(*this);
			const PublishOnExit publish(*this);
			// The audio thread may have drained the ring while we waited for m_lock. Popping an
			// empty Lock=false ring hands out a stale slot and corrupts the counters, so check
			// again: with both locks held nobody else pushes or pops.
			if(m_midiInRingBuffer.full())
				processMidiInEvent(m_midiInRingBuffer.pop_front(), false);
		}
		m_midiInRingBuffer.push_back(_ev);
	}

	bool Plugin::setPreferredDeviceSamplerate(const float _samplerate)
	{
		const LockScope lock(*this);
		const PublishOnExit publish(*this);

		const auto sr = m_device->getDeviceSamplerate(_samplerate, m_hostSamplerate);

		if(sr == m_deviceSamplerate)  // NOLINT(clang-diagnostic-float-equal)
			return true;

		if(!m_device->setSamplerate(sr))
			return false;

		m_deviceSamplerate = sr;
		m_resampler.setSamplerates(m_hostSamplerate, m_deviceSamplerate);

		updateDeviceLatency();
		return true;
	}

	void Plugin::setHostSamplerate(const float _hostSamplerate, const float _preferredDeviceSamplerate)
	{
		const LockScope lock(*this);
		const PublishOnExit publish(*this);

		m_deviceSamplerate = m_device->getDeviceSamplerate(_preferredDeviceSamplerate, _hostSamplerate);
		m_device->setSamplerate(m_deviceSamplerate);
		m_resampler.setSamplerates(_hostSamplerate, m_deviceSamplerate);

		m_hostSamplerate = _hostSamplerate;
		m_hostSamplerateInv = _hostSamplerate > 0 ? 1.0f / _hostSamplerate : 0.0f;

		updateDeviceLatency();
	}

	void Plugin::setResamplerMode(const Resampler::Mode _mode)
	{
		const LockScope lock(*this);
		const PublishOnExit publish(*this);
		m_resampler.setResamplerMode(_mode);
		updateDeviceLatency();
	}

	void Plugin::setHostInputActive(const bool _active)
	{
		// Called on every latency update: the audio thread's lock only for a change
		if(m_hostInputActive.load(std::memory_order_relaxed) == _active)
			return;
		const LockScope lock(*this);
		const PublishOnExit publish(*this);
		m_hostInputActive.store(_active, std::memory_order_relaxed);
		updateDeviceLatency();
	}

	void Plugin::reserveMidiEventCapacity(const size_t _capacity)
	{
		const LockScope lock(*this);
		const PublishOnExit publish(*this);
		m_midiIn.reserve(_capacity);
		m_midiOut.reserve(_capacity);
		m_resampler.reserveMidiEventCapacity(_capacity);
		m_device->reserveMidiEventCapacity(_capacity);
	}

	void Plugin::process(const TAudioInputs& _inputs, const TAudioOutputs& _outputs,
		const size_t _count, const double _bpm, const double _ppqPos,
		const bool _isPlaying, const bool _ppqKnown)
	{
		baseLib::setFlushDenormalsToZero();
		const auto instrument = m_realtimeInstrumentation.isEnabled();
		const auto processStart = instrument ? nowNanoseconds() : 0;

		TAudioInputs inputs(_inputs);
		TAudioOutputs outputs(_outputs);

		std::unique_lock lock(m_lock, std::defer_lock);
		if(instrument)
		{
			// A wait is counted only when the lock was held by another thread: timing an uncontended lock() also
			// counted the audio thread being preempted between the two clock reads (DESIGN-audio-lock.md, measured
			// 20 ms "waits" at load 75 with no holder at all)
			uint64_t waited = 0;
			const char* holderFile = nullptr;
			uint32_t holderLine = 0;
			if(!lock.try_lock())
			{
				holderFile = m_holderFile.load(std::memory_order_relaxed);
				holderLine = m_holderLine.load(std::memory_order_relaxed);
				const auto lockStart = nowNanoseconds();
				lock.lock();
				waited = nowNanoseconds() - lockStart;
				if(!holderFile)
					holderFile = "(unnamed)";
			}
			m_realtimeInstrumentation.recordSynthProcessLockWait(waited, holderFile, holderLine);
		}
		else
		{
			lock.lock();
		}
		// the facts for every reader, at the block's end (DESIGN-audio-lock.md step 2)
		const PublishOnExit publish(*this);
		if(_count > m_blockSize)
			++m_realtimeAllocationFallbackCount;

		auto* const silentInput = getSilentInputBuffer(_count);
		for(size_t i=0; i<inputs.size(); ++i)
			inputs[i] = _inputs[i] ? _inputs[i] : silentInput;

		if(!m_device->isValid())
		{
			m_callbackDeviceInvalid(m_device);
			runBlockEndJob();
			if(instrument)
				m_realtimeInstrumentation.recordSynthProcess(
					nowNanoseconds() - processStart);
			return;
		}

		for(size_t i=0; i<m_device->getChannelCountOut(); ++i)
			outputs[i] = _outputs[i] ? _outputs[i]
				: getDiscardOutputBuffer(i, _count);

		applyCommands();
		processMidiInEvents();
		processMidiClock(_bpm, _ppqPos, _isPlaying, _count, _ppqKnown);

		if(instrument)
			RealtimeInstrumentation::setCurrentDeviceContext(static_cast<uint32_t>(m_deviceSamplerate),
				static_cast<uint32_t>(m_resampler.getResamplerMode()), m_device->getDspClockPercent());
		const auto midiOutBegin = m_midiOut.size();
		const auto resamplerStart = instrument ? nowNanoseconds() : 0;
		uint64_t deviceProcessNanoseconds = 0;
		m_resampler.process(inputs, outputs, m_midiIn, m_midiOut,
			static_cast<uint32_t>(_count),
			[&](const TAudioInputs& _ins, const TAudioOutputs& _outs, size_t _c, const ResamplerInOut::TMidiVec& _midiIn, ResamplerInOut::TMidiVec& _midiOut)
			{
				const auto deviceStart = instrument ? nowNanoseconds() : 0;
				m_device->process(_ins, _outs, _c, _midiIn, _midiOut);
				if(instrument)
					deviceProcessNanoseconds += nowNanoseconds() - deviceStart;
			});
		if(instrument)
		{
			m_realtimeInstrumentation.recordResampler(
				nowNanoseconds() - resamplerStart, deviceProcessNanoseconds, _count,
				m_hostSamplerate != m_deviceSamplerate); // NOLINT(clang-diagnostic-float-equal)
		}
		for(size_t i = midiOutBegin; i < m_midiOut.size(); ++i)
			if(!m_midiOut[i].sysex.empty())
				++m_realtimeAllocationFallbackCount;

		m_midiIn.clear();
		runBlockEndJob();	// in the block's time
		if(instrument)
			m_realtimeInstrumentation.recordSynthProcess(
				nowNanoseconds() - processStart);
	}

	void Plugin::getMidiOut(std::vector<SMidiEvent>& _midiOut)
	{
		std::swap(_midiOut, m_midiOut);
		m_midiOut.clear();
	}

	bool Plugin::sendCommands(const DeviceCommand* const _commands, const size_t _count)
	{
		if(_count > m_commands.size())
			return false;
		if(!_count)
			return true;
		std::lock_guard lock(m_lockCommands);
		auto write = m_commandWrite.load(std::memory_order_relaxed);
		if(write + _count - m_commandRead.load(std::memory_order_acquire) > m_commands.size())
		{
			// Full: no block took them (the host does not run audio). Apply them here, under the lock. Lock order
			// m_lockCommands -> m_lock (plugin.h): m_lock is never held when sendCommands is called
			const LockScope deviceLock(*this);
			const PublishOnExit publish(*this);
			applyCommands();
		}
		const auto generation = m_deviceGeneration.load(std::memory_order_acquire);
		for(size_t i = 0; i < _count; ++i)
		{
			auto& slot = m_commands[(write + i) % m_commands.size()];
			slot = _commands[i];
			slot.deviceGeneration = generation;
		}
		// all at once: the audio thread applies none of them or all
		m_commandWrite.store(write + _count, std::memory_order_release);
		return true;
	}

	void Plugin::applyCommands()
	{
		const auto write = m_commandWrite.load(std::memory_order_acquire);
		auto read = m_commandRead.load(std::memory_order_relaxed);
		if(read == write)
			return;
		const auto generation = m_deviceGeneration.load(std::memory_order_relaxed);
		const bool valid = m_device && m_device->isValid();
		uint64_t dropped = 0;
		for(; read != write; ++read)
		{
			const auto& command = m_commands[read % m_commands.size()];
			if(!valid || command.deviceGeneration != generation || !m_device->applyCommand(command))
				++dropped;
		}
		m_commandRead.store(read, std::memory_order_release);
		if(dropped)
			m_droppedCommands.fetch_add(dropped, std::memory_order_relaxed);
	}

	void Plugin::runBlockEndJob()
	{
		m_blockEnds.fetch_add(1, std::memory_order_release);
		if(!m_blockEndJob.load(std::memory_order_relaxed))
			return;
		auto* const job = m_blockEndJob.exchange(nullptr, std::memory_order_acq_rel);
		if(!job)
			return;
		job->run(m_device);
		job->m_done.store(true, std::memory_order_release);
	}

	bool Plugin::runAtBlockEnd(BlockEndJob& _job, const std::chrono::milliseconds _idle, const char* const _file,
		const uint32_t _line) const
	{
		const std::lock_guard turn(m_lockBlockEndJob);
		const auto runHere = [&]
		{
			const LockScope lock(*this, _file, _line);
			const PublishOnExit publish(*this);
			_job.run(m_device);
		};
		auto ends = m_blockEnds.load(std::memory_order_acquire);
		// the last job found no blocks and none ended since: the host runs no audio, no wait for a block again
		if(ends == m_blockEndsIdle)
		{
			runHere();
			return false;
		}
		_job.m_done.store(false, std::memory_order_relaxed);
		m_blockEndJob.store(&_job, std::memory_order_release);
		auto since = std::chrono::steady_clock::now();
		for(;;)
		{
			std::this_thread::sleep_for(std::chrono::microseconds(200));
			if(_job.m_done.load(std::memory_order_acquire))
				return true;
			const auto now = std::chrono::steady_clock::now();
			// a block ended: the next one takes the job at the latest
			const auto ended = m_blockEnds.load(std::memory_order_acquire);
			if(ended != ends)
			{
				ends = ended;
				since = now;
				continue;
			}
			if(now - since < _idle)
				continue;
			// no block for _idle: take the job back and run it here, unless the audio thread took it meanwhile
			BlockEndJob* posted = &_job;
			if(m_blockEndJob.compare_exchange_strong(posted, nullptr, std::memory_order_acq_rel))
			{
				m_blockEndsIdle = ends;
				runHere();
				return false;
			}
			while(!_job.m_done.load(std::memory_order_acquire))
				std::this_thread::yield();
			return true;
		}
	}

	bool Plugin::isValid() const
	{
		return m_device->isValid();
	}

	void Plugin::setDevice(Device* _device)
	{
		if(!_device)
			return;

		// DESIGN-audio-lock.md step 1: the long parts (the old device's state, the new device's Hardware built from
		// it) run without the lock; the audio thread waits only for the swap. In the same order as before: the new
		// device's sample rate and latency, then the state, then the plug-in's audio set up for it.
		std::vector<uint8_t> deviceState;
		getState(deviceState, StateTypeGlobal);

		float deviceSamplerate = 0.0f;
		uint32_t extraLatency = 0;
		bool latencyKnown = false;
		{
			const LockScope lock(*this);
			const PublishOnExit publish(*this);
			deviceSamplerate = m_deviceSamplerate;
			latencyKnown = m_blockSize > 0 && m_hostSamplerate > 0;
			if(latencyKnown)
				extraLatency = static_cast<uint32_t>(std::min<uint64_t>(rescaleSamplesCeil(uint64_t(m_blockSize) * m_extraLatencyBlocks,
					m_hostSamplerate, _device->getSamplerate()), std::numeric_limits<uint32_t>::max()));
		}
		_device->setSamplerate(deviceSamplerate);
		if(latencyKnown)
			_device->setExtraLatencySamples(extraLatency);
#if !SYNTHLIB_DEMO_MODE
		if(!deviceState.empty())
			setStateUnshared(*_device, deviceState);
#endif

		Device* retired = nullptr;
		{
			const LockScope lock(*this);
			const PublishOnExit publish(*this);
			retired = m_device;
			m_device = _device;
			m_deviceGeneration.fetch_add(1, std::memory_order_release);

			configureDeviceAudio();

			// MIDI clock has to send the start event again, some device find it confusing and do strange things if there isn't any
			m_midiClock.restart();
		}
		delete retired;
	}

#if !SYNTHLIB_DEMO_MODE
	bool Plugin::getState(std::vector<uint8_t>& _state, StateType _type) const
	{
		// The capture begins under the lock and takes the rest a part per hold (StateCapture::captureMore), the lock
		// released between; a device replaced meanwhile begins it again on the new one.
		std::unique_ptr<Device::StateCapture> capture;
		uint64_t capturing = 0;
		for(;;)
		{
			std::unique_ptr<Device::StateCapture> retired;	// dropped after the lock is released
			const LockScope lock(*this);
			const PublishOnExit publish(*this);

			if(!m_device)
				return false;

			if(!capture || capturing != m_deviceGeneration.load(std::memory_order_relaxed))
			{
				retired = std::move(capture);
				capturing = m_deviceGeneration.load(std::memory_order_relaxed);
				capture = m_device->beginStateCapture(_type);
				if(!capture)
				{
					// _state is the caller's only when the state was made: never a header without its payload
					std::vector<uint8_t> state{g_stateVersion, static_cast<uint8_t>(_type)};
					if(!m_device->getState(state, _type))
						return false;
					_state.insert(_state.end(), state.begin(), state.end());
					return true;
				}
			}
			if(!capture->captureMore())
				break;
		}
		// The device encodes from what it captured, without the process/device lock the audio thread needs. The
		// capture may own copies of whole memories: it is destroyed here too, after the lock is released.
		std::vector<uint8_t> state{g_stateVersion, static_cast<uint8_t>(_type)};
		if(!capture->encode(state))
			return false;
		_state.insert(_state.end(), state.begin(), state.end());
		return true;
	}

	bool Plugin::setStateUnshared(Device& _device, const std::vector<uint8_t>& _state)
	{
		if(_state.empty())
			return false;
		if(_state.size() < 2 || _state[0] != g_stateVersion)
			return _device.setStateFromUnknownCustomData(_state);
		const auto stateType = static_cast<StateType>(_state[1]);
		const std::vector<uint8_t> state(_state.begin() + 2, _state.end());
		if(!_device.supportsStateTransactions())
			return _device.setState(state, stateType);
		auto transaction = _device.beginStateTransaction(std::make_shared<const std::vector<uint8_t>>(state), stateType);
		if(!transaction)
			return false;
		const auto preparationSucceeded = transaction->prepare();
		return _device.finishStateTransaction(*transaction) && preparationSucceeded;
	}

	bool Plugin::setState(const std::vector<uint8_t>& _state) const
	{
		if(_state.empty())
			return false;

		if(_state.size() < 2)
		{
			const LockScope lock(*this);
			const PublishOnExit publish(*this);
			return m_device && m_device->setStateFromUnknownCustomData(_state);
		}

		const auto version = _state[0];

		if(version != g_stateVersion)
		{
			const LockScope lock(*this);
			const PublishOnExit publish(*this);
			return m_device && m_device->setStateFromUnknownCustomData(_state);
		}

		const auto stateType = static_cast<StateType>(_state[1]);

		auto state = _state;
		state.erase(state.begin(), state.begin() + 2);
		auto transactionState =
			std::make_shared<const std::vector<uint8_t>>(std::move(state));

		Device* transactionDevice = nullptr;
		std::unique_ptr<Device::StateTransaction> transaction;
		{
			const LockScope lock(*this);
			const PublishOnExit publish(*this);
			if(!m_device)
				return false;
			if(!m_device->supportsStateTransactions())
				return m_device->setState(*transactionState, stateType);
			transactionDevice = m_device;
			transaction = m_device->beginStateTransaction(
				std::move(transactionState), stateType);
		}
		if(!transaction)
			return false;

		const auto preparationSucceeded = transaction->prepare();
		bool finished = false;
		{
			const LockScope lock(*this);
			const PublishOnExit publish(*this);
			if(m_device == transactionDevice)
				finished = m_device->finishStateTransaction(*transaction);
		}
		// The transaction may own a replaced Device implementation. Its destructor
		// deliberately runs after the process/device lock has been released.
		return preparationSucceeded && finished;
	}
#endif
	void Plugin::insertMidiEvent(const SMidiEvent& _ev)
	{
		if(m_midiIn.empty() || m_midiIn.back().offset <= _ev.offset)
		{
			m_midiIn.push_back(_ev);
			return;
		}

		for (auto it = m_midiIn.begin(); it != m_midiIn.end(); ++it)
		{
			if (it->offset > _ev.offset)
			{
				m_midiIn.insert(it, _ev);
				return;
			}
		}

		m_midiIn.push_back(_ev);
	}

	bool Plugin::setLatencyBlocks(uint32_t _latencyBlocks)
	{
		const LockScope lock(*this);
		const PublishOnExit publish(*this);

		if(m_extraLatencyBlocks == _latencyBlocks)
			return false;

		m_extraLatencyBlocks = _latencyBlocks;
		updateDeviceLatency();
		return true;
	}

	void Plugin::processMidiClock(const double _bpm, const double _ppqPos, const bool _isPlaying, const size_t _sampleCount, const bool _ppqKnown)
	{
		const bool on = m_hostClockOn.load(std::memory_order_acquire);
		if(on && !m_hostClockWas)
			m_midiClock.restart();
		m_hostClockWas = on;
		if(on)
			m_midiClock.process(_bpm, _ppqPos, _isPlaying, _sampleCount, _ppqKnown);
		m_hostTransportPlaying.store(on && _isPlaying, std::memory_order_release);
	}

	float* Plugin::getSilentInputBuffer(const size_t _minimumSize)
	{
		if(m_silentInputBuffer.size() < _minimumSize)
			m_silentInputBuffer.resize(_minimumSize);
		std::fill_n(m_silentInputBuffer.data(), _minimumSize, 0.0f);
		return m_silentInputBuffer.data();
	}

	float* Plugin::getDiscardOutputBuffer(const size_t _channel,
		const size_t _minimumSize)
	{
		auto& buffer = m_discardOutputBuffers[_channel];
		if(buffer.size() < _minimumSize)
			buffer.resize(_minimumSize);
		return buffer.data();
	}

	void Plugin::configureDeviceAudio()
	{
		m_device->setSamplerate(m_deviceSamplerate);
		m_resampler.reconfigure(m_device->getChannelCountIn(),
			m_device->getChannelCountOut(), m_hostSamplerate, m_deviceSamplerate);
		for(size_t channel = 0; channel < m_device->getChannelCountOut(); ++channel)
			m_discardOutputBuffers[channel].resize(m_blockSize);
		updateDeviceLatency();
	}

	void Plugin::updateDeviceLatency()
	{
		if(m_blockSize <= 0 || m_hostSamplerate <= 0)
			return;

		const auto latency = rescaleSamplesCeil(uint64_t(m_blockSize) * m_extraLatencyBlocks,
			m_hostSamplerate, m_device->getSamplerate());
		m_device->setExtraLatencySamples(static_cast<uint32_t>(std::min<uint64_t>(latency,
			std::numeric_limits<uint32_t>::max())));
		m_deviceExtraLatencyHost = static_cast<uint32_t>(rescaleSamplesCeil(
			m_device->getExtraLatencySamples(), m_device->getSamplerate(), m_hostSamplerate));

		m_deviceLatencyMidiToOutput = static_cast<uint32_t>(rescaleSamplesCeil(
			m_device->getInternalLatencyMidiToOutput(), m_device->getSamplerate(), m_hostSamplerate));
		m_deviceLatencyInputToOutput = static_cast<uint32_t>(rescaleSamplesCeil(
			m_device->getInternalLatencyInputToOutput(), m_device->getSamplerate(), m_hostSamplerate));

		// Audio input takes longer than MIDI (the input resampler's filter, the device's input queue). The host is told
		// the longer one, so without this delay notes are early by the difference.
		const auto input = m_deviceLatencyInputToOutput + m_resampler.getInputLatency();
		m_midiDelay = m_hostInputActive.load(std::memory_order_relaxed) && m_device->getChannelCountIn() > 0
			&& input > m_deviceLatencyMidiToOutput ? input - m_deviceLatencyMidiToOutput : 0;
		m_resampler.setMidiDelay(m_midiDelay);
	}

	void Plugin::processMidiInEvents()
	{
		while (!m_midiInRingBuffer.empty())
		{
			const auto ev = m_midiInRingBuffer.pop_front();

			processMidiInEvent(ev, true);
		}
	}

	void Plugin::processMidiInEvent(const SMidiEvent& _ev, const bool _realtime)
	{
		// sysex might be sent in multiple chunks. Happens if coming from hardware
		if (!_ev.sysex.empty())
		{
			if(_realtime)
				++m_realtimeAllocationFallbackCount;
			const bool isComplete = _ev.sysex.front() == M_STARTOFSYSEX && _ev.sysex.back() == M_ENDOFSYSEX;

			if (isComplete)
			{
				m_midiIn.push_back(_ev);
				return;
			}

			const bool isStart = _ev.sysex.front() == M_STARTOFSYSEX && _ev.sysex.back() != M_ENDOFSYSEX;
			const bool isEnd = _ev.sysex.front() != M_STARTOFSYSEX && _ev.sysex.back() == M_ENDOFSYSEX;

			if (isStart)
			{
				m_pendingSysexInput = _ev;
				return;
			}

			if (!m_pendingSysexInput.sysex.empty())
			{
				m_pendingSysexInput.sysex.insert(m_pendingSysexInput.sysex.end(), _ev.sysex.begin(), _ev.sysex.end());

				if (isEnd)
				{
					m_midiIn.push_back(m_pendingSysexInput);
					m_pendingSysexInput.sysex.clear();
				}
			}

			// The chunk is folded into m_pendingSysexInput (and the whole message pushed if this was its
			// last piece); pushing the raw fragment too gave the device headless slices of the dump. A
			// fragment with no start before it is dropped the same way. (Upstream 0f1aeed14.)
			return;
		}

		m_midiIn.push_back(_ev);
	}

	void Plugin::setBlockSize(const uint32_t _blockSize)
	{
		const LockScope lock(*this);
		const PublishOnExit publish(*this);
		m_blockSize = _blockSize;
		m_silentInputBuffer.resize(_blockSize);
		for(size_t channel = 0; channel < m_device->getChannelCountOut(); ++channel)
			m_discardOutputBuffers[channel].resize(_blockSize);
		m_resampler.prepare(_blockSize);
		updateDeviceLatency();
	}

	void Plugin::setFactsCallback(FactsCallback _callback)
	{
		const LockScope lock(*this);
		const PublishOnExit publish(*this);
		m_factsCallback = std::move(_callback);
	}

	void Plugin::publishFacts() const
	{
		m_latencyMidiToOutput.store(m_deviceExtraLatencyHost + m_deviceLatencyMidiToOutput + m_midiDelay
			+ m_resampler.getOutputLatency(), std::memory_order_release);
		m_latencyInputToOutput.store(m_deviceExtraLatencyHost + m_deviceLatencyInputToOutput
			+ m_resampler.getOutputLatency() + m_resampler.getInputLatency(), std::memory_order_release);
		if(m_factsCallback)
			m_factsCallback(m_device);
	}
}

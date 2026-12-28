#include "fnaSequencer.h"

#include <algorithm>
#include <cmath>

namespace fna
{
	void Sequencer::prepare(const double _sampleRate, const size_t _trackCount)
	{
		m_trackCount = validTrackCount(_trackCount) ? _trackCount : trackGroupSize;
		m_sampleRate = std::max(8000.0, _sampleRate);
		m_nextStepFrame = 0.0;
		m_tempo = 120.0f;
		m_swingPercent = 50.0f;
		m_playing = false;
		m_swingOffbeat = false;
		m_randomState = 0x7f4a7c15u;
		m_deferredEventCount = 0;
		m_fill = false;
		m_condResult = {};
		for(auto& set : m_sets) set.reset();
		m_active = m_editing = 0;
		clearPlayers();   // Core C4s: a prepared sequencer has no Players (every track plays its own steps)
		prepareMd();
	}

	void Sequencer::setPatternLength(const size_t _track, const size_t _length)
	{
		if(_track >= m_trackCount)
			return;
		auto& pattern = editPat(_track);
		pattern.length = std::clamp(_length, size_t{1}, maximumPatternSteps);
		pattern.position %= pattern.length;
	}

	void Sequencer::setStep(const size_t _track, const size_t _step, const bool _enabled)
	{
		if(_track >= m_trackCount || _step >= maximumPatternSteps)
			return;
		editPat(_track).steps[_step].enabled = _enabled;
	}

	void Sequencer::setStepProbability(const size_t _track, const size_t _step, const float _probability)
	{
		if(_track >= m_trackCount || _step >= maximumPatternSteps)
			return;
		editPat(_track).steps[_step].probability = std::clamp(_probability, 0.0f, 1.0f);
	}

	void Sequencer::setStepVelocity(const size_t _track, const size_t _step, const float _velocity)
	{
		if(_track >= m_trackCount || _step >= maximumPatternSteps)
			return;
		editPat(_track).steps[_step].velocity = std::clamp(_velocity, 0.0f, 1.5f);
	}

	void Sequencer::setStepMicroTiming(const size_t _track, const size_t _step, const int32_t _offsetFrames)
	{
		if(_track >= m_trackCount || _step >= maximumPatternSteps)
			return;
		auto& step = editPat(_track).steps[_step];
		const bool wasEarly = step.microTimingFrames < 0 || step.graceCount > 0;
		step.microTimingFrames = std::clamp(_offsetFrames, -maximumMicroTimingFrames, maximumMicroTimingFrames);
		const bool early = step.microTimingFrames < 0 || step.graceCount > 0;
		auto& negative = editSet().negativeSteps;
		if(wasEarly && !early) --negative;
		else if(!wasEarly && early) ++negative;
	}

	void Sequencer::setStepGrace(const size_t _track, const size_t _step, const uint32_t _count, const int32_t _gapFrames, const uint32_t _velocityPercent)
	{
		if(_track >= m_trackCount || _step >= maximumPatternSteps)
			return;
		auto& step = editPat(_track).steps[_step];
		const bool wasEarly = step.microTimingFrames < 0 || step.graceCount > 0;
		step.graceCount = static_cast<uint8_t>(std::min<uint32_t>(_count, maximumGraceCount));
		step.graceGap = static_cast<int16_t>(std::clamp<int32_t>(_gapFrames, 1, maximumGraceGapFrames));
		step.graceVelocity = static_cast<uint8_t>(std::clamp<uint32_t>(_velocityPercent, 5, 100));
		const bool early = step.microTimingFrames < 0 || step.graceCount > 0;
		auto& negative = editSet().negativeSteps;
		if(wasEarly && !early) --negative;
		else if(!wasEarly && early) ++negative;
	}

	void Sequencer::setNoteTuning(const size_t _note, const float _cents)
	{
		if(_note < m_noteCents.size()) m_noteCents[_note] = std::isfinite(_cents) ? std::clamp(_cents, -8000.0f, 8000.0f) : 0.0f;
	}

	void Sequencer::setTrackSpeed(const size_t _track, const uint32_t _speed)
	{
		if(_track >= m_trackCount)
			return;
		editPat(_track).speed = static_cast<uint8_t>(std::min<uint32_t>(_speed, maximumTrackSpeed));
	}

	void Sequencer::setStepRatchet(const size_t _track, const size_t _step, const uint32_t _count, const uint32_t _rate,
		const int32_t _curve)
	{
		if(_track >= m_trackCount || _step >= maximumPatternSteps)
			return;
		auto& step = editPat(_track).steps[_step];
		step.retriggerCount = static_cast<uint8_t>(std::clamp<uint32_t>(_count, 1, maximumRatchetCount));
		step.ratchetRate = static_cast<uint8_t>(std::min<uint32_t>(_rate, maximumRatchetRate));
		step.ratchetCurve = static_cast<int8_t>(std::clamp<int32_t>(_curve, -maximumRatchetCurve, maximumRatchetCurve));
	}

	void Sequencer::setStepRatchetShape(const size_t _track, const size_t _step, const uint32_t _rate, const int32_t _curve)
	{
		if(_track >= m_trackCount || _step >= maximumPatternSteps)
			return;
		setStepRatchet(_track, _step, editPat(_track).steps[_step].retriggerCount, _rate, _curve);
	}

	bool Sequencer::setStepCondition(const size_t _track, const size_t _step, const TrigCondition _kind, const uint32_t _a,
		const uint32_t _b)
	{
		if(_track >= m_trackCount || _step >= maximumPatternSteps || unsigned(_kind) >= trigConditionCount)
			return false;
		const bool cycle = _kind == TrigCondition::Cycle || _kind == TrigCondition::NotCycle;
		if(cycle && (_b < 2 || _b > maximumCycleLength || _a < 1 || _a > _b))
			return false;
		auto& step = editPat(_track).steps[_step];
		step.condition = _kind;
		step.conditionA = cycle ? uint8_t(_a) : uint8_t(1);
		step.conditionB = cycle ? uint8_t(_b) : uint8_t(2);
		return true;
	}

	void Sequencer::clearStepTrigs(const size_t _track)
	{
		if(_track >= m_trackCount)
			return;
		auto& set = editSet();
		for(auto& step : editPat(_track).steps)
		{
			if(step.microTimingFrames < 0 || step.graceCount > 0) --set.negativeSteps;
			step.graceCount = 0;
			step.graceGap = 0;
			step.graceVelocity = 60;
			step.probability = 1.0f;
			step.velocity = 1.0f;
			step.microTimingFrames = 0;
			step.retriggerCount = 1;
			step.ratchetRate = 0;
			step.ratchetCurve = 0;
			step.condition = TrigCondition::None;
			step.conditionA = 1;
			step.conditionB = 2;
			step.trigMask = 7;
		}
	}

	// Whether a step with a condition plays now. Reads and writes the PRE / NEI state; a plain trig does neither.
	bool Sequencer::conditionPasses(const size_t _track, const Pattern::Step& _step)
	{
		if(_step.condition == TrigCondition::None)
			return true;
		const auto& pattern = pat(_track);
		bool result = true;
		switch(_step.condition)
		{
		case TrigCondition::Fill: result = m_fill; break;
		case TrigCondition::NotFill: result = !m_fill; break;
		case TrigCondition::Pre: result = m_condResult[_track]; break;
		case TrigCondition::NotPre: result = !m_condResult[_track]; break;
		case TrigCondition::Nei: result = _track > 0 && m_condResult[_track - 1]; break;
		case TrigCondition::NotNei: result = !(_track > 0 && m_condResult[_track - 1]); break;
		case TrigCondition::First: result = pattern.cycle == 0; break;
		case TrigCondition::NotFirst: result = pattern.cycle != 0; break;
		case TrigCondition::Cycle: result = (pattern.cycle % _step.conditionB) + 1 == _step.conditionA; break;
		case TrigCondition::NotCycle: result = (pattern.cycle % _step.conditionB) + 1 != _step.conditionA; break;
		case TrigCondition::None: break;
		}
		m_condResult[_track] = result;
		return result;
	}

	// The next step of a track's pattern; a wrap to the first step starts a new cycle.
	void Sequencer::advancePosition(Pattern& _pattern)
	{
		_pattern.position = (_pattern.position + 1) % _pattern.length;
		if(_pattern.position == 0) ++_pattern.cycle;
	}

	void Sequencer::setStepRetriggerCount(const size_t _track, const size_t _step, const uint32_t _count)
	{
		if(_track >= m_trackCount || _step >= maximumPatternSteps)
			return;
		editPat(_track).steps[_step].retriggerCount = static_cast<uint8_t>(std::clamp<uint32_t>(_count, 1, 8));
	}

	bool Sequencer::setStepLock(const size_t _track, const size_t _step, const LockParameter _parameter,
		const float _value, const bool _active, const uint8_t _layer)
	{
		if(_track >= m_trackCount || _step >= maximumPatternSteps || _layer >= 4 ||
           (static_cast<unsigned>(_parameter) > static_cast<unsigned>(LockParameter::PerfCrossfader) && !isMdControlLockParameter(_parameter) && !isNodeLockParameter(_parameter)) ||
           !std::isfinite(_value) || (isRawGndLockParameter(_parameter) && !validRawGndKnobValue(_value)))
			return false;
		auto& locks = editPat(_track).steps[_step].locks;
		auto slot = std::find_if(locks.begin(), locks.end(), [_parameter, _layer](const Pattern::Lock& _lock)
		{
			return _lock.active && _lock.parameter == _parameter && _lock.layer == _layer;
		});
		if(!_active)
		{
			if(slot != locks.end())
				slot->active = false;
			return true;
		}
		if(slot == locks.end())
			slot = std::find_if(locks.begin(), locks.end(), [](const Pattern::Lock& _lock) { return !_lock.active; });
		if(slot == locks.end()) return false;
		*slot = {_parameter, true, _layer, _value};
		return true;
	}

	void Sequencer::clearStepLocks(const size_t _track)
	{
		if(_track >= m_trackCount)
			return;
		for(auto& step : editPat(_track).steps)
			for(auto& lock : step.locks)
				lock.active = false;
	}

	void Sequencer::setMmArp(const size_t _track, const MmArp& _arp)
	{
		if(_track >= m_trackCount) return;
		auto arp = _arp;
		arp.mode = std::min<uint8_t>(arp.mode, 3); arp.play = std::min<uint8_t>(arp.play, 4); arp.range = std::min<uint8_t>(arp.range, 8);
		arp.ojmp = std::min<uint8_t>(arp.ojmp, 15); arp.speed = std::min<uint8_t>(arp.speed, 95); arp.trigs &= 7;
		arp.length = std::clamp<uint8_t>(arp.length, 1, 16);
		for(auto& step : arp.steps) if(step != 0xff) step = uint8_t(std::clamp(int(step), 0x40 - 24, 0x40 + 24));
		editPat(_track).arp = arp;
		editPat(_track).mm = true;
	}

	void Sequencer::setMmTranspose(const size_t _track, const int _semitones, const uint8_t _scale, const uint8_t _key)
	{
		if(_track >= m_trackCount) return;
		auto& pattern = editPat(_track);
		pattern.transpose = int8_t(std::clamp(_semitones, -64, 63));
		pattern.scale = std::min<uint8_t>(_scale, 3);
		pattern.key = uint8_t(_key % 12);
		pattern.mm = true;
	}

	void Sequencer::setMmPatternTranspose(const int _semitones) { editSet().patternTranspose = int8_t(std::clamp(_semitones, -64, 63)); }

	void Sequencer::setSwing(const float _percent)
	{
		if(!std::isfinite(_percent)) return;   // NaN would pass std::clamp and poison the swing maths
		m_swingPercent = std::clamp(_percent, 50.0f, 80.0f);
		// Machinedrum mode: the percentage is the swing amount of the pattern (60 % = 0.2 of a step), unless a host sets the amount.
		if(m_swingFromPercent)
		{
			const auto amount = uint16_t(std::lround((double(m_swingPercent) - 50.0) / 50.0 * double(swingScale)));
			for(auto& set : m_sets) set.swingAmount = amount;
		}
	}

	void Sequencer::setTransport(const bool _playing, const float _tempo, const uint64_t _currentFrame)
	{
		m_tempo = std::clamp(_tempo, 20.0f, 300.0f);
		if(m_mdMode) { transportMd(_playing, m_tempo, _currentFrame); return; }
		if(_playing && !m_playing)
		{
			m_nextStepFrame = static_cast<double>(_currentFrame);
			m_deferredEventCount = 0;
			m_swingOffbeat = false;
			for(auto& pattern : active())
				{ pattern.position = 0; pattern.cycle = 0; }
			m_condResult = {};
		}
		if(!_playing)
			m_deferredEventCount = 0;
		m_playing = _playing;
	}

	void Sequencer::setTransportAt(const float _tempo, const uint64_t _currentFrame, const double _positionSteps)
	{
		m_tempo = std::clamp(_tempo, 20.0f, 300.0f);
		if(m_mdMode) { transportAtMd(m_tempo, _currentFrame, _positionSteps); return; }
		constexpr double maximumSteps = 1.0e12;
		constexpr double alignedTolerance = 1.0e-6;
		auto position = std::isfinite(_positionSteps) ? std::clamp(_positionSteps, 0.0, maximumSteps) : 0.0;
		auto whole = std::floor(position);
		auto fraction = position - whole;
		if(fraction < alignedTolerance)
			fraction = 0.0;
		else if(fraction > 1.0 - alignedTolerance)
		{
			whole += 1.0;
			fraction = 0.0;
		}
		const auto index = static_cast<uint64_t>(whole);
		m_deferredEventCount = 0;
		m_playing = true;
		// Step `index` has started (or starts exactly now when fraction == 0).
		m_swingOffbeat = (index & 1u) != 0;
		if(fraction == 0.0)
		{
			m_nextStepFrame = static_cast<double>(_currentFrame);
			m_condResult = {};
			for(auto& pattern : active())
				{ pattern.position = static_cast<size_t>(index % pattern.length); pattern.cycle = uint32_t(index / pattern.length); }
			return;
		}
		m_nextStepFrame = static_cast<double>(_currentFrame) + (1.0 - fraction) * currentStepDuration();
		m_swingOffbeat = !m_swingOffbeat;
		m_condResult = {};
		for(auto& pattern : active())
			{ pattern.position = static_cast<size_t>((index + 1) % pattern.length); pattern.cycle = uint32_t((index + 1) / pattern.length); }
	}

	size_t Sequencer::appendEvents(const uint64_t _startFrame, const uint64_t _endFrame, Event* const _events,
		                             const size_t _capacity)
	{
		// The standard and live engines use this unchecked scheduler. std::clamp passes NaN through, so a NaN tempo or swing
		// would make the step duration NaN and the loop below would never terminate (found by the M6 soak). Non-finite
		// state is replaced by neutral values here; the checked research scheduler rejects such state instead.
		if(!std::isfinite(m_tempo)) m_tempo = 120.0f;
		if(!std::isfinite(m_swingPercent)) m_swingPercent = 50.0f;
		if(!std::isfinite(m_nextStepFrame)) m_nextStepFrame = static_cast<double>(_startFrame);
        return appendEventsInternal(_startFrame, _endFrame, _events, _capacity, nullptr);
    }

    size_t Sequencer::appendEvents(const uint64_t _startFrame, const uint64_t _endFrame, Event* const _events, const size_t _capacity, uint32_t* const _eventSteps)
    {
        m_eventSteps = _eventSteps;
        const auto count = appendEvents(_startFrame, _endFrame, _events, _capacity);
        m_eventSteps = nullptr;
        return count;
    }

    bool Sequencer::appendEventsChecked(uint64_t start, uint64_t end, Event* events,
                                       size_t capacity, size_t& count)
    {
        // Keep signed conversion, lookahead and all rounded event arithmetic far
        // below int64 limits; legacy setters remain unchanged for existing modes.
        if(end < start || end > maximumCheckedFrame || (end > start && (!events || !capacity)) ||
           !std::isfinite(m_sampleRate) || m_sampleRate < 8000 || m_sampleRate > 192000 ||
           !std::isfinite(m_tempo) || m_tempo < 20 || m_tempo > 300 ||
           !std::isfinite(m_swingPercent) || m_swingPercent < 50 || m_swingPercent > 80 ||
           !std::isfinite(m_nextStepFrame) || m_nextStepFrame < 0 ||
           m_nextStepFrame > double(maximumCheckedFrame) + 230400) return false;
        if(end == start) { count = 0; return true; }
        bool overflow = false;
        const auto rendered = appendEventsInternal(start, end, events, capacity, &overflow);
        if(overflow || (m_deferredEventCount && m_deferredEvents[0].frame < end)) return false;
        count = rendered;
        return true;
    }

    size_t Sequencer::appendEventsInternal(uint64_t _startFrame, uint64_t _endFrame,
                                          Event* const _events, size_t _capacity, bool* overflow)
    {
		if(m_mdMode) return appendEventsMd(_startFrame, _endFrame, _events, _capacity, overflow);
		if(!m_playing || !_events || _capacity == 0 || _endFrame <= _startFrame)
			return 0;

		size_t count = 0;
		while(count < _capacity && m_deferredEventCount > 0 && m_deferredEvents[0].frame < _endFrame)
		{
			const auto event = m_deferredEvents[0];
			for(size_t index = 1; index < m_deferredEventCount; ++index)
				m_deferredEvents[index - 1] = m_deferredEvents[index];
			--m_deferredEventCount;
			if(m_eventSteps) m_eventSteps[count] = 0;
			_events[count++] = event;
		}

		// Look ahead by the greatest legal negative microtiming offset. Without it, a hit
		// such as step 2 at -12 frames would be discovered only after its intended frame.
		while(static_cast<int64_t>(std::llround(m_nextStepFrame)) - maximumMicroTimingFrames <
		      static_cast<int64_t>(_endFrame))
		{
			const auto frame = static_cast<uint64_t>(std::llround(m_nextStepFrame));
			const auto stepDuration = currentStepDuration();
			for(size_t track = 0; track < m_trackCount; ++track)
			{
				auto& pattern = pat(track);
				const auto& step = pattern.steps[pattern.position];
				const auto absoluteStep = uint32_t(uint64_t(pattern.cycle) * pattern.length + pattern.position);
				const auto rawEventFrame = static_cast<int64_t>(frame) + step.microTimingFrames;
				const auto eventFrame = static_cast<uint64_t>(std::max<int64_t>(
					static_cast<int64_t>(_startFrame), rawEventFrame));
				if(step.enabled && conditionPasses(track, step) && (step.probability >= 1.0f || nextRandomUnit() < step.probability))
				{
					const auto append = [&](const Event& _event)
					{
						if(_event.frame < _endFrame && count < _capacity)
						{
							if(m_eventSteps) m_eventSteps[count] = absoluteStep;
							_events[count++] = _event;
						}
						else
							insertDeferredEvent(_event, overflow);
					};
					append({eventFrame, static_cast<uint8_t>(track), Event::Type::ResetTrackParameters});
					for(const auto& lock : step.locks)
						if(lock.active)
						{
							Event lockEvent{eventFrame, static_cast<uint8_t>(track), Event::Type::SetParameterLock, 1.0f, lock.parameter, lock.value};
							lockEvent.layer = lock.layer;
							append(lockEvent);
						}
					for(uint8_t grace = 0; grace < step.graceCount; ++grace)
					{
						const auto early = static_cast<int64_t>(step.graceCount - grace) * step.graceGap;
						const auto graceFrame = static_cast<uint64_t>(std::max<int64_t>(static_cast<int64_t>(_startFrame), static_cast<int64_t>(eventFrame) - early));
						append({graceFrame, static_cast<uint8_t>(track), Event::Type::Trigger, step.velocity * float(step.graceVelocity) * 0.01f});
					}
					const auto interval = stepDuration / static_cast<double>(step.ratchetRate ? step.ratchetRate : step.retriggerCount);
					for(uint8_t retrigger = 0; retrigger < step.retriggerCount; ++retrigger)
					{
						const auto retriggerFrame = eventFrame + static_cast<uint64_t>(std::llround(interval * retrigger));
						append({retriggerFrame, static_cast<uint8_t>(track), Event::Type::Trigger,
							step.ratchetCurve ? std::min(1.5f, step.velocity * ratchetScale(step.ratchetCurve, retrigger, step.retriggerCount)) : step.velocity});
					}
				}
			}

			for(auto& pattern : active())
				advancePosition(pattern);
			m_nextStepFrame += stepDuration;
			m_swingOffbeat = !m_swingOffbeat;
		}
        // Stable insertion sort uses no library scratch allocation. Equal-frame
        // reset/lock/trigger order is identical to the former stable_sort.
        for(size_t i = 1; i < count; ++i)
        {
            const auto event = _events[i];
            const auto eventStep = m_eventSteps ? m_eventSteps[i] : 0u;
            size_t j = i;
            while(j && _events[j-1].frame > event.frame)
            { _events[j] = _events[j-1]; if(m_eventSteps) m_eventSteps[j] = m_eventSteps[j-1]; --j; }
            _events[j] = event;
            if(m_eventSteps) m_eventSteps[j] = eventStep;
        }
		return count;
	}

	double Sequencer::framesPerStep() const
	{
		return m_sampleRate * 60.0 / static_cast<double>(m_tempo) / 4.0;
	}

	double Sequencer::currentStepDuration() const
	{
		const auto straight = framesPerStep();
		const auto firstHalf = straight * static_cast<double>(m_swingPercent) / 50.0;
		return m_swingOffbeat ? 2.0 * straight - firstHalf : firstHalf;
	}

	float Sequencer::nextRandomUnit()
	{
		m_randomState ^= m_randomState << 13;
		m_randomState ^= m_randomState >> 17;
		m_randomState ^= m_randomState << 5;
		return static_cast<float>(m_randomState >> 8) * (1.0f / 16777216.0f);
	}

	void Sequencer::insertDeferredEvent(const Event& _event, bool* overflow)
	{
		if(m_deferredEventCount == m_deferredEvents.size())
        { if(overflow) *overflow = true; return; }
		size_t position = m_deferredEventCount++;
		while(position > 0 && m_deferredEvents[position - 1].frame > _event.frame)
		{
			m_deferredEvents[position] = m_deferredEvents[position - 1];
			--position;
		}
		m_deferredEvents[position] = _event;
	}
}

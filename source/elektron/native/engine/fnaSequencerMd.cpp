// Machinedrum-mode scheduler of the sequencer (docs/SEQUENCER.md (Machinedrum sequencer in the live engine)). Independent implementation of the behavioural
// spec in that document: an integer tick clock, ticks per step, swing as a fraction of a step, accent as the mixer
// velocity word, slide as a stream of tick-synchronised target writes (the engine side), trigs serviced on a 96-frame
// lattice, a queued pattern with its cutoff, a linked-kit load, mute and unmute timing. No allocation, no locks.
#include "fnaSequencer.h"

#include <algorithm>
#include <cmath>

namespace fna
{
	uint32_t Sequencer::tempoWordForBpm(const float _bpm)
	{
		const double bpm = std::isfinite(_bpm) ? double(_bpm) : 120.0;
		const auto word = std::llround(bpm * 24.0);
		return uint32_t(std::clamp<long long>(word, minimumTempoWord, maximumTempoWord));
	}

	bool Sequencer::allTracksMm() const
	{
		if(m_trackCount == 0) return false;
		for(size_t t = 0; t < m_trackCount; ++t) if(!m_sets[m_active].patterns[t].mm) return false;
		return true;
	}

	// A Monomachine track's mute is decided at the service of the record: a CC that reached the sequencer before it suppresses it
	// (trig, NOTE OFF, arp note, slide), whatever the step's tick was (docs/MACHINES.md (Monomachine sequencer timing (review record, audit gap 4))).
	bool Sequencer::recordMuted(const Record& _record) const
	{
		if(_record.kind == RecordKind::Tick || _record.kind == RecordKind::KitLoad) return false;
		const size_t track = _record.track;
		return isMmTrack(track) && m_control[track] == ControlKind::None && m_muted[track] && m_muteFrom[track] <= _record.slot;
	}

	void Sequencer::prepareMd()
	{
		m_swingFromPercent = true;
		m_tempoWord = 2880;
		m_pendingTempoWord = 0;
		m_clockFrame = 0;
		m_clockRem = 0;
		m_tickInStep = 0;
		m_stepTicks = 6;
		m_tickAbs = 0;
		m_stepAbs = 0;
		m_hitStep = 0;
		m_clockSix = 0;
		m_freeActive = {};
		m_freeNext6 = {};
		m_currentStep = 0;
		m_stopped = false;
		m_recordFirst = m_recordEnd = 0;
		m_muted = {};
		m_muteFrom = {};
		m_allowFromStep = {};
		m_queued = m_cutoffSeen = false;
		m_cutoffFrame = 0;
		m_queuedFrame = 0;
		m_queuedKit = -1;
		m_currentKit = -1;
		m_blockStart = 0;
	}

	// ---- pattern fields ----

	void Sequencer::setTempoMultiplier(const uint32_t _multiplier) { editSet().multiplier = uint8_t(_multiplier > maxMultiplier ? maxMultiplier : _multiplier); }

	void Sequencer::setSwingAmount(const uint32_t _amount)
	{
		m_swingFromPercent = false;
		editSet().swingAmount = uint16_t(_amount & (swingScale - 1));
	}

	void Sequencer::setAccentAmount(const uint32_t _amount) { editSet().accentAmount = uint8_t(std::min(_amount, maximumAccentAmount)); }
	void Sequencer::setTrackSwingAmount(const size_t _track, const int32_t _amount)
	{
		if(_track < m_trackCount) editPat(_track).ownSwingAmount = _amount < 0 ? -1 : int32_t(uint32_t(_amount) & (swingScale - 1));
	}
	void Sequencer::setTrackSwingOwn(const size_t _track, const bool _own) { if(_track < m_trackCount) editPat(_track).ownSwingSteps = _own; }
	void Sequencer::setAccentEditAll(const bool _all) { editSet().accentAll = _all; }
	void Sequencer::setSlideEditAll(const bool _all) { editSet().slideAll = _all; }

	namespace
	{
		constexpr void setBit(uint64_t& _word, const size_t _step, const bool _on)
		{
			const uint64_t bit = uint64_t{1} << _step;
			_word = _on ? (_word | bit) : (_word & ~bit);
		}
	}

	void Sequencer::setStepAccent(const size_t _track, const size_t _step, const bool _on)
	{
		if(_track < m_trackCount && _step < maximumPatternSteps) setBit(editPat(_track).accent, _step, _on);
	}

	void Sequencer::setStepTrigMask(const size_t _track, const size_t _step, const uint8_t _mask)
	{
		if(_track < m_trackCount && _step < maximumPatternSteps) editPat(_track).steps[_step].trigMask = _mask & 7;
	}

	void Sequencer::setStepSlide(const size_t _track, const size_t _step, const bool _on)
	{
		if(_track < m_trackCount && _step < maximumPatternSteps) setBit(editPat(_track).slide, _step, _on);
	}

	void Sequencer::setStepSwing(const size_t _track, const size_t _step, const bool _on)
	{
		if(_track < m_trackCount && _step < maximumPatternSteps) setBit(editPat(_track).swing, _step, _on);
	}

	void Sequencer::setPatternAccent(const size_t _step, const bool _on)
	{
		if(_step < maximumPatternSteps) setBit(editSet().globalAccent, _step, _on);
	}

	void Sequencer::setPatternSlide(const size_t _step, const bool _on)
	{
		if(_step < maximumPatternSteps) setBit(editSet().globalSlide, _step, _on);
	}

	void Sequencer::setPatternSwing(const size_t _step, const bool _on)
	{
		if(_step < maximumPatternSteps) setBit(editSet().globalSwing, _step, _on);
	}

	bool Sequencer::swingOn(const Pattern& _pattern, const size_t _step) const
	{
		const uint64_t word = _pattern.ownSwingSteps ? _pattern.swing : m_sets[m_active].globalSwing;
		return ((word >> _step) & 1u) != 0;
	}

	uint32_t Sequencer::swingAmountOf(const Pattern& _pattern) const
	{
		return (_pattern.ownSwingAmount >= 0 ? uint32_t(_pattern.ownSwingAmount) : uint32_t(m_sets[m_active].swingAmount)) & (swingScale - 1);
	}

	bool Sequencer::flagOn(const Pattern& _pattern, const size_t _step, uint64_t Pattern::*_bits, uint64_t PatternSet::*_global,
	                       bool PatternSet::*_all) const
	{
		const auto& set = m_sets[m_active];
		const uint64_t word = (set.*_all) ? (set.*_global) : (_pattern.*_bits);
		return ((word >> _step) & 1u) != 0;
	}

	// ---- tick clock ----

	uint64_t Sequencer::tickFrame() const
	{
		return m_clockFrame + ((uint64_t(m_clockRem) * 2 >= m_tempoWord) ? 1 : 0);
	}

	void Sequencer::advanceClock()
	{
		const uint64_t numerator = uint64_t(m_clockRem) + tickNumerator;
		m_clockFrame += numerator / m_tempoWord;
		m_clockRem = uint32_t(numerator % m_tempoWord);
	}

	void Sequencer::startClock(const uint64_t _frame)
	{
		m_clockFrame = _frame;
		m_clockRem = 0;
	}

	// The frame of the next step start, from the clock as it is now (a posted tempo is not considered).
	uint64_t Sequencer::nextStepStartFrame() const
	{
		if(m_tickInStep == 0) return tickFrame();
		const uint64_t ticks = m_stepTicks - m_tickInStep;
		const uint64_t numerator = uint64_t(m_clockRem) + ticks * tickNumerator;
		const uint64_t frame = m_clockFrame + numerator / m_tempoWord;
		return frame + (((numerator % m_tempoWord) * 2 >= m_tempoWord) ? 1 : 0);
	}

	Sequencer::SongPosition Sequencer::songPosition(const double _frame) const
	{
		SongPosition position;
		if(!m_mdMode || (!m_playing && !m_stopped)) return position;
		const double nextTickFrame = double(m_clockFrame) + double(m_clockRem) / double(m_tempoWord);
		const double stepIndex = m_tickInStep == 0 ? double(m_stepAbs) : double(m_stepAbs) - 1.0;
		const double nextSteps = stepIndex + double(m_tickInStep) / double(m_stepTicks);
		position.quartersPerFrame = double(m_tempoWord) / (4.0 * double(m_stepTicks) * double(tickNumerator));
		position.quarters = std::max(0.0, nextSteps * 0.25 + (_frame - nextTickFrame) * position.quartersPerFrame);
		position.playing = m_playing;
		position.valid = true;
		return position;
	}

	// ---- transport ----

	void Sequencer::transportMd(const bool _playing, const float _tempo, const uint64_t _frame)
	{
		const auto word = tempoWordForBpm(_tempo);
		if(_playing && !m_playing)
		{
			m_tempoWord = word;
			m_pendingTempoWord = 0;
			startClock(_frame);
			m_tickInStep = 0;
			m_tickAbs = 0;
			m_stepAbs = 0;
			m_clockSix = 0;
			m_freeActive = {};
			m_currentStep = 0;
			m_stopped = false;
			m_passes = 0; m_chainEnded = false; m_stopAtEnd = false;
			m_recordFirst = m_recordEnd = 0;
			m_allowFromStep = {};
			m_cutoffSeen = false;
			if(m_queued) applyQueuedSwitch();
			m_stepTicks = ticksPerStep(activeSet().multiplier);
			for(auto& pattern : active()) { pattern.position = 0; pattern.cycle = 0; }
			m_condResult = {};
			m_arp = {};
			m_playing = true;
		}
		else if(!_playing && m_playing)
		{
			m_playing = false;
			m_stopped = true;
			m_recordFirst = m_recordEnd = 0;
		}
		else if(_playing)
			m_pendingTempoWord = word == m_tempoWord ? 0 : word;
		else
		{
			m_tempoWord = word;
			m_pendingTempoWord = 0;
			m_clockRem = 0;
		}
	}

	void Sequencer::continueTransport(const float _tempo, const uint64_t _frame)
	{
		if(m_playing) return;
		if(!m_mdMode || !m_stopped) { setTransport(true, _tempo, _frame); return; }
		m_tempoWord = tempoWordForBpm(_tempo);
		m_pendingTempoWord = 0;
		startClock(_frame);
		m_playing = true;
	}

	void Sequencer::transportAtMd(const float _tempo, const uint64_t _frame, const double _positionSteps)
	{
		m_tempoWord = tempoWordForBpm(_tempo);
		m_pendingTempoWord = 0;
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
		m_recordFirst = m_recordEnd = 0;
		m_playing = true;
		m_stopped = false;
		m_allowFromStep = {};
		m_cutoffSeen = false;
		m_stepTicks = ticksPerStep(activeSet().multiplier);
		// CAP8: a track with a speed sits at the step its own clock has reached; the next tick is the origin of the sixth-of-a-tick clock.
		const auto seekFree = [&](const uint64_t _elapsedSixths)
		{
			m_clockSix = 0;
			for(size_t track = 0; track < m_trackCount; ++track)
			{
				auto& pattern = pat(track);
				m_freeActive[track] = false;
				if(track == 0 || !pattern.speed) continue;
				const uint64_t length6 = trackStepSixths(m_stepTicks, pattern.speed);
				const uint64_t n = (_elapsedSixths + length6 - 1) / length6;
				pattern.position = size_t(n % pattern.length);
				pattern.cycle = uint32_t(n / pattern.length);
				m_freeNext6[track] = n * length6 - _elapsedSixths;
				m_freeActive[track] = true;
			}
		};
		if(fraction == 0.0)
		{
			startClock(_frame);
			m_tickInStep = 0;
			m_stepAbs = index;
			m_currentStep = size_t(index % activeSet().patterns[0].length);
			m_condResult = {};
			for(auto& pattern : active()) { pattern.position = static_cast<size_t>(index % pattern.length); pattern.cycle = uint32_t(index / pattern.length); }
			seekFree(index * m_stepTicks * 6);
			return;
		}
		// The next tick is the first one after the position inside the step.
		const double stepPosition = fraction * double(m_stepTicks);
		const auto tick = uint32_t(std::ceil(stepPosition));
		const double wait = (double(tick) - stepPosition) * double(tickNumerator) / double(m_tempoWord);
		startClock(_frame + uint64_t(std::llround(wait)));
		m_tickInStep = tick >= m_stepTicks ? 0 : tick;
		m_stepAbs = index + 1;
		m_currentStep = size_t(index % activeSet().patterns[0].length);
		m_condResult = {};
		for(auto& pattern : active()) { pattern.position = static_cast<size_t>((index + 1) % pattern.length); pattern.cycle = uint32_t((index + 1) / pattern.length); }
		seekFree((index * m_stepTicks + tick) * 6);
	}

	// ---- mute ----

	void Sequencer::setTrackMuted(const size_t _track, const bool _muted, const uint64_t _frame)
	{
		if(_track >= m_trackCount) return;
		if(_muted)
		{
			if(!m_muted[_track]) m_muteFrom[_track] = _frame;
			m_muted[_track] = true;
			return;
		}
		if(!m_muted[_track]) return;
		m_muted[_track] = false;
		if(!m_playing || !m_mdMode || isMmTrack(_track)) { m_allowFromStep[_track] = 0; return; }   // a Monomachine track plays again from the next service
		// The first step boundary at or after the CC is the first, the second is where the track plays again.
		const uint64_t first = nextStepStartFrame();
		uint64_t boundary = m_stepAbs;
		if(first < _frame)
		{
			const double stepFrames = double(m_stepTicks) * double(tickNumerator) / double(m_tempoWord);
			boundary += uint64_t(std::ceil(double(_frame - first) / stepFrames));
		}
		m_allowFromStep[_track] = boundary + 1;
	}

	// ---- queue ----

	void Sequencer::stagePattern(const bool _copyPlaying)
	{
		m_queued = false;
		m_editing = 1 - m_active;
		if(_copyPlaying)
			m_sets[m_editing] = m_sets[m_active];
		else
			m_sets[m_editing].reset();
	}

	void Sequencer::queueStaged(const int32_t _kit, const uint64_t _frame)
	{
		if(m_editing == m_active) return;
		m_queued = true;
		m_queuedFrame = _frame;
		m_queuedKit = _kit;
		m_editing = m_active;
		if(!m_playing) applyQueuedSwitch();
	}

	void Sequencer::cancelStaged()
	{
		m_editing = m_active;
		m_queued = false;
	}

	void Sequencer::applyQueuedSwitch()
	{
		m_active = 1 - m_active;
		m_editing = m_active;
		for(auto& pattern : active()) { pattern.position = 0; pattern.cycle = 0; }
		m_freeActive = {};   // CAP8: the tracks with a speed join the new pattern's first step
		m_condResult = {};
		m_arp = {};
		if(m_queuedKit >= 0) m_currentKit = m_queuedKit;
		m_queued = false;
		m_cutoffSeen = false;
	}

	// ---- records (trigs and slides waiting for their service slot) ----

	void Sequencer::addRecord(const Record& _added)
	{
		Record _record = _added;
		_record.step = m_recordStep;
		// Same-track trigs that fall into one service interval are serviced once, the later one wins (the earlier trig, its
		// locks and its slide are dropped). A retrigger never displaces the trig of its own step.
		if(_record.kind == RecordKind::Trig || _record.kind == RecordKind::Retrig)
		{
			for(size_t i = m_recordFirst; i < m_recordEnd;)
			{
				const auto& other = m_records[i];
				if((other.kind != RecordKind::Trig && other.kind != RecordKind::Retrig && other.kind != RecordKind::Slide) ||
				   other.track != _record.track || other.slot != _record.slot) { ++i; continue; }
				if(_record.kind == RecordKind::Retrig && other.kind == RecordKind::Trig) return;
				for(size_t j = i + 1; j < m_recordEnd; ++j) m_records[j - 1] = m_records[j];
				--m_recordEnd;
			}
		}
		if(m_recordEnd == m_records.size())
		{
			if(m_recordFirst == 0) return;   // full: the trig is lost (cannot happen below 512 pending trigs)
			for(size_t j = m_recordFirst; j < m_recordEnd; ++j) m_records[j - m_recordFirst] = m_records[j];
			m_recordEnd -= m_recordFirst;
			m_recordFirst = 0;
		}
		size_t position = m_recordEnd++;
		while(position > m_recordFirst && m_records[position - 1].frame > _record.frame)
		{
			m_records[position] = m_records[position - 1];
			--position;
		}
		m_records[position] = _record;
	}

	size_t Sequencer::recordEventCount(const Record& _record)
	{
		switch(_record.kind)
		{
		case RecordKind::Trig: return 2 + _record.count + _record.chordCount;   // reset, locks, trigger (or the release) and the chord notes
		case RecordKind::Retrig: return 1 + _record.chordCount;
		case RecordKind::Tick: case RecordKind::KitLoad: case RecordKind::NoteOff: case RecordKind::ArpNote: return 1;
		case RecordKind::Slide: return _record.count;
		}
		return 0;
	}

	void Sequencer::expandRecord(const Record& _record, Event* const _events, size_t& _count) const
	{
		if(recordMuted(_record)) return;
		const auto track = _record.track;
		const auto emit = [&](const Event& _event) { if(m_eventSteps) m_eventSteps[_count] = _record.step; _events[_count++] = _event; };
		if(_record.kind == RecordKind::Tick) { Event tick{_record.frame, 0, Event::Type::Tick}; tick.flags = uint8_t(_record.ticks); emit(tick); return; }
		if(_record.kind == RecordKind::ArpNote)
		{
			Event arp{_record.frame, track, Event::Type::Trigger, _record.velocity};
			arp.mdVelocity = _record.mdVelocity;
			arp.note = _record.note; arp.semitones = noteSemitones(_record.note);
			arp.flags = Event::partialTrig | Event::noForward; arp.ticks = _record.trigMask;
			emit(arp);
			return;
		}
		if(_record.kind == RecordKind::NoteOff)
		{
			Event off{_record.frame, track, Event::Type::NoteOff};
			emit(off);
			return;
		}
		if(_record.kind == RecordKind::KitLoad)
		{
			Event load{_record.frame, 0, Event::Type::KitLoad};
			load.value = _record.velocity;
			emit(load);
			return;
		}
		if(_record.kind == RecordKind::Trig)
		{
			emit({_record.frame, track, Event::Type::ResetTrackParameters});
			for(size_t i = 0; i < _record.count; ++i)
			{
				Event lockEvent{_record.frame, track, Event::Type::SetParameterLock, 1.0f, _record.entries[i].parameter, _record.entries[i].value};
				lockEvent.layer = _record.entries[i].layer;
				emit(lockEvent);
			}
		}
		if(_record.kind == RecordKind::Slide)
		{
			for(size_t i = 0; i < _record.count; ++i)
			{
				Event event{_record.frame, track, Event::Type::SlideStart, 1.0f, _record.entries[i].parameter, _record.entries[i].value};
				event.endValue = _record.entries[i].end;
				event.ticks = _record.ticks;
				emit(event);
			}
			return;
		}
		if(_record.releaseOnly)
		{
			Event off{_record.frame, track, Event::Type::NoteOff};
			if(_record.note >= 0) { off.note = _record.note; off.semitones = noteSemitones(_record.note); }
			off.flags = Event::releaseTrig;
			emit(off);
			return;
		}
		if(_record.silent) return;
		Event trigger{_record.frame, track, Event::Type::Trigger, _record.velocity};
		trigger.mdVelocity = _record.mdVelocity;
		if(_record.note >= 0) { trigger.note = _record.note; trigger.semitones = noteSemitones(_record.note); }
		if(_record.trigMask != 7)
		{
			trigger.flags = uint8_t(Event::partialTrig | (_record.trigMask & 1 ? 0 : Event::quietTrig));
			trigger.ticks = _record.trigMask;
		}
		if(_record.ownTarget) trigger.flags |= Event::noForward;
		emit(trigger);
		for(size_t i = 0; i < _record.chordCount; ++i)
		{
			Event chordTrigger = trigger;
			chordTrigger.note = _record.chord[i];
			chordTrigger.semitones = noteSemitones(_record.chord[i]);
			chordTrigger.flags |= Event::chordNote;
			emit(chordTrigger);
		}
	}

	// ---- steps ----

	void Sequencer::createHits(const size_t _track, const uint64_t _tickFrame, const uint32_t _stepSixths, const uint32_t _subSixth)
	{
		constexpr uint64_t sixthNumerator = tickNumerator / 6;   // a sixth of a tick, in frames x tempo word
		const uint32_t _stepTicks = (_stepSixths + 3) / 6;       // whole ticks, for the paths that count ticks (slide length, arp note-off)
		auto& pattern = pat(_track);
		const auto stepIndex = pattern.position;
		const auto& step = pattern.steps[stepIndex];
		// A track a Player drives (Core C4s): the Player decides the trig and its velocity; the step's own trig, condition and probability are not read
		// (no draw from the sequencer's random stream, so the other tracks play exactly as before). Locks, micro-timing, ratchets and graces stay the step's.
		const bool driven = m_drive[_track].player >= 0;
		int playerVelocity = 0;
		if(driven)
		{
			const auto h = playerHit(_track);
			if(!h.on) return;
			const auto& d = m_drive[_track];
			playerVelocity = h.velocity;
			if(d.velocityScale != 100) playerVelocity = std::clamp(int(std::lround(double(playerVelocity ? playerVelocity : 100) * d.velocityScale / 100.0)), 1, 127);
		}
		else
		{
			if(!step.enabled) return;
			if(!conditionPasses(_track, step)) return;
			if(!(step.probability >= 1.0f || nextRandomUnit() < step.probability)) return;
		}
		const bool mmTrack = isMmTrack(_track);
		if(!mmTrack && m_muted[_track] && m_muteFrom[_track] <= _tickFrame) return;
		if(!mmTrack && m_hitStep < m_allowFromStep[_track]) return;
		if(m_control[_track] == ControlKind::None) m_stepMasks[m_hitStep & 255].mask.set(_track);

		const auto& set = activeSet();
		const bool swung = swingOn(pattern, stepIndex);
		const bool accented = flagOn(pattern, stepIndex, &Pattern::accent, &PatternSet::globalAccent, &PatternSet::accentAll);
		const bool slides = !driven && flagOn(pattern, stepIndex, &Pattern::slide, &PatternSet::globalSlide, &PatternSet::slideAll);
		const uint32_t amount = swingAmountOf(pattern);

		// The trig lands (swing amount / 16384) of a step after the step's tick, rounded to the frame.
		uint64_t frame = m_clockFrame;
		{
			const uint64_t numerator = uint64_t(m_clockRem) * swingScale + uint64_t(_subSixth) * sixthNumerator * swingScale + (swung ? uint64_t(amount) * _stepSixths * sixthNumerator : 0);
			const uint64_t denominator = uint64_t(m_tempoWord) * swingScale;
			frame += (numerator + denominator / 2) / denominator;
		}
		// Micro-timing: later is added to the frame; earlier needs the look-ahead of appendEventsMd (a negative step exists)
		// and never precedes the block being scheduled.
		if(step.microTimingFrames >= 0) frame += uint64_t(step.microTimingFrames);
		else
		{
			const uint64_t early = uint64_t(-int64_t(step.microTimingFrames));
			frame = frame > early + m_blockStart ? frame - early : m_blockStart;
		}

		// Velocity lock (docs/SEQUENCER.md (MIDI locks: six per-step lanes every engine understands)): the accent word's magnitude scales by v / 127 (the recovered level law is linear in the word), the float velocity
		// follows it; no lock = the word as the original writes it.
		int midiVelocity = 0;
		for(const auto& lock : step.locks)
			if(lock.active && lock.layer == 0 && lock.parameter == LockParameter::MidiVelocity) midiVelocity = std::clamp(int(std::lround(lock.value)), 1, 127);
		if(playerVelocity) midiVelocity = playerVelocity;
		const int16_t plainWord = int16_t(velocityWord(accented, set.accentAmount));
		const int scaledMagnitude = midiVelocity ? int(std::lround(double(std::abs(int(plainWord))) * midiVelocity / 127.0)) : std::abs(int(plainWord));
		const int16_t accentWord = int16_t(plainWord < 0 ? -scaledMagnitude : scaledMagnitude);
		// A Monomachine step's own velocity is what the kit's VELOCITY assigns get; the level word does not follow it.
		const float velocity = std::min(1.5f, float(std::abs(int(accentWord))) / 128.0f * (mmTrack ? step.velocity : 1.0f));
		const double interval = double(_stepSixths) * double(sixthNumerator) / double(m_tempoWord) /
			double(step.ratchetRate ? step.ratchetRate : step.retriggerCount);
		const auto slotOf = [&](const uint64_t _frame) { return slotFor(_track, _frame); };
		const auto frameOf = [&](const uint64_t _slot) { return eventFrameOfSlot(_track, _slot); };
		// The tick's own trig waits for the sequencer to finish the tick's work for every MD track that trigs (m_stepTrigExtra frames); MM tracks keep their own lattice.
		const uint64_t trigSlot = mmTrack ? mmServiceSlot(_track, frame, m_mmStepDelay10[_track < 16 ? _track : 0]) : slotFor(_track, frame, m_stepTrigExtra);

		Record trig;
		trig.kind = RecordKind::Trig;
		trig.track = uint8_t(_track);
		trig.mdVelocity = accentWord;
		trig.velocity = velocity;
		trig.trigMask = step.trigMask;
		trig.slot = trigSlot;
		trig.frame = frameOf(trig.slot);
		// CAP9 grace hits: soft retriggers before the main hit (flam 1, drag 2, ruff 3), graceGap frames apart, the last one graceGap before the main hit; never before the block being scheduled.
		const auto addGraces = [&]()
		{
			if(!step.graceCount || trig.releaseOnly || trig.silent) return;
			for(uint8_t g = 0; g < step.graceCount; ++g)
			{
				const uint64_t early = uint64_t(step.graceCount - g) * uint64_t(step.graceGap);
				const uint64_t at = frame > early + m_blockStart ? frame - early : m_blockStart;
				Record grace;
				grace.kind = RecordKind::Retrig;
				grace.note = trig.note;
				grace.track = uint8_t(_track);
				const float scale = float(step.graceVelocity) * 0.01f;
				const int scaled = int(std::lround(float(std::abs(int(accentWord))) * scale));
				grace.mdVelocity = int16_t(accentWord < 0 ? -scaled : scaled);
				grace.velocity = std::min(1.5f, velocity * scale);
				grace.slot = slotOf(at);
				grace.frame = frameOf(grace.slot);
				addRecord(grace);
			}
		};
		if(m_control[_track] != ControlKind::None)
		{
			// MID: at the step's own frame. CTR: one tick earlier (never before the block being scheduled). Locks only; no note, retrigger or slide.
			uint64_t at = frame;
			if(m_control[_track] == ControlKind::Ctr)
			{
				const uint64_t early = tickNumerator / m_tempoWord - 12;
				at = frame > early + m_blockStart ? frame - early : m_blockStart;
			}
			trig.slot = trig.frame = at;
			for(const auto& lock : step.locks)
				if(lock.active && lock.layer == 0 && isMdControlLockParameter(lock.parameter)) trig.entries[trig.count++] = {lock.parameter, 0, lock.value, -1.0f};
			addRecord(trig);
			return;
		}
		// The note locks (docs/MACHINES.md (Monomachine note sequencer)) and the Velocity lock (read above) are the sequencer's own: the step's pitch, its chord notes and its length; every
		// other lock goes to the track. The length may be fractional (docs/SEQUENCER.md (MIDI locks: six per-step lanes every engine understands): steps, e.g. 0.5); noteLength is its rounded step count for the step-indexed paths.
		float noteSteps = 0.0f;
		for(const auto& lock : step.locks)
		{
			if(!lock.active || (lock.layer == 0 && lock.parameter == LockParameter::MidiVelocity)) continue;
			if(lock.layer != 0 || !isMmNoteLockParameter(lock.parameter)) { trig.entries[trig.count++] = {lock.parameter, lock.layer, lock.value, -1.0f}; continue; }
			if(lock.parameter == LockParameter::MmNoteLength) { noteSteps = std::clamp(lock.value, 0.0f, float(maximumPatternSteps) + 1.0f); continue; }
			const int value = std::clamp(int(std::lround(lock.value)), 0, 127);
			if(lock.parameter == LockParameter::MmNote) trig.note = int16_t(value);
			else trig.chord[trig.chordCount++] = uint8_t(value);
		}
		const uint32_t noteLength = uint32_t(std::lround(noteSteps));
		// Length 65 is a trig on a NOTE OFF step: the firmware releases the note there and the trig does not sound.
		if(noteLength == maximumPatternSteps + 1) { trig.releaseOnly = true; trig.chordCount = 0; addRecord(trig); return; }
		// The arpeggiator turns the step's notes (the base note, then the chord notes in their order, before any transpose) into a run that starts with this trig.
		const int semitones = pattern.mm ? int(set.patternTranspose) + int(pattern.transpose) : 0;
		// Tracks behind TRIG POS, when an arpeggiator is on among them: each gets the step's own notes and runs its own arpeggiator with them.
		const auto targets = arpTargets(_track);
		if(targets.any() && !recordMuted(trig))
		{
			trig.ownTarget = true;
			std::array<uint8_t, 6> notes{};
			uint8_t count = 0;
			const auto add = [&](const int _note)
			{
				const int n = arpNote(_track, _note);
				if(n >= 0) notes[count++] = uint8_t(n);
			};
			add(trig.note >= 0 ? trig.note : 60);
			for(uint8_t i = 0; i < trig.chordCount && count < 6; ++i) add(trig.chord[i]);
			const uint64_t offTick = noteSteps > 0.0f ? m_tickAbs + (uint64_t(std::llround(double(noteSteps) * double(_stepSixths))) + 3) / 6 : 0;
			for(size_t t = 0; t < m_trackCount && count; ++t)
				if(targets.test(t)) forwardTrig(t, trig, notes, count, offTick);
		}
		if(pattern.arp.runs(size_t(trig.chordCount) + 1) && noteLength != maximumPatternSteps + 1)
		{
			std::array<uint8_t, 6> notes{};
			uint8_t count = 0;
			notes[count++] = uint8_t(trig.note >= 0 ? trig.note : 60);
			for(uint8_t i = 0; i < trig.chordCount && count < 6; ++i) notes[count++] = trig.chord[i];
			trig.chordCount = 0;
			startArp(_track, count, notes, accentWord, velocity);
			auto& run = m_arp[_track];
			const int first = run.cycle[0] == 0xff ? -1 : int(run.cycle[0]) + (pattern.arp.steps[0] == 0xff ? 0 : int(pattern.arp.steps[0]) - 0x40);
			trig.note = int16_t(first < 0 ? -1 : arpNote(_track, first));
			trig.silent = pattern.arp.steps[0] == 0xff || trig.note < 0;
			run.index = uint8_t(run.count > 1 ? 1 : 0);
			run.strip = pattern.arp.length > 1 ? 1 : 0;
			if(noteSteps > 0.0f && run.offCount < run.offTicks.size()) run.offTicks[run.offCount++] = m_tickAbs + (uint64_t(std::llround(double(noteSteps) * double(_stepSixths))) + 3) / 6;
			addGraces();
			addRecord(trig);
			return;
		}
		// Transposes (pattern + track, then the scale lock) apply to the note and its chord notes; a step with no note lock plays C4 through them.
		if(pattern.mm && (semitones != 0 || pattern.scale >= mmScaleMajor))
		{
			const int base = mmTransposedNote(trig.note >= 0 ? trig.note : 60, semitones, pattern.scale, pattern.key);
			if(base < 0) trig.silent = true; else trig.note = int16_t(base);
			uint8_t kept = 0;
			for(uint8_t i = 0; i < trig.chordCount; ++i)
			{
				const int n = mmTransposedNote(trig.chord[i], semitones, pattern.scale, pattern.key);
				if(n >= 0) trig.chord[kept++] = uint8_t(n);
			}
			trig.chordCount = kept;
		}
		addGraces();
		addRecord(trig);
		// NOTE OFF: that many steps after the trig, at the step's own time (the original's NOTE OFF is a step flag, serviced like a trig).
		if(noteSteps > 0.0f)
		{
			// The NOTE OFF is a step flag of its own step: serviced at that step's tick plus that step's own swing (not the trig's).
			const double stepFrames = double(_stepSixths) * double(sixthNumerator) / double(m_tempoWord);
			const bool offSwung = swingOn(pattern, (stepIndex + noteLength) % pattern.length);
			const double offFrame = double(frame) - (swung ? double(amount) / double(swingScale) * stepFrames : 0.0) + double(noteSteps) * stepFrames +
				(offSwung ? double(amount) / double(swingScale) * stepFrames : 0.0);
			Record off;
			off.kind = RecordKind::NoteOff;
			off.track = uint8_t(_track);
			off.slot = slotOf(uint64_t(std::llround(offFrame)));
			off.frame = frameOf(off.slot);
			addRecord(off);
		}

		for(uint8_t i = 1; i < step.retriggerCount; ++i)
		{
			Record retrig;
			retrig.kind = RecordKind::Retrig;
			retrig.note = trig.note;
			retrig.track = uint8_t(_track);
			retrig.mdVelocity = accentWord;
			retrig.velocity = velocity;
			if(step.ratchetCurve)
			{
				// A curve scales the word's magnitude (the phase of the trig is kept) and the float velocity of the other paths.
				const float scale = ratchetScale(step.ratchetCurve, i, step.retriggerCount);
				const int scaled = std::min(382, int(std::lround(float(std::abs(int(accentWord))) * scale)));
				retrig.mdVelocity = int16_t(accentWord < 0 ? -scaled : scaled);
				retrig.velocity = std::min(1.5f, velocity * scale);
			}
			retrig.slot = slotOf(frame + uint64_t(std::llround(interval * i)));
			retrig.frame = frameOf(retrig.slot);
			addRecord(retrig);
		}

		if(!slides) return;
		// Slide: the next trig of this track in the pattern (cyclic; a single trig is its own next, one loop later).
		const size_t length = pattern.length;
		size_t distance = 0;
		for(size_t k = 1; k <= length && !distance; ++k)
			if(pattern.steps[(stepIndex + k) % length].enabled) distance = k;
		if(!distance) return;
		const auto swingTicks = [&](const size_t _index)
		{
			const bool flagged = swingOn(pattern, _index);
			return flagged ? uint64_t(amount) * _stepTicks / swingScale : uint64_t{0};
		};
		const uint64_t ownTicks = uint64_t(stepIndex) * _stepTicks + swingTicks(stepIndex);
		const uint64_t nextTicks = uint64_t(stepIndex + distance) * _stepTicks + swingTicks((stepIndex + distance) % length);
		if(nextTicks <= ownTicks) return;
		const auto& next = pattern.steps[(stepIndex + distance) % length];
		Record slide;
		slide.kind = RecordKind::Slide;
		slide.track = uint8_t(_track);
		slide.slot = trig.slot;
		slide.frame = trig.slot;
		slide.ticks = uint16_t(std::min<uint64_t>(nextTicks - ownTicks, 65535));
		for(const auto& lock : step.locks)
		{
			if(!lock.active || lock.layer != 0 || mdKitParameter(lock.parameter) < 0) continue;   // a layer lock does not slide
			float end = -1.0f;
			for(const auto& other : next.locks)
				if(other.active && other.layer == 0 && other.parameter == lock.parameter) end = other.value;
			slide.entries[slide.count++] = {lock.parameter, 0, lock.value, end};
		}
		if(slide.count) addRecord(slide);
	}

	int Sequencer::arpNote(const size_t _track, const int _note) const
	{
		const auto& pattern = m_sets[m_active].patterns[_track];
		return mmTransposedNote(_note, pattern.mm ? int(m_sets[m_active].patternTranspose) + int(pattern.transpose) : 0, pattern.mm ? pattern.scale : uint8_t(0), pattern.key);
	}

	// The Monomachine tracks behind this one's TRIG POS, or none when no arpeggiator is on among them all (then the engine forwards the trig).
	std::bitset<maxTrackCount> Sequencer::arpTargets(const size_t _track) const
	{
		std::bitset<maxTrackCount> targets;
		if(!isMmTrack(_track)) return targets;
		bool arps = m_sets[m_active].patterns[_track].arp.mode != 0;
		size_t at = _track;
		for(int hop = 0; hop < 6; ++hop)
		{
			const auto next = m_mmTrigTarget[at];
			if(next < 0 || size_t(next) >= m_trackCount || size_t(next) == _track || !isMmTrack(size_t(next))) break;
			at = size_t(next);
			targets.set(at);
			arps = arps || m_sets[m_active].patterns[at].arp.mode != 0;
		}
		return arps ? targets : std::bitset<maxTrackCount>{};
	}

	void Sequencer::forwardTrig(const size_t _target, const Record& _trig, const std::array<uint8_t, 6>& _notes, const uint8_t _noteCount, const uint64_t _offTick)
	{
		const auto& arp = m_sets[m_active].patterns[_target].arp;
		Record trig;
		trig.kind = RecordKind::Retrig;   // no locks: those are the first track's
		trig.track = uint8_t(_target);
		trig.mdVelocity = _trig.mdVelocity;
		trig.velocity = _trig.velocity;
		trig.trigMask = _trig.trigMask;
		trig.ownTarget = true;
		trig.slot = _trig.slot;
		trig.frame = _trig.frame;
		trig.note = int16_t(_notes[0]);
		if(!arp.runs(_noteCount))
		{
			for(uint8_t i = 1; i < _noteCount && i <= trig.chord.size(); ++i) trig.chord[trig.chordCount++] = _notes[i];
			addRecord(trig);
			return;
		}
		startArp(_target, _noteCount, _notes, _trig.mdVelocity, _trig.velocity);
		auto& run = m_arp[_target];
		run.forwarded = true;
		run.index = uint8_t(run.count > 1 ? 1 : 0);
		run.strip = arp.length > 1 ? 1 : 0;
		if(_offTick && run.offCount < run.offTicks.size()) run.offTicks[run.offCount++] = _offTick;
		const int note = arp.steps[0] == 0xff || run.cycle[0] == 0xff ? -1 : int(run.cycle[0]) + int(arp.steps[0]) - 0x40;
		if(note < 0 || note > 127) return;   // the first step is muted
		trig.note = int16_t(note);
		addRecord(trig);
	}

	// One pass of the arpeggiator (recorded on OS 1.32b, docs/MACHINES.md (Monomachine arpeggiator and transposes)): per octave block 0..range the block's order (TRUE: the entry order, UP: ascending, DOWN: descending, CYCLE: up, then
	// down without the end notes), each note 12 * block above; OJMP moves the last min(ojmp, size - 1) notes of a block one octave up, wrapping round the range.
	void Sequencer::startArp(const size_t _track, const uint8_t _noteCount, const std::array<uint8_t, 6>& _notes, const int16_t _mdVelocity, const float _velocity)
	{
		const auto& arp = m_sets[m_active].patterns[_track].arp;
		auto& run = m_arp[_track];
		const bool keepOffs = run.active;
		const auto offs = run.offTicks; const auto offCount = run.offCount;
		run = ArpRun{};
		if(keepOffs) { run.offTicks = offs; run.offCount = offCount; }
		std::array<uint8_t, 6> sorted = _notes;
		std::sort(sorted.begin(), sorted.begin() + _noteCount);
		std::array<uint8_t, 12> block{};
		size_t size = 0;
		switch(arp.play)
		{
		case 1: for(size_t i = 0; i < _noteCount; ++i) block[size++] = sorted[i]; break;
		case 2: for(size_t i = _noteCount; i-- > 0;) block[size++] = sorted[i]; break;
		case 3:
			for(size_t i = 0; i < _noteCount; ++i) block[size++] = sorted[i];
			for(size_t i = _noteCount >= 2 ? _noteCount - 2 : 0; i >= 1 && i < _noteCount; --i) block[size++] = sorted[i];
			break;
		default: for(size_t i = 0; i < _noteCount; ++i) block[size++] = _notes[i]; break;   // TRUE (RND draws from the same notes)
		}
		const size_t jump = std::min<size_t>(arp.ojmp, size > 0 ? size - 1 : 0);
		const size_t octaves = size_t(arp.range) + 1;
		size_t n = 0;
		for(size_t g = 0; g < octaves && n + size <= run.cycle.size(); ++g)
			for(size_t i = 0; i < size; ++i)
			{
				const size_t octave = i >= size - jump ? (g + 1) % octaves : g;
				const int note = int(block[i]) + 12 * int(octave);
				run.cycle[n++] = note > 127 ? uint8_t(0xff) : uint8_t(note);
			}
		run.count = uint8_t(n);
		run.active = n > 0;
		run.startTick = m_tickAbs;
		run.period = uint32_t(arp.speed) + 1;
		run.mdVelocity = _mdVelocity; run.velocity = _velocity;
	}

	// The arpeggiator's steps on the tick being processed: a note every period ticks from the trig; a NOTE OFF waits for the next step and ends the run.
	void Sequencer::stepArps(const uint64_t _tickFrame)
	{
		for(size_t track = 0; track < m_trackCount; ++track)
		{
			auto& run = m_arp[track];
			if(!run.active || m_tickAbs <= run.startTick || (m_tickAbs - run.startTick) % run.period != 0) continue;
			const auto& pattern = m_sets[m_active].patterns[track];
			const auto slotOf = [&](const uint64_t _frame) { return slotFor(track, _frame); };
			const auto frameOf = [&](const uint64_t _slot) { return eventFrameOfSlot(track, _slot); };
			bool off = false;
			for(uint8_t i = 0; i < run.offCount; ++i) off = off || run.offTicks[i] <= m_tickAbs;
			if(off)
			{
				Record end;
				end.kind = RecordKind::NoteOff;
				end.track = uint8_t(track);
				end.slot = slotOf(_tickFrame);
				end.frame = frameOf(end.slot);
				addRecord(end);
				run = ArpRun{};
				continue;
			}
			const uint8_t stripValue = pattern.arp.steps[run.strip % 16];
			run.strip = uint8_t((run.strip + 1) % std::max<uint8_t>(1, pattern.arp.length));
			if(stripValue == 0xff) continue;   // a muted step: no note, the cycle does not advance
			const uint8_t base = run.cycle[run.index];
			run.index = uint8_t((run.index + 1) % run.count);
			const int raw = int(base) + int(stripValue) - 0x40;
			const int note = base == 0xff ? -1 : run.forwarded ? (raw > 127 ? -1 : raw) : arpNote(track, raw);
			if(note < 0 || (!isMmTrack(track) && m_muted[track] && m_muteFrom[track] <= _tickFrame)) continue;
			Record arp;
			arp.kind = RecordKind::ArpNote;
			arp.track = uint8_t(track);
			arp.note = int16_t(note);
			arp.trigMask = pattern.arp.trigs;
			arp.mdVelocity = run.mdVelocity;
			arp.velocity = run.velocity;
			arp.slot = slotOf(_tickFrame);
			arp.frame = frameOf(arp.slot);
			addRecord(arp);
		}
	}

	// ---- Players (Core C4s, docs/PLAYERS.md) ----

	void Sequencer::setPlayer(const size_t _slot, const Player& _player)
	{
		if(_slot >= maximumPlayers) return;
		m_players[_slot] = _player;
		m_markov[_slot] = MarkovCursor{};
		rebuildDrives();
	}

	void Sequencer::setPlayerDensityOffset(const size_t _slot, const int _offset)
	{
		if(_slot >= maximumPlayers) return;
		m_playerOffset[_slot] = int16_t(std::clamp(_offset, -127, 127));
	}

	void Sequencer::clearPlayers()
	{
		m_players.fill(Player{});
		m_playerOffset.fill(0);
		m_markov.fill(MarkovCursor{});
		rebuildDrives();
	}

	void Sequencer::rebuildDrives()
	{
		m_drive.fill(Drive{});
		for(size_t p = 0; p < maximumPlayers; ++p)
		{
			const auto& player = m_players[p];
			if(!player.drives()) continue;
			for(const auto& o : player.outputs)
			{
				if(o.track < 0 || size_t(o.track) >= maxTrackCount || o.lane >= maximumPlayerLanes || m_drive[size_t(o.track)].player >= 0) continue;
				m_drive[size_t(o.track)] = {int8_t(p), o.lane, o.velocityScale};
			}
		}
	}

	player::Hit Sequencer::playerHit(const size_t _track)
	{
		const auto& d = m_drive[_track];
		const auto slot = size_t(d.player);
		const Player& p = m_players[slot];
		// the step: the pattern's absolute step (every 1X track shares it), or the track's own count on its own speed (CAP8)
		const auto& pattern = pat(_track);
		const uint64_t step = (_track > 0 && pattern.speed) ? uint64_t(pattern.cycle) * pattern.length + pattern.position : m_stepAbs;
		uint32_t state = 0;
		if(p.type == PlayerType::Markov)
		{
			auto& c = m_markov[slot];
			if(c.step != step) c = {step, c.step + 1 == step ? player::markovAdvance(p, c.state, step) : player::markovStateAt(p, step)};
			state = c.state;
		}
		return player::hit(p, d.lane, step, state, m_playerOffset[slot]);
	}

	bool Sequencer::trigOn(const size_t _track)
	{
		if(m_drive[_track].player < 0) return pat(_track).steps[pat(_track).position].enabled;
		return playerHit(_track).on;
	}

	void Sequencer::stepStart(const uint64_t _tickFrame)
	{
		const bool boundary = m_stepAbs > 0 && pat(0).position == 0;
		if(boundary)
		{
			// A request switches when it reached the sequencer before the cutoff tick (the tick that precedes the last step's
			// first tick). A pattern too short to have such a tick takes every request made before its start.
			if(m_queued && (!m_cutoffSeen || m_queuedFrame < m_cutoffFrame)) applyQueuedSwitch();
			m_cutoffSeen = false;
		}
		if(m_mutesStaged && m_stepAbs % barSteps == 0)
		{
			for(size_t track = 0; track < m_trackCount; ++track) setTrackMuted(track, m_stagedMutes.test(track), _tickFrame);
			m_appliedMutes = m_stagedMutes;
			m_mutesApplied = true;
			m_mutesStaged = false;
		}
		m_stepTicks = ticksPerStep(activeSet().multiplier);
		m_currentStep = pat(0).position;
		m_stepMasks[m_stepAbs & 255] = {m_stepAbs, TrackMask{}};
		uint32_t trigging = 0;
		for(size_t track = 0; track < m_trackCount; ++track)
			if(m_control[track] == ControlKind::None && !isMmTrack(track) && !(track > 0 && pat(track).speed) && trigOn(track)) ++trigging;
		// wait for the sequencer's own tick work: T = 14 + 1.5 (N - 1) frames before a pass may service the tick's trigs (best-fit thresholds 14, 23, 23, 40 for N = 1, 4, 8, 16)
		m_stepTrigExtra = trigging ? serviceWaitBase + (3 * (trigging - 1)) / 2 : 0;
		{
			uint32_t mmCount = 0;
			for(size_t track = 0; track < m_trackCount; ++track) if(m_control[track] == ControlKind::None && isMmTrack(track) && trigOn(track)) ++mmCount;
			uint32_t rank = 0;
			for(size_t track = 0; track < m_trackCount && track < 16; ++track)
			{
				m_mmStepDelay10[track] = mmArpService10;
				if(m_control[track] != ControlKind::None || !isMmTrack(track) || !trigOn(track)) continue;
				m_mmStepDelay10[track] = mmStepService10 + mmStepServiceTrack10 * std::min<uint32_t>(mmCount - 1, 5) + mmStepServiceRank10 * rank++;
			}
		}
		m_hitStep = m_stepAbs;
		for(size_t track = 0; track < m_trackCount; ++track)
		{
			auto& pattern = pat(track);
			if(track > 0 && pattern.speed) continue;   // CAP8: a track with its own speed steps on its own clock (stepFreeTracks)
			createHits(track, _tickFrame, m_stepTicks * 6);
			advancePosition(pattern);
		}
		++m_stepAbs;
	}

	// CAP8: the tracks whose speed is not 1X. A track steps on a clock of its own, in sixths of a tick since Start: step n starts at n x trackStepSixths and is created in the tick that contains
	// that moment, its frame set a whole number of sixths of a tick later. Track 0 is the pattern clock and always steps with the pattern.
	void Sequencer::stepFreeTracks(const uint64_t _tickFrame)
	{
		const uint64_t now6 = m_clockSix;
		const uint32_t patternStepTicks = m_stepTicks;
		bool any = false;
		for(size_t track = 1; track < m_trackCount; ++track)
		{
			auto& pattern = pat(track);
			if(!pattern.speed) { m_freeActive[track] = false; continue; }
			any = true;
			if(!m_freeActive[track])
			{
				// Joins the clock at the next step start of the pattern (this tick if it starts the pattern's step).
				m_freeActive[track] = true;
				m_freeNext6[track] = m_tickInStep == 0 ? now6 : now6 + uint64_t(m_stepTicks - m_tickInStep) * 6;
			}
			const uint32_t length6 = trackStepSixths(patternStepTicks, pattern.speed);
			while(m_freeNext6[track] < now6 + 6)
			{
				const uint32_t sub = uint32_t(m_freeNext6[track] > now6 ? m_freeNext6[track] - now6 : 0);
				m_hitStep = m_stepAbs > 0 ? m_stepAbs - 1 : 0;
				m_stepTrigExtra = serviceWaitBase;
				createHits(track, _tickFrame, length6, sub);
				advancePosition(pattern);
				m_freeNext6[track] += length6;
			}
		}
		(void)any;
	}

	bool Sequencer::processTick(const uint64_t _frame, Event* const _events, size_t& _count, const bool _deferred)
	{
		// Chain end: the first tick of a new pass. Every pass end is counted; an armed halt stops here, before the step starts (no Tick, no trig of
		// the new pass), and the records of the last step (note-offs, retriggers) still play out. Resuming starts from the top (transportMd).
		if(m_tickInStep == 0 && m_stepAbs > 0 && pat(0).position == 0)
		{
			++m_passes;
			if(m_stopAtEnd)
			{
				m_stopAtEnd = false;
				m_chainEnded = true;
				m_playing = false;
				m_stopped = true;
				return false;
			}
		}
		m_recordStep = uint32_t(m_tickInStep == 0 ? m_stepAbs : m_stepAbs - 1);
		// The Tick event's flag bits: 1 = the first tick of a step, 2 = the first tick of a pattern pass (the pattern clock, track 0, is at step 0: transport start and every pass).
		const uint8_t tickFlags = m_tickInStep == 0 ? uint8_t(pat(0).position == 0 ? 3 : 1) : uint8_t(0);
		// Deferred (look-ahead) ticks are not due yet: their Tick and KitLoad events wait in the record queue for their frame.
		if(_deferred)
		{
			Record tick;
			tick.kind = RecordKind::Tick;
			tick.frame = _frame;
			tick.ticks = tickFlags;
			addRecord(tick);
		}
		else
		{
			Event tick{_frame, 0, Event::Type::Tick};
			tick.flags = tickFlags;
			if(m_eventSteps) m_eventSteps[_count] = 0;
			_events[_count++] = tick;
		}
		if(m_tickInStep == 0) stepStart(_frame);
		stepFreeTracks(_frame);
		stepArps(_frame);

		// Where this tick sits in the pattern: ticks until the next pattern start (1 = the next tick starts it).
		const size_t length = pat(0).length;
		const uint64_t remaining = uint64_t(m_stepTicks - m_tickInStep) + uint64_t(length - 1 - std::min(m_currentStep, length - 1)) * m_stepTicks;
		// MD: the tick before the last step's first tick. MM (a session of Monomachine tracks only): the last tick of the pattern.
		if(remaining == (allTracksMm() ? uint64_t(1) : uint64_t(m_stepTicks) + 1))
		{
			m_cutoffSeen = true;
			m_cutoffFrame = _frame;
		}
		if(m_queued && remaining == 1 && m_queuedKit >= 0 && m_queuedKit != m_currentKit &&
		   (!m_cutoffSeen || m_queuedFrame < m_cutoffFrame))
		{
			if(_deferred)
			{
				Record load;
				load.kind = RecordKind::KitLoad;
				load.frame = _frame;
				load.velocity = float(m_queuedKit);
				addRecord(load);
			}
			else
			{
				Event load{_frame, 0, Event::Type::KitLoad};
				load.value = float(m_queuedKit);
				if(m_eventSteps) m_eventSteps[_count] = 0;
				_events[_count++] = load;
			}
		}

		if(m_tickInStep == 0 && m_pendingTempoWord)
		{
			// A tempo posted during the previous step takes effect from this step's first tick onwards.
			m_clockRem = uint32_t((uint64_t(m_clockRem) * m_pendingTempoWord) / m_tempoWord);
			m_tempoWord = m_pendingTempoWord;
			m_pendingTempoWord = 0;
		}
		advanceClock();
		++m_tickAbs;
		m_clockSix += 6;
		if(++m_tickInStep >= m_stepTicks) m_tickInStep = 0;
		return true;
	}

	size_t Sequencer::appendEventsMd(const uint64_t _start, const uint64_t _end, Event* const _events, const size_t _capacity,
	                                 bool* const _overflow)
	{
		m_blockStart = _start;
		size_t count = 0;
		// A step with a negative micro-timing plays before its tick, so ticks are scheduled up to that far ahead of the block.
		// Without one (the Machinedrum default) nothing is ahead and the loop is the plain tick / record merge.
		const bool lookAhead = m_sets[0].negativeSteps != 0 || m_sets[1].negativeSteps != 0 || m_controlCtrCount != 0;
		const uint64_t lookAheadFrames = m_controlCtrCount ? 4096 : uint64_t(maximumMicroTimingFrames);
		constexpr uint64_t never = ~uint64_t{0};
		if(lookAhead)
		{
			while(m_playing)
			{
				const uint64_t tickAt = tickFrame();
				if(tickAt >= _end + lookAheadFrames) break;
				if((m_recordEnd - m_recordFirst) + m_trackCount * (size_t(maximumRatchetCount) + 1 + size_t(maximumGraceCount)) + 2 > m_records.size()) break;
				processTick(tickAt, _events, count, true);
			}
			for(;;)
			{
				if(m_recordFirst >= m_recordEnd || m_records[m_recordFirst].frame >= _end) break;
				const auto& record = m_records[m_recordFirst];
				if(count + recordEventCount(record) > _capacity) { if(_overflow) *_overflow = true; break; }
				expandRecord(record, _events, count);
				if(++m_recordFirst == m_recordEnd) m_recordFirst = m_recordEnd = 0;
			}
			return count;
		}
		for(;;)
		{
			const uint64_t tickAt = m_playing ? tickFrame() : never;
			const uint64_t recordAt = m_recordFirst < m_recordEnd ? m_records[m_recordFirst].frame : never;
			if(std::min(tickAt, recordAt) >= _end) break;
			if(tickAt <= recordAt)
			{
				if(count + 2 > _capacity) { if(_overflow) *_overflow = true; break; }
				processTick(tickAt, _events, count, false);
			}
			else
			{
				const auto& record = m_records[m_recordFirst];
				if(count + recordEventCount(record) > _capacity) { if(_overflow) *_overflow = true; break; }
				expandRecord(record, _events, count);
				if(++m_recordFirst == m_recordEnd) m_recordFirst = m_recordEnd = 0;
			}
		}
		return count;
	}
}

namespace fna
{
	void Sequencer::setControlTrack(const size_t _track, const ControlKind _kind)
	{
		if(_track >= m_trackCount) return;
		m_control[_track] = _kind;
		m_controlCtrCount = 0;
		for(size_t t = 0; t < m_trackCount; ++t) if(m_control[t] == ControlKind::Ctr) ++m_controlCtrCount;
	}

	uint32_t Sequencer::controlLockRows(const size_t _track) const
	{
		if(_track >= m_trackCount) return 0;
		const auto& pattern = m_sets[m_active].patterns[_track];
		uint32_t rows = 0;
		for(size_t step = 0; step < pattern.length && step < maximumPatternSteps; ++step)
			for(const auto& lock : pattern.steps[step].locks)
				if(lock.active && isMdControlLockParameter(lock.parameter)) rows |= 1u << mdControlLockIndex(lock.parameter);
		return rows;
	}
}

#include "fnaSession.h"
#include "fnaProfile.h"
#include "fnaCost.h"
#include "fnaDefaultSource.h"
#include "fnaDenormal.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace fna
{
	bool Session::setTrackParameters(const size_t _track, const TrackParameters& _parameters)
	{
        syncLiveEditFrame();
		const bool accepted = m_engine.setTrackParameters(_track, _parameters);
		if(accepted) ensureDefaultSource(_track);
		if(accepted) m_sequencer.setMmTrigTarget(_track, isMmMachine(_parameters.machine) ? _parameters.triggerTarget : int8_t(-1));
		if(accepted && m_sequencer.mdMode()) syncSequencerMutes();
		return accepted;
	}

	// Narrow mixer edits (review H2): only mdMixer / mute / solo of one track, no machine revalidation, no p-lock replay.
	bool Session::setTrackMixer(const size_t _track, const float _volume, const float _level, const float _pan, const float _delaySend, const float _reverbSend)
	{
		syncLiveEditFrame();
		return m_engine.setTrackMixer(_track, _volume, _level, _pan, _delaySend, _reverbSend);
	}

	bool Session::setTrackChain(const size_t _track, const std::array<float, 9>& _knobs)
	{
		syncLiveEditFrame();
		return m_engine.setTrackChain(_track, _knobs);
	}

	bool Session::setTrackMuteSolo(const size_t _track, const bool _muted, const bool _solo)
	{
		syncLiveEditFrame();
		const bool accepted = m_engine.setTrackMuteSolo(_track, _muted, _solo);
		if(accepted && m_sequencer.mdMode()) syncSequencerMutes();
		return accepted;
	}

	// The sequencer suppresses the trigs of silenced tracks (a muted trig has no service, no lock and no slide) with the
	// frame of the change: a mute at once, an unmute from the next step (Sequencer::setTrackMuted).
	void Session::syncSequencerMutes()
	{
		bool anySolo = false;
		const auto count = m_engine.trackCount();
		for(size_t track = 0; track < count; ++track) anySolo = anySolo || m_engine.trackParameters(track).solo;
		const auto frame = transportFrame();
		for(size_t track = 0; track < count; ++track)
		{
			const auto& p = m_engine.trackParameters(track);
			m_sequencer.setTrackMuted(track, p.muted || (anySolo && !p.solo), frame);
		}
	}

	// Mirrors a mute mask into the engine's track state (voices of a muted track are silenced by the engine at the block) and, unless the
	// caller already did it at the exact frame, the sequencer.
	void Session::applyMuteMask(const TrackMask& _mask)
	{
		syncLiveEditFrame();
		const auto count = std::min<size_t>(m_engine.trackCount(), maxTrackCount);
		for(size_t track = 0; track < count; ++track)
		{
			auto parameters = m_engine.trackParameters(track);
			const bool muted = _mask.test(track);
			if(parameters.muted == muted) continue;
			parameters.muted = muted;
			m_engine.setTrackParameters(track, parameters);
		}
	}

	void Session::stageMutes(const TrackMask& _mask, const bool _withPattern)
	{
		if(m_sequencer.mdMode() && m_sequencer.playing()) { m_sequencer.stageMutes(_mask, _withPattern); return; }
		m_sequencer.cancelStagedMutes();
		applyMuteMask(_mask);
		if(m_sequencer.mdMode()) syncSequencerMutes();
		publishAppliedMutes(_mask);
	}

	// Trigs of the sequencer's raw events (before the pocket layer) into the feed: one entry per plain trig; chord notes and the other
	// event types are not trigs.
	void Session::feedTrigs(const Event* const _events, const uint32_t* const _steps, const size_t _count)
	{
		for(size_t i = 0; i < _count; ++i)
		{
			const auto& e = _events[i];
			if(e.type != Event::Type::Trigger || (e.flags & Event::chordNote)) continue;
			TrigEvent t;
			t.frame = e.frame;
			t.step = _steps ? _steps[i] : 0;
			t.track = e.track;
			t.flags = e.mdVelocity > 0 ? TrigFeed::accentFlag : 0;
			m_trigFeed.push(t);
			// the snapshot's trig log: the lock flag is set when a parameter lock of the same track starts at the same frame (the events are in frame order, so the neighbours decide)
			bool locked = false;
			for(size_t k = (i > 8 ? i - 8 : 0), end = std::min(_count, i + 9); k < end && !locked; ++k)
				locked = _events[k].type == Event::Type::SetParameterLock && _events[k].track == e.track && _events[k].frame == e.frame;
			const uint32_t velocity = uint32_t(std::lround(std::clamp(e.velocity, 0.0f, 1.0f) * 255.0f));
			const uint32_t pitch = e.note < 0 && e.semitones == 0.0f ? 255u : uint32_t(std::clamp(int(std::lround(e.semitones)) + 64, 0, 127));
			auto& entry = m_trigLog[m_trigLogTotal % m_trigLog.size()];
			entry.frame = e.frame; entry.step = t.step;
			entry.info = uint32_t(e.track) | (uint32_t(t.flags & TrigFeed::accentFlag) | (locked ? 2u : 0u)) << 8 | velocity << 16 | pitch << 24;
			++m_trigLogTotal;
		}
	}

    bool Session::setGndRawKnobs(size_t track, const std::array<double,4>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setGndRawKnobs(track, knobs);
    }

    bool Session::setTrxSdKnobs(size_t track, const std::array<double,8>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setTrxSdKnobs(track, knobs);
    }

    bool Session::setTrxXtKnobs(size_t track, const std::array<double,7>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setTrxXtKnobs(track, knobs);
    }

    bool Session::setTrxXcKnobs(size_t track, const std::array<double,7>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setTrxXcKnobs(track, knobs);
    }

    bool Session::setTrxRsKnobs(size_t track, const std::array<double,3>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setTrxRsKnobs(track, knobs);
    }

    bool Session::setMdSampleKnobs(size_t track, const std::array<double,8>& knobs) { syncLiveEditFrame(); return m_engine.setMdSampleKnobs(track, knobs); }
    bool Session::setMdRecorderKnobs(size_t track, const std::array<double,8>& knobs) { syncLiveEditFrame(); return m_engine.setMdRecorderKnobs(track, knobs); }
    bool Session::setMdSampleSource(size_t track, uint32_t source) { syncLiveEditFrame(); return m_engine.setMdSampleSource(track, source); }
    bool Session::setMdRecordBuffer(size_t track, uint32_t buffer, int64_t capacityCodes) { syncLiveEditFrame(); return m_engine.setMdRecordBuffer(track, buffer, capacityCodes); }
    bool Session::setMdSampleFine(size_t track, int64_t startFrame, int64_t endFrame) { syncLiveEditFrame(); return m_engine.setMdSampleFine(track, startFrame, endFrame); }
    bool Session::setMdRecordFrames(size_t track, int64_t frames) { syncLiveEditFrame(); return m_engine.setMdRecordFrames(track, frames); }

    bool Session::setTrxB2Knobs(size_t track, const std::array<double,8>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setTrxB2Knobs(track, knobs);
    }

    bool Session::setEfmKnobs(size_t track, const std::array<double,8>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setEfmKnobs(track, knobs);
    }

    bool Session::setTrxChKnobs(size_t track, const std::array<double,5>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setTrxChKnobs(track, knobs);
    }

    bool Session::setTrxOhKnobs(size_t track, const std::array<double,5>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setTrxOhKnobs(track, knobs);
    }

    bool Session::setTrxCpKnobs(size_t track, const std::array<double,8>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setTrxCpKnobs(track, knobs);
    }

    bool Session::setTrxCbKnobs(size_t track, const std::array<double,6>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setTrxCbKnobs(track, knobs);
    }

    bool Session::setPiBdKnobs(size_t track, const std::array<double,6>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setPiBdKnobs(track, knobs);
    }

    bool Session::setInpKnobs(size_t track, const std::array<double,8>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setInpKnobs(track, knobs);
    }

    bool Session::setPiKnobs(size_t track, const std::array<double,8>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setPiKnobs(track, knobs);
    }

    bool Session::setPiMaKnobs(size_t track, const std::array<double,5>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setPiMaKnobs(track, knobs);
    }

    bool Session::setTrxCyKnobs(size_t track, const std::array<double,6>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setTrxCyKnobs(track, knobs);
    }

    bool Session::setTrxMaKnobs(size_t track, const std::array<double,8>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setTrxMaKnobs(track, knobs);
    }

    bool Session::setTrxClKnobs(size_t track, const std::array<double,6>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setTrxClKnobs(track, knobs);
    }

    bool Session::setWaveKnobs(size_t track, const std::array<double,8>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setWaveKnobs(track, knobs);
    }

    bool Session::setGranularKnobs(size_t track, const std::array<double,8>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setGranularKnobs(track, knobs);
    }

    bool Session::setMultiKnobs(size_t track, const std::array<double,8>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setMultiKnobs(track, knobs);
    }

    bool Session::poolPut(const uint64_t key, const uint32_t rate, const uint32_t frames, const int16_t* pcm, const uint32_t channels)
    {
        return m_pool.put(key, rate, frames, pcm, channels);
    }

    bool Session::poolDrop(const uint64_t key) { return m_pool.drop(key); }

    // The audio-thread half of an instrument load (the host builds the plan elsewhere and owns it): the track becomes a MULTI track with `knobs`, the engine reads `plan`.
    bool Session::adoptInstrument(const size_t track, MultiPlan* plan, const std::array<double, 8>& knobs)
    {
        if(track >= m_engine.trackCount() || !plan) return false;
        TrackParameters parameters = m_engine.trackParameters(track);
        parameters.machine = MachineType::MdMultiCandidate;
        if(!MultiCandidate::fromKnobs(knobs, parameters.mdGndFamily.multi)) return false;
        syncLiveEditFrame();
        if(!m_engine.setTrackParameters(track, parameters)) return false;
        m_engine.setMultiPlan(track, plan);
        return true;
    }

    // The audio-thread half of a wavetable load: the track becomes a WAVE track with `knobs`, the engine reads the table of `plan`.
    bool Session::adoptWavetable(const size_t track, MultiPlan* plan, const std::array<double, 8>& knobs)
    {
        if(track >= m_engine.trackCount() || !plan || !plan->isWave()) return false;
        TrackParameters parameters = m_engine.trackParameters(track);
        parameters.machine = MachineType::MdWaveCandidate;
        if(!WaveCandidate::fromKnobs(knobs, parameters.mdGndFamily.wave)) return false;
        syncLiveEditFrame();
        if(!m_engine.setTrackParameters(track, parameters)) return false;
        m_engine.setMultiPlan(track, plan);
        return true;
    }

    // The audio-thread half of an instrument load onto a granular track: the track stays granular (GR-WAVE for a wavetable plan, GR-SMP for a sample plan) with its own knobs, the engine reads `plan`.
    bool Session::adoptGranular(const size_t track, MultiPlan* plan, const std::array<double, 8>&)
    {
        if(track >= m_engine.trackCount() || !plan) return false;
        TrackParameters parameters = m_engine.trackParameters(track);
        if(!isGranularMachine(parameters.machine)) return false;
        parameters.machine = plan->isWave() ? MachineType::MdGrWaveCandidate : MachineType::MdGrSmpCandidate;
        syncLiveEditFrame();
        if(!m_engine.setTrackParameters(track, parameters)) return false;
        m_engine.setMultiPlan(track, plan);
        return true;
    }

    int Session::loadInstrument(const size_t track, const int32_t* words, const size_t count)
    {
        if(track >= m_engine.trackCount() || !makeRetiredRoom(1)) return -1;
        size_t missing = 0;
        auto plan = buildMultiPlan(m_pool, words, count, &missing);
        if(!plan) return -1;
        // the track becomes a MULTI (or WAVE) track with the instrument's recipe (decay, level, release); the other knobs keep their values
        MultiPlan* raw = plan.get();
        const auto& before = m_engine.trackParameters(track);
        if(isGranularMachine(before.machine)) { if(!adoptGranular(track, raw, GranularCandidate::defaultKnobs())) return -1; }
        else if(plan->isWave())
        {
            std::array<double, 8> base = WaveCandidate::defaultKnobs();
            if(before.machine == MachineType::MdWaveCandidate) for(size_t i = 0; i < base.size(); ++i) base[i] = double(before.mdGndFamily.wave.words[i] / 128);
            if(!adoptWavetable(track, raw, wavePlanKnobs(*plan, base))) return -1;
        }
        else
        {
            std::array<double, 8> base = MultiCandidate::defaultKnobs();
            if(before.machine == MachineType::MdMultiCandidate) for(size_t i = 0; i < base.size(); ++i) base[i] = double(before.mdGndFamily.multi.words[i] / 128);
            if(!adoptInstrument(track, raw, multiPlanKnobs(*plan, base))) return -1;
        }
        keepPlan(track, std::move(plan));
        return int(missing);
    }

    bool Session::makeRetiredRoom(const size_t needed)
    {
        for(const bool anyAge : {false, true})
        {
            for(size_t i = 0; i < m_retiredCount;)   // a plan retired more than a second of rendering ago is no longer read by anything
            {
                const bool old = anyAge || m_currentFrame - m_retiredPlans[i].atFrame > 48000 * 2;
                if(old && !m_engine.multiPlanInUse(m_retiredPlans[i].plan.get()))
                {
                    if(m_planDisposer)   // the host frees it off the render thread; a full queue keeps it here for a later sweep
                    {
                        if(!m_planDisposer(m_planDisposerContext, m_retiredPlans[i].plan.get())) { ++i; continue; }
                        (void)m_retiredPlans[i].plan.release();
                    }
                    m_retiredPlans[i] = std::move(m_retiredPlans[m_retiredCount - 1]); m_retiredPlans[--m_retiredCount] = RetiredPlan{};
                }
                else ++i;
            }
            if(m_retiredCount + needed <= retiredCapacity) return true;
        }
        return false;
    }

    void Session::keepPlan(const size_t track, std::unique_ptr<MultiPlan> plan)
    {
        // loadInstrument / ensureDefaultSource make room before they build (a full list refuses the load), so the push below always fits.
        if(m_plans[track] && makeRetiredRoom(1)) m_retiredPlans[m_retiredCount++] = {std::move(m_plans[track]), m_currentFrame};
        m_plans[track] = std::move(plan);
        makeRetiredRoom(0);
    }

    bool Session::ensureDefaultSource(const size_t track)
    {
        if(track >= m_engine.trackCount()) return false;
        const MachineType machine = m_engine.trackParameters(track).machine;
        const bool wave = machine == MachineType::MdWaveCandidate || machine == MachineType::MdGrWaveCandidate;
        const bool sample = machine == MachineType::MdMultiCandidate || machine == MachineType::MdGrSmpCandidate;
        if(!wave && !sample) return false;
        const MultiPlan* have = m_engine.multiPlan(track);
        const bool granular = isGranularMachine(machine);
        if(have && (granular || have->isWave() == wave)) return false;   // a granular track reads either kind; WAVE and MULTI each need their own
        if(MultiPlan* shared = m_defaultPlans[wave ? 1 : 0].get())   // prepared: point the track at the shared built-in plan, nothing built or freed here
        {
            if(m_plans[track] && !makeRetiredRoom(1)) return false;
            if(m_plans[track]) m_retiredPlans[m_retiredCount++] = {std::move(m_plans[track]), m_currentFrame};
            m_engine.setMultiPlan(track, shared);
            return true;
        }
        const auto words = wave ? defaultWaveWords() : defaultSampleWords();
        const uint64_t key = wave ? defaultWaveKey : defaultSampleKey;
        if(!m_pool.get(key))
        {
            const auto pcm = wave ? makeDefaultWavePcm() : makeDefaultSamplePcm();
            if(!m_pool.put(key, 44100, uint32_t(pcm.size()), pcm.data())) return false;
        }
        auto plan = buildMultiPlan(m_pool, words.data(), words.size());
        if(!plan || !makeRetiredRoom(1)) return false;
        m_engine.setMultiPlan(track, plan.get());
        keepPlan(track, std::move(plan));
        return true;
    }

    bool Session::buildDefaultPlans()
    {
        for(const bool wave : {false, true})
        {
            auto& slot = m_defaultPlans[wave ? 1 : 0];
            if(slot) continue;
            const auto words = wave ? defaultWaveWords() : defaultSampleWords();
            const uint64_t key = wave ? defaultWaveKey : defaultSampleKey;
            SamplePool pool;   // its own pool: the plan keeps (sample) or copies (wave) the buffer, and the project's pool holds only what the project loaded
            const auto pcm = wave ? makeDefaultWavePcm() : makeDefaultSamplePcm();
            if(!pool.put(key, 44100, uint32_t(pcm.size()), pcm.data())) return false;
            slot = buildMultiPlan(pool, words.data(), words.size());
            if(!slot) return false;
        }
        return true;
    }

    bool Session::setMiVaKnobs(size_t track, const std::array<double,8>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setMiVaKnobs(track, knobs);
    }
    bool Session::setMiPercKnobs(size_t track, const std::array<double,8>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setMiPercKnobs(track, knobs);
    }
    bool Session::setPhysKnobs(size_t track, const std::array<double,8>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setPhysKnobs(track, knobs);
    }
    bool Session::setMiSynthKnobs(size_t track, const std::array<double,8>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setMiSynthKnobs(track, knobs);
    }
    bool Session::setFaustKnobs(size_t track, const std::array<double,8>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setFaustKnobs(track, knobs);
    }

    bool Session::setCircuitKnobs(size_t track, const std::array<double,8>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setCircuitKnobs(track, knobs);
    }

    bool Session::setVa2Knobs(size_t track, const std::array<double,8>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setVa2Knobs(track, knobs);
    }

    bool Session::setChaosKnobs(size_t track, const std::array<double,8>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setChaosKnobs(track, knobs);
    }

    bool Session::setPartialsKnobs(size_t track, const std::array<double,8>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setPartialsKnobs(track, knobs);
    }

    bool Session::setMmKnobs(size_t track, const std::array<double,8>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setMmKnobs(track, knobs);
    }

    bool Session::setMmPage(size_t track, size_t group, const std::array<double,8>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setMmPage(track, group, knobs);
    }

    void Session::setMmDproWave(const uint32_t wave, const int32_t* const words) { m_engine.setMmDproWave(wave, words); }

    bool Session::setMmJoystick(size_t track, const std::array<uint8_t, 4>& position)
    {
        return m_engine.setMmJoystick(track, position);
    }

    bool Session::setMmPortMode(size_t track, int mode)
    {
        return m_engine.setMmPortMode(track, mode);
    }

    bool Session::setMmRouting(size_t track, int outputs, int input)
    {
        return m_engine.setMmRouting(track, outputs, input);
    }

    bool Session::setMmMulti(size_t track, const std::array<double,4>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setMmMulti(track, knobs);
    }

    bool Session::setMmLfo(size_t track, size_t lfo, const std::array<double,8>& values)
    {
        syncLiveEditFrame();
        return m_engine.setMmLfo(track, lfo, values);
    }

    bool Session::setTrxS2Knobs(size_t track, const std::array<double,8>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setTrxS2Knobs(track, knobs);
    }

    bool Session::setE12BdKnobs(size_t track, const std::array<double,8>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setE12BdKnobs(track, knobs);
    }

    bool Session::setE12SingleKnobs(size_t track, const E12Kind kind, const std::array<double,8>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setE12SingleKnobs(track, kind, knobs);
    }

    bool Session::setE12PairKnobs(size_t track, const E12Kind kind, const std::array<double,8>& knobs)
    {
        syncLiveEditFrame();
        return m_engine.setE12PairKnobs(track, kind, knobs);
    }

    bool Session::setGndRawMode(const size_t track, const bool enabled)
    {
        if(track >= m_engine.trackCount()) return false;
        auto parameters = m_engine.trackParameters(track);
        if(parameters.mdGndSinCandidate.rawSource == enabled) return true;
        if(enabled && parameters.machine != MachineType::MdGndSinCandidate) return false;
        syncLiveEditFrame();
        parameters.mdGndSinCandidate.rawSource = enabled;
        return m_engine.setTrackParameters(track, parameters);
    }

	const TrackParameters& Session::trackParameters(const size_t _track) const
	{
		return m_engine.trackParameters(_track);
	}

	bool Session::resetProject()
	{
		if(!m_live || !m_engine.resetProject()) return false;
        makeRetiredRoom(0);
        for(size_t t = 0; t < m_plans.size(); ++t) if(isDefaultPlan(m_engine.multiPlan(t))) m_engine.setMultiPlan(t, nullptr);   // the shared built-in sources stay
        for(size_t t = 0; t < m_plans.size(); ++t) if(m_plans[t])
        {
            m_engine.setMultiPlan(t, nullptr);
            if(m_retiredCount == retiredCapacity) makeRetiredRoom(1);   // after a reset no voice reads a plan; a full list sweeps by "not in use" alone
            if(m_retiredCount < retiredCapacity) m_retiredPlans[m_retiredCount++] = {std::move(m_plans[t]), m_currentFrame};
            else m_plans[t].reset();   // unreachable in practice (no voice reads it after the reset)
        }   // a new project has no instruments
		m_sequencer.prepare(m_engine.sampleRate(), m_engine.trackCount());
		m_sequencer.setMdMode(true);
		m_sequencer.clearNoteTuning();   // CAP3: a new project starts in 12-TET
		m_pendingEventCount = 0;
		m_currentFrame = 0;
        m_tempoBpm = 120.0f;
        m_engine.setMixerTempo(120.0);
        m_finish = {};
        m_limiter = fx::Limiter{}; m_analog.reset(); m_analogIn.reset(); m_front.resetSettings(); if(m_taps) for(auto& bus : m_taps->buses) { bus.daRunning = false; bus.limRunning = false; }
        m_outputGain.snap();
        m_outputSnap = true;   // like prepare(), start at the retained or subsequently loaded gain without a glide
        m_trim.setDb(m_front.trimDb(), m_hostRate > 0 ? m_hostRate : 48000.0); m_trim.snap();   // the host-rate master stages follow the settings that were just cleared (trim, Listen, ceiling, Turbo)
        m_monitor.setMode(static_cast<mix::ListenMode>(m_front.monitorMode()));
        applyLimiter();
        applyFinish();
        resetPerf();
        m_tempoFactor = 1.0;
        if(m_live) resetLiveStream();
		return true;
	}

	PrintResult Session::printNow(const PrintSpec& spec, const double bpm, const std::function<void()>& restore)
	{
		PrintResult out;
		if(!m_live) { out.error = "the session is not prepared"; return out; }
		if(!spec.valid()) { out.error = "the print is not valid"; return out; }
		auto& system = m_engine.mdSample();
		auto& bank = system.bank();
		if(!bank.slotValid(spec.slot)) { out.error = "no such sample slot"; return out; }
		if(spec.hit >= 0 && size_t(spec.hit) >= m_engine.trackCount()) { out.error = "no such hit track"; return out; }
		const double tempo = bpm > 0.0 ? bpm : double(m_tempoBpm);
		const double rate = m_projectRate;
		const size_t frames = print::framesFor(spec.bars, tempo, rate);
		if(frames < 2 * print::fadeOutFrames) { out.error = "the print is too short"; return out; }
		std::vector<float> left(frames, 0.0f), right(frames, 0.0f);
		const bool wasPlaying = m_sequencer.playing();
		// one defined state before and after: the host's reset and project (restore), or the export state when there is no host mirror (a bare session)
		const auto reset = [&] {
			if(restore) restore();
			else { beginExport(); m_engine.mixGraph().dropIdleProcessors(); }
			setTransport(false, float(tempo));
		};
		reset();
		if(!m_engine.printArm(spec.kind, spec.index, left.data(), right.data(), frames))
		{
			reset();
			if(wasPlaying) setTransport(true, float(tempo));
			out.error = "no such print source";
			return out;
		}
		if(spec.hit >= 0)
		{
			Event hit;
			hit.frame = m_currentFrame; hit.track = uint8_t(spec.hit); hit.type = Event::Type::Trigger; hit.velocity = spec.velocity;
			insertEvent(hit);   // the internal frame domain: the same frame whatever the host rate
		}
		else setTransport(true, float(tempo));
		// render on the one engine until the capture is full (host blocks of 128 frames; the capture runs on the internal blocks, so the block size does not matter)
		constexpr size_t host = 128;
		std::vector<float> l(host), r(host);
		const size_t guard = size_t(std::ceil(double(frames) * m_hostRate / rate)) + 64 * host;
		for(size_t done = 0; !m_engine.printFull() && done < guard; done += host)
			if(!render(l.data(), r.data(), host)) break;
		const bool full = m_engine.printFull();
		m_engine.printDisarm();
		reset();   // the print's tail stays out of what plays next
		if(wasPlaying) setTransport(true, float(tempo));
		if(!full) { out.error = "the render stopped before the print was full"; return out; }
		// mono at the sample scale, edges faded, optionally normalised
		std::vector<float> mono(frames);
		float peak = 0.0f;
		for(size_t i = 0; i < frames; ++i)
		{
			const float v = 0.5f * (left[i] + right[i]);
			mono[i] = std::isfinite(v) ? v : 0.0f;
			peak = std::max(peak, std::fabs(mono[i]));
		}
		out.peak = peak;
		print::edgeFades(mono.data(), frames);
		if(spec.flags & PrintSpec::Reverse) std::reverse(mono.begin(), mono.end());   // the exact mirror, sample for sample (the fades go with it)
		float gain = print::sampleScale;
		if((spec.flags & PrintSpec::Normalise) && peak > 1e-9f) gain = float(std::pow(10.0, double(spec.peakDb) / 20.0)) / peak;
		for(auto& v : mono) v = std::clamp(v * gain, -1.0f, 1.0f);
		const auto status = bank.loadPcm(system.tables(), spec.slot, mono.data(), frames, rate, -1);
		if(status != MdSampleStatus::Ok) { out.error = "the slot refused the print"; return out; }
		const auto* region = bank.slot(spec.slot);
		if(!region || region->length <= 0) { out.error = "the slot is empty"; return out; }
		const MdSampleBank::Slice whole{0, region->length, 0};
		(void)bank.setSlices(spec.slot, &whole, 1, true);
		out.frames = frames;
		out.hash = print::fnv(region->words.data(), region->words.size());
		out.ok = true;
		return out;
	}

	void Session::beginExport()
	{
		if(!m_live) return;
		auto& s = *m_live;
		setTransport(false, m_tempoBpm);
		m_pendingEventCount = 0;
		m_currentFrame = 0;
		m_liveHostFrames = 0;
		for(size_t i = 0; i < m_retiredCount; ++i) m_retiredPlans[i].atFrame = 0;
		m_perfEditCount = 0;
		s.returnsEditCount = 0;
		m_pocket.reset();
		m_engine.resetForExport();
		s.returns.reset();
		s.rclock.reset(s.knobs);
		s.wanted = s.plan;
		for(unsigned sec = 0; sec < MdReturnsControlClock::sectionCount; ++sec) s.published[sec] = s.rclock.sectionWordsOf(MdReturnsControlClock::Section(sec));
		s.publishedTempo = LiveReturnsMap::tempoWord(m_tempoBpm);
		s.resampler.reset();
		s.hostInput.reset();
		for(auto& converter : s.trackConverters) converter.reset();
		for(auto& converter : s.trackConvertersR) converter.reset();
		s.inputUnderruns = 0;
		s.clock.reset();
		s.fifoCount = 0;
		s.deltaCount = 0;
		s.faulted = false;
		m_limiter = fx::Limiter{}; m_analog.reset(); m_analogIn.reset(); if(m_taps) for(auto& bus : m_taps->buses) { bus.daRunning = false; bus.limRunning = false; }
		m_outputGain.snap();
		m_outputSnap = true;
		m_trim.snap();
		applyLimiter();
		applyFinish();
		settleReturnsStartup();
		pushLiveOutput();
		primeTaps();
	}

	void Session::setPatternLength(const size_t _track, const size_t _length)
	{
		m_sequencer.setPatternLength(_track, _length);
	}

	void Session::setPatternStep(const size_t _track, const size_t _step, const bool _enabled)
	{
		m_sequencer.setStep(_track, _step, _enabled);
	}

	void Session::setMmArp(const size_t _track, const MmArp& _arp) { m_sequencer.setMmArp(_track, _arp); }
	void Session::setMmTranspose(const size_t _track, const int _semitones, const uint8_t _scale, const uint8_t _key) { m_sequencer.setMmTranspose(_track, _semitones, _scale, _key); }
	void Session::setMmPatternTranspose(const int _semitones)
	{
		m_sequencer.setMmPatternTranspose(_semitones);
		for(size_t track = 0; track < m_engine.trackCount(); ++track)
			if(isMmMachine(m_engine.trackParameters(track).machine)) m_sequencer.setMmTrack(track, true);   // the pattern transpose reaches the Monomachine tracks only
	}

	void Session::setStepProbability(const size_t _track, const size_t _step, const float _probability)
	{
		m_sequencer.setStepProbability(_track, _step, _probability);
	}

	void Session::setStepVelocity(const size_t _track, const size_t _step, const float _velocity)
	{
		m_sequencer.setStepVelocity(_track, _step, _velocity);
	}

	void Session::setStepMicroTiming(const size_t _track, const size_t _step, const int32_t _offsetFrames)
	{
		m_sequencer.setStepMicroTiming(_track, _step, _offsetFrames);
	}

	void Session::setStepRetriggerCount(const size_t _track, const size_t _step, const uint32_t _count)
	{
		m_sequencer.setStepRetriggerCount(_track, _step, _count);
	}

	void Session::setStepRatchet(const size_t _track, const size_t _step, const uint32_t _count, const uint32_t _rate, const int32_t _curve)
	{
		m_sequencer.setStepRatchet(_track, _step, _count, _rate, _curve);
	}

	void Session::setStepRatchetShape(const size_t _track, const size_t _step, const uint32_t _rate, const int32_t _curve)
	{
		m_sequencer.setStepRatchetShape(_track, _step, _rate, _curve);
	}

	void Session::setStepGrace(const size_t _track, const size_t _step, const uint32_t _count, const int32_t _gapFrames, const uint32_t _velocityPercent)
	{
		m_sequencer.setStepGrace(_track, _step, _count, _gapFrames, _velocityPercent);
	}

	void Session::setTrackSpeed(const size_t _track, const uint32_t _speed)
	{
		m_sequencer.setTrackSpeed(_track, _speed);
	}

	bool Session::setStepCondition(const size_t _track, const size_t _step, const uint32_t _kind, const uint32_t _a, const uint32_t _b)
	{
		return _kind < trigConditionCount && m_sequencer.setStepCondition(_track, _step, TrigCondition(_kind), _a, _b);
	}

	void Session::clearStepTrigs(const size_t _track) { m_sequencer.clearStepTrigs(_track); }
	void Session::setFill(const bool _on) { m_sequencer.setFill(_on); }
	bool Session::fill() const { return m_sequencer.fill(); }

	bool Session::setStepLock(const size_t _track, const size_t _step, const LockParameter _parameter,
		const float _value, const bool _active, const uint8_t _layer)
	{
		return m_sequencer.setStepLock(_track, _step, _parameter, _value, _active, _layer);
	}

	void Session::clearStepLocks(const size_t _track)
	{
		m_sequencer.clearStepLocks(_track);
	}

	void Session::setSwing(const float _percent)
	{
		m_sequencer.setSwing(_percent);
	}

	// ---- Machinedrum sequencer fields (docs/SEQUENCER.md (Machinedrum sequencer in the live engine)); stored in every mode, played by the live engine ----
	void Session::setTempoMultiplier(const uint32_t _multiplier)
	{
		m_sequencer.setTempoMultiplier(_multiplier);
		m_tempoFactor = 6.0 / double(Sequencer::ticksPerStep(_multiplier > Sequencer::maxMultiplier ? Sequencer::maxMultiplier : _multiplier));
	}
	void Session::setSwingAmount(const uint32_t _amount) { m_sequencer.setSwingAmount(_amount); }
	void Session::setAccentAmount(const uint32_t _amount) { m_sequencer.setAccentAmount(_amount); }
	void Session::setTrackSwingAmount(const size_t _track, const int32_t _amount) { m_sequencer.setTrackSwingAmount(_track, _amount); }
	void Session::setTrackSwingOwn(const size_t _track, const bool _own) { m_sequencer.setTrackSwingOwn(_track, _own); }
	void Session::setAccentEditAll(const bool _all) { m_sequencer.setAccentEditAll(_all); }
	void Session::setSlideEditAll(const bool _all) { m_sequencer.setSlideEditAll(_all); }
	void Session::setStepAccent(const size_t _track, const size_t _step, const bool _on) { m_sequencer.setStepAccent(_track, _step, _on); }
	void Session::setStepTrigMask(const size_t _track, const size_t _step, const uint8_t _mask) { m_sequencer.setStepTrigMask(_track, _step, _mask); }
	void Session::setStepSlide(const size_t _track, const size_t _step, const bool _on) { m_sequencer.setStepSlide(_track, _step, _on); }
	void Session::setStepSwing(const size_t _track, const size_t _step, const bool _on) { m_sequencer.setStepSwing(_track, _step, _on); }
	void Session::setPatternAccent(const size_t _step, const bool _on) { m_sequencer.setPatternAccent(_step, _on); }
	void Session::setPatternSlide(const size_t _step, const bool _on) { m_sequencer.setPatternSlide(_step, _on); }
	void Session::setPatternSwing(const size_t _step, const bool _on) { m_sequencer.setPatternSwing(_step, _on); }
	void Session::stagePattern(const bool _copyPlaying) { m_sequencer.stagePattern(_copyPlaying); }
	void Session::queuePattern(const int32_t _kit) { m_sequencer.queueStaged(_kit, transportFrame()); }
	void Session::cancelStagedPattern() { m_sequencer.cancelStaged(); }
	void Session::setCurrentKit(const int32_t _kit) { m_sequencer.setCurrentKit(_kit); }

	// The Machinedrum sequencer runs the original's tempo range (30..300 BPM, tempo word = BPM * 24); the LFO speed law and the Echo
	// delay follow the same word.
	float Session::clockBpm(const float _tempo) const
	{
		return m_sequencer.mdMode() ? float(Sequencer::tempoWordForBpm(_tempo)) / 24.0f : _tempo;
	}

	void Session::continueTransport(const float _tempo)
	{
		m_sequencer.continueTransport(_tempo, transportFrame());
		m_tempoBpm = clockBpm(_tempo);
		m_engine.setMixerTempo(m_tempoBpm);
		replanLiveReturns();
		if(m_live) { syncLiveEditFrame(); m_engine.setLiveTempo(m_tempoBpm); }
	}

	void Session::setTransport(const bool _playing, const float _tempo)
	{
		m_sequencer.setTransport(_playing, _tempo, transportFrame());
		m_passes.store(m_sequencer.passes(), std::memory_order_relaxed);	// a start counts anew, before the first block is rendered
        if(_playing) m_engine.resetMultiRoundRobin();
        m_tempoBpm = clockBpm(_tempo);
		m_engine.setMixerTempo(m_tempoBpm);
        replanLiveReturns();
        if(m_live) { syncLiveEditFrame(); m_engine.setLiveTempo(m_tempoBpm); if(!_playing) m_engine.releaseTrackMidiOut(); if(_playing) { refreshControlLockRows(); m_engine.liveTransportStart(); } }
	}

	void Session::setTransportAt(const float _tempo, const double _positionSteps)
	{
		m_sequencer.setTransportAt(_tempo, transportFrame(), _positionSteps);
		m_passes.store(m_sequencer.passes(), std::memory_order_relaxed);	// a start counts anew, before the first block is rendered
        m_engine.resetMultiRoundRobin();
        m_tempoBpm = clockBpm(_tempo);
		m_engine.setMixerTempo(m_tempoBpm);
        replanLiveReturns();
        if(m_live) { syncLiveEditFrame(); m_engine.setLiveTempo(m_tempoBpm); refreshControlLockRows(); m_engine.liveTransportStart(); }
	}

	bool Session::allNotesOff()
	{
		return allNotesOff(currentFrame());
	}

	bool Session::allNotesOff(const uint64_t _frame)
	{
		return submit({_frame, 0, Event::Type::AllNotesOff});
	}

	bool Session::multiTrigNote(const uint64_t _frame, const int _note, const float _velocity, const bool _on)
	{
		if(_note < 0 || _note > 127 || !std::isfinite(_velocity)) return false;
		bool any = false;
		for(size_t track = 0; track < m_engine.trackCount() && track < m_multiJoin.size(); ++track)
		{
			if(!m_multiJoin[track]) continue;
			Event event{_frame, static_cast<uint8_t>(track), _on ? Event::Type::Trigger : Event::Type::NoteOff, _on ? _velocity : 1.0f};
			event.note = static_cast<int16_t>(_note);
			event.semitones = noteSemitones(_note);
			event.flags = Event::multiTrig;
			any = submit(event) || any;
		}
		return any;
	}

	bool Session::playNote(const uint64_t _frame, const size_t _track, const int _note, const float _velocity, const bool _on, const float _semitones)
	{
		if(_track >= m_engine.trackCount() || _note < 0 || _note > 127) return false;
		Event event{_frame, static_cast<uint8_t>(_track), _on ? Event::Type::Trigger : Event::Type::NoteOff};
		if(_on) { event.velocity = _velocity; event.semitones = std::isfinite(_semitones) ? _semitones : noteSemitones(_note); }
		event.note = static_cast<int16_t>(_note);
		event.flags = Event::liveNote;
		return submit(event);
	}

	bool Session::submit(Event _event)
	{
        if(!m_live) return false;
        // Host frame in, internal frame stored; a late event lands at the render frontier.
        uint64_t internal = 0;
        if(m_live->faulted || !validResearchEvent(_event) ||
           !m_live->clock.hostEventToInternal(_event.frame, internal) ||
           internal >= maximumRecoveredFrame) return false;
        _event.frame = std::max(internal, m_currentFrame);
        return insertEvent(_event);
	}

    void Session::collectEvents(Event* sequenceScratch, Event* merged, size_t capacity, size_t frames,
                                size_t& pendingCount, size_t& renderCount)
    {
        const auto endFrame = m_currentFrame + frames;
        pendingCount = 0;
        while(pendingCount < m_pendingEventCount && m_pendingEvents[pendingCount].frame < endFrame)
            ++pendingCount;
        size_t sequencedCount = 0;
        if(m_live && (m_pocketSettings.enabled || m_pocket.busy()))
        {
            // The pocket layer: the exact scheduler's events with the step of each, moved and held back as the layer decides (docs/SEQUENCER.md (Clock and pocket) 2.4).
            const size_t raw = m_sequencer.appendEvents(m_currentFrame, endFrame, m_live->pocketRaw.data(), maximumRenderedEvents, m_live->pocketSteps.data());
            feedTrigs(m_live->pocketRaw.data(), m_live->pocketSteps.data(), raw);
            sequencedCount = m_pocket.process(m_pocketSettings, m_sequencer, m_live->pocketRaw.data(), m_live->pocketSteps.data(), raw, m_currentFrame, endFrame, sequenceScratch, maximumRenderedEvents);
        }
        else if(m_live)
        {
            sequencedCount = m_sequencer.appendEvents(m_currentFrame, endFrame, sequenceScratch, maximumRenderedEvents, m_live->pocketSteps.data());
            feedTrigs(sequenceScratch, m_live->pocketSteps.data(), sequencedCount);
        }
        else sequencedCount = m_sequencer.appendEvents(m_currentFrame, endFrame, sequenceScratch, maximumRenderedEvents);
        size_t pendingIndex = 0, sequencedIndex = 0;
        renderCount = 0;
        while(renderCount < capacity && (pendingIndex < pendingCount || sequencedIndex < sequencedCount))
        {
            const bool usePending = sequencedIndex == sequencedCount ||
                (pendingIndex < pendingCount && m_pendingEvents[pendingIndex].frame <= sequenceScratch[sequencedIndex].frame);
            merged[renderCount++] = usePending ? m_pendingEvents[pendingIndex++] : sequenceScratch[sequencedIndex++];
        }
    }

    void Session::consumeEvents(size_t pendingCount, size_t frames)
    {
        for(size_t i = pendingCount; i < m_pendingEventCount; ++i)
            m_pendingEvents[i-pendingCount] = m_pendingEvents[i];
        m_pendingEventCount -= pendingCount;
        m_currentFrame += frames;
    }

    bool Session::validResearchEvent(const Event& event)
    {
        return (event.type == Event::Type::AllNotesOff || event.track < m_engine.trackCount()) &&
            unsigned(event.type) <= unsigned(Event::Type::NoteOff) &&
            (event.type != Event::Type::SetParameterLock ||
             (isLockParameter(event.parameter) && (unsigned(event.parameter) <= unsigned(LockParameter::MdGndRampDecay) ||
               rawGndLockSlotIndex(event.parameter) >= 4 ||
               (event.parameter >= LockParameter::MdLfoSpeed && event.parameter <= LockParameter::MdLfoMix) ||
               (event.parameter >= LockParameter::MmPageLockFirst && event.parameter <= LockParameter::MmPageLockLast)) &&
              (!isRawGndLockParameter(event.parameter) || validRawGndKnobValue(event.value)))) &&
            std::isfinite(event.velocity) && std::isfinite(event.value) && std::isfinite(event.semitones);
    }

	bool Session::insertEvent(const Event& _event)
	{
		if(m_pendingEventCount == m_pendingEvents.size())
			return false;
		size_t position = m_pendingEventCount++;
		while(position > 0 && m_pendingEvents[position - 1].frame > _event.frame)
		{
			m_pendingEvents[position] = m_pendingEvents[position - 1];
			--position;
		}
		m_pendingEvents[position] = _event;
        return true;
	}
}

namespace fna
{
    ReturnsMasterCandidate::Plan Session::defaultLivePlan()
    {
        // The research fixture plan used by the recovered-chain tests: raw words, not a UI mapping.
        ReturnsMasterCandidate::Plan p;
        p.echo.feedback = 3500000; p.echo.lowpass = 5000000; p.echo.level = 3000000;
        p.echo.crossfeed = 1400000;
        p.reverb.highpass = 2000; p.reverb.lowpass = 4000000;
        p.reverb.level = 1500000; p.reverb.gateBlocks = 0x7fffff;
        p.reverb.echoFeed = 2500000; p.reverb.predelayWords = 0;
        for(size_t j = 0; j < 5; ++j) p.reverb.diffusion[j] = {int32_t(1100000 + j*50000), uint32_t(17 + j*2)};
        for(size_t j = 0; j < 6; ++j) p.reverb.tank[j] = {3000000, 4000000, uint32_t(128 + j*32)};
        p.eq.gain = 131072;
        p.dynamix = {4623, 462, 65536, 100000, 0, 250053, 1984338, 179903, 2356096, 721653, 66576};
        return p;
    }

    bool Session::prepare(const double hostRate, const double projectRate, const ReturnsMasterCandidate::Plan& plan,
                              const DynamixStartup startup, const uint32_t detectorSeed, const size_t tracks)
    {
        if(startup != DynamixStartup::Original && startup != DynamixStartup::ControlledSeed) return false;
        if(projectRate != Engine::internalRate) return false;   // R2: the project loop exists, the non-44.1 path is enabled in R3 (docs/HOSTING.md (Project rate: the any-rate mixer (R0-R6)))
        const size_t trackTotal = tracks ? tracks : m_engine.trackCount();
        if(!validTrackCount(trackTotal)) return false;
        if(!buildDefaultPlans()) return false;   // the WAVE / MULTI built-in sources (once), ready before a machine select on the render thread asks for them
        auto next = std::make_unique<LiveState>();
        if(!next->resampler.prepare(hostRate) || !next->clock.prepare(hostRate) || !next->hostInput.prepare(hostRate) || !next->deltaResampler.prepare(hostRate)) return false;
        constexpr double internalRate = Engine::internalRate;
        next->trackConverters.resize(trackTotal);
        for(auto& converter : next->trackConverters) if(!converter.prepare(uint32_t(internalRate), uint32_t(projectRate), 1)) return false;
        next->trackConvertersR.resize(trackTotal);
        for(auto& converter : next->trackConvertersR) if(!converter.prepare(uint32_t(internalRate), uint32_t(projectRate), 1)) return false;
        if(!next->modulationSource.prepare(internalRate, 0)) return false;
        next->plan = plan;
        next->wanted = plan;
        next->rclock.reset(LiveReturnsMap::defaultKnobs());
        for(unsigned sec = 0; sec < MdReturnsControlClock::sectionCount; ++sec) next->published[sec] = next->rclock.sectionWordsOf(MdReturnsControlClock::Section(sec));
        next->startup = startup;
        next->seed = detectorSeed;
        // A first prepare works on the Session's own (never prepared) engine and sequencer; only a re-prepare builds a copy to swap in, so a failure keeps the
        // running one. The copy of a prepared 128-track engine, beside its original, is what the fixed WASM heap cannot hold (docs/PERFORMANCE.md "Memory").
        const bool inPlace = !m_live;
        std::unique_ptr<Engine> engineCopy;
        if(!inPlace) engineCopy = std::make_unique<Engine>(m_engine);
        Engine* engine = inPlace ? &m_engine : engineCopy.get();
        if(!engine->prepare(internalRate, trackTotal) || !engine->setLiveBlockMode(true) || !engine->setProjectRate(projectRate)) return false;
        engine->setRestHoldFrames(m_restHoldFrames);   // rest below hearing (product default one second, a test may set 0)
        // Delay (return 0) and Reverb (return 1) are return nodes of the graph; the sends 0 and 1 of every track feed them.
        if(!engine->addReturn(0, mix::kindDelay, true) || !engine->addReturn(1, mix::kindReverb, true)) return false;
        if(!next->returns.prepare(static_cast<DelayReturn*>(engine->mixGraph().processor(engine->mixGraph().returnNode(0))),
                                  static_cast<ReverbReturn*>(engine->mixGraph().processor(engine->mixGraph().returnNode(1))),
                                  internalRate, plan, detectorSeed, startup == DynamixStartup::Original)) return false;
        next->echoFeedSent = next->returns.echoFeed();
        engine->mixerSendFactor(true, engine->mixGraph().returnNode(0), 1, next->echoFeedSent, false);
        std::unique_ptr<Sequencer> sequencerCopy;
        if(!inPlace) sequencerCopy = std::make_unique<Sequencer>(m_sequencer);
        Sequencer* sequencer = inPlace ? &m_sequencer : sequencerCopy.get();
        sequencer->prepare(internalRate, trackTotal);
        sequencer->setMdMode(true);   // the live engine plays the Machinedrum sequencer (docs/SEQUENCER.md (Machinedrum sequencer in the live engine))
        if(!inPlace) { m_engine = std::move(*engine); m_sequencer = *sequencer; }
        m_engine.setStreams(&m_streams); m_engine.setStreamOfflineWait(m_streamWait, m_streamWaitContext);   // the streaming core outlives the engine it serves
        next->repeat.prepare();
        if(!m_front.prepare(internalRate)) return false;
        m_live = std::move(next);
        m_deltaWanted = false; m_deltaWet = 0.0f; m_deltaTap.clear();   // M45: a Delta is a monitor state, a prepare ends it
        m_engine.mixGraph().setDeltaTap(nullptr);
        m_engine.mixGraph().setSummingDelta(false);
        m_front.setDeltaTap(nullptr, -1);
        resetPerf();
        m_pendingEventCount = 0;
        m_currentFrame = 0;
        m_liveHostFrames = 0;
        m_tempoBpm = 120.0f;
        m_engine.setMixerTempo(120.0);
        m_hostRate = hostRate;
        m_projectRate = projectRate;
        enableSnapshot(m_snapOn, m_snapRate);   // the record cadence follows the host rate
        m_engine.setFxMask(m_fxMask);
        m_limiter = fx::Limiter{}; m_analog.reset(); m_analogIn.reset(); if(m_taps) for(auto& bus : m_taps->buses) { bus.daRunning = false; bus.limRunning = false; }
        m_outputGain.setRate(44100.0);
        m_outputGain.snap();
        m_outputSnap = true;   // the first host call starts at the gain that was set, without a glide
        m_trim.setDb(m_front.trimDb(), hostRate); m_trim.snap();
        if(!m_monitor.prepare(hostRate)) return false;
        m_monitor.setMode(static_cast<mix::ListenMode>(m_front.monitorMode()));
        { const auto mask = m_loudness.mask(); m_loudness.prepare(hostRate); m_loudness.setMask(mask); m_preLoudness.prepare(hostRate); m_preLoudness.setMask(mask); }   // M14: the subscription survives a prepare
        applyFinish();
        settleReturnsStartup();
        pushLiveOutput();
        // Taps survive a prepare: the buses are rebuilt for the new host rate.
        if(m_taps) configureTapBuses(m_taps->buses.size());
        syncTapMasks();
        return true;
    }

    // ---- Track taps ------------------------------------------------------------------------------------------------

    bool Session::configureTapBuses(const size_t count)
    {
        if(count > maxTapBuses) return false;
        if(count == 0) { m_taps.reset(); syncTapMasks(); return true; }
        if(!m_live) return false;
        auto taps = std::make_unique<TapState>();
        taps->buses.resize(count);
        for(auto& bus : taps->buses) if(!bus.resampler.prepare(m_hostRate)) return false;
        m_taps = std::move(taps);
        syncTapAnalog(true);
        applyLimiter();   // the pair limiters take the main limiter's state
        primeTaps();
        syncTapMasks();
        return true;
    }

    size_t Session::tapBusCount() const { return m_taps ? m_taps->buses.size() : 0; }

    bool Session::setTrackRoute(const size_t track, const size_t bus, const bool alsoInMain)
    {
        if(track >= m_engine.trackCount() || bus > tapBusCount()) return false;
        m_tapBusOfTrack[track] = uint8_t(bus);
        m_tapKeep[track] = bus != 0 && alsoInMain;
        syncTapMasks();
        return true;
    }

    // The converter's level step, one implementation for the main out and every extra pair (a one-pole glide, no libm per sample).
    void Session::applyDaGain(float& gain, const float target, float* left, float* right)
    {
        for(size_t n = 0; n < 32; ++n) { gain += (target - gain) * (1.0f / 64.0f); left[n] *= gain; right[n] *= gain; }
    }

    // Every pair's converter follows the main one's circuit parameters and ANALOG switch (control rate; the stages are prepared).
    void Session::syncTapAnalog(const bool withParams)
    {
        if(!m_taps) return;
        for(auto& bus : m_taps->buses)
        {
            if(withParams) { bus.analog.configure(m_analog.params()); bus.daRunning = false; }
            bus.analog.setEnabled(m_analog.enabled());
        }
    }

    void Session::syncTapMasks()
    {
        TrackMask tap, remove;
        if(m_taps)
            for(size_t track = 0; track < m_tapBusOfTrack.size(); ++track)
                if(m_tapBusOfTrack[track] != 0 && m_tapBusOfTrack[track] <= m_taps->buses.size())
                {
                    tap.set(track);
                    if(!m_tapKeep[track]) remove.set(track);
                }
        m_engine.setTrackTaps(tap, remove);
    }

    // A fresh stream: the taps hold the 32-frame block the main path primes with, plus the 16 frames of the Dynamix lookahead.
    void Session::primeTaps()
    {
        if(!m_taps) return;
        for(auto& bus : m_taps->buses)
        {
            bus.resampler.reset();
            bus.left.fill(0.0f); bus.right.fill(0.0f);
            bus.count = TapState::primeFrames;
            bus.limiter.reset(); bus.limHold = 0; bus.limRunning = false;
            bus.analog.reset(); bus.daRunning = false; bus.daHold = 0;
        }
    }

    // After an engine block: the routed tracks of each bus are summed into the bus fifo.
    void Session::pushTapBlock()
    {
        if(!m_taps) return;
        auto& taps = *m_taps;
        for(auto& block : taps.block) for(auto& channel : block) channel.fill(0.0f);
        std::array<bool, maxTapBuses> used{};
        for(size_t track = 0; track < m_tapBusOfTrack.size() && track < m_engine.trackCount(); ++track)   // a route past the prepared track count is stale (review L3)
        {
            const size_t bus = m_tapBusOfTrack[track];
            if(bus == 0 || bus > taps.buses.size()) continue;
            const float* l = m_engine.liveTrackTap(track, 0);
            const float* r = m_engine.liveTrackTap(track, 1);
            used[bus - 1] = true;
            for(size_t n = 0; n < 32; ++n) { taps.block[bus - 1][0][n] += l[n]; taps.block[bus - 1][1][n] += r[n]; }
        }
        // A mixer bus (or track) routed to the output pair p (MixGraph::pairDest, "out-N" in the page) is delivered on tap bus p + 1 beside the routed tracks.
        for(size_t index = 0; index < taps.buses.size(); ++index)
        {
            const float* l = m_engine.busPair(index, 0);
            if(l == nullptr || !m_engine.mixGraph().pairActive(index)) continue;
            const float* r = m_engine.busPair(index, 1);
            used[index] = true;
            for(size_t n = 0; n < 32; ++n) { taps.block[index][0][n] += l[n]; taps.block[index][1][n] += r[n]; }
        }
        for(size_t index = 0; index < taps.buses.size(); ++index)
        {
            auto& bus = taps.buses[index];
            // Order on an extra pair: bus -> DA + ANALOG -> out. An unused pair skips the converter entirely; a pair coming into use starts from a clean stage.
            if(used[index]) bus.daHold = TapState::daHoldBlocks;
            if(bus.daHold > 0)
            {
                --bus.daHold;
                const float target = bus.analog.enabled() ? m_daOnGain : m_daOffGain;
                if(!bus.daRunning) { bus.analog.reset(); bus.daGain = target; bus.daRunning = true; }
                // The pair's DA + ANALOG is a word-scale stage like the main one: the mix-level pair goes down mixToWord, the make-up (+20 dB on the word scale) brings it up.
                for(size_t n = 0; n < 32; ++n) { taps.block[index][0][n] *= mix::mixToWord; taps.block[index][1][n] *= mix::mixToWord; }
                bus.analog.process(taps.block[index][0].data(), taps.block[index][1].data(), 32);
                if(m_daMakeupDb != 0.0) applyDaGain(bus.daGain, target, taps.block[index][0].data(), taps.block[index][1].data());
                ++bus.daBlocks;
            }
            else bus.daRunning = false;
            if(bus.count + 32 > bus.left.size()) continue;   // cannot happen: the host chunk is bounded; never overrun
            std::copy(taps.block[index][0].begin(), taps.block[index][0].end(), bus.left.begin() + bus.count);
            std::copy(taps.block[index][1].begin(), taps.block[index][1].end(), bus.right.begin() + bus.count);
            bus.count += 32;
        }
    }

    void Session::setFxMask(const uint32_t mask)
    {
        m_fxMask = mask & fx::FeatureAll;
        m_engine.setFxMask(m_fxMask);
        applyFinish();
    }

    void Session::setAnalogOut(const bool on, const AnalogOutParams& params, const AnalogInParams& input)
    {
        m_analog.configure(params);
        m_analog.setEnabled(on);
        syncTapAnalog(true);
        m_analogIn.configure(input);
        m_analogIn.setEnabled(on);
    }

    void Session::setFinishParams(const fx::FinishParams& params)
    {
        m_finish = params;
        m_finish.limiterCeil = fx::knob(params.limiterCeil);
        m_finish.limiterRel = fx::knob(params.limiterRel);
        m_finish.width = std::isfinite(params.width) ? std::round(std::clamp(params.width, 0.0f, 200.0f)) : 100.0f;
        m_finish.bassMono = std::min<uint8_t>(params.bassMono, 3);
        applyFinish();
    }

    // The edition mask turns a stage off without forgetting its settings.
    void Session::applyFinish()
    {
        auto effective = m_finish;
        if(!(m_fxMask & fx::FeatureLimiter)) effective.limiterOn = false;
        if(!(m_fxMask & fx::FeatureWidth)) { effective.width = 100.0f; effective.bassMono = 0; }
        m_front.setLegacyImage(effective.width, effective.bassMono == 0 ? 0.0f : effective.bassMono == 1 ? 80.0f : effective.bassMono == 2 ? 120.0f : 200.0f);
        applyLimiter();
    }

    // The host-rate limiter is the finish Limiter (when the edition has it and it is on), and also the output gain's safety: while
    // the gain is above 0 dB it is on with a ceiling of at most -1 dBFS, whatever the edition mask says (docs/MIXER.md (OUTPUT and ANALOG)).
    void Session::applyLimiter()
    {
        auto effective = m_finish;
        if(!(m_fxMask & fx::FeatureLimiter)) effective.limiterOn = false;
        m_outputLimiterOn = m_outputGain.needsLimiter();
        if(m_outputLimiterOn)
        {
            effective.limiterCeil = effective.limiterOn ? std::min(effective.limiterCeil, fx::outputLimiterCeilKnob()) : fx::outputLimiterCeilKnob();
            effective.limiterOn = true;
        }
        else if(m_daMakeupDb > 0.0 && !effective.limiterOn)
        {   // the DA + ANALOG converter lifts the internal level for the host: the output is never unlimited, whatever the project's old Limiter switch or the edition says
            effective.limiterCeil = fx::outputLimiterCeilKnob();
            effective.limiterOn = true;
        }
        // The ceiling is -1 dBTP at most, whatever the Master ceiling, the legacy CEIL knob or Turbo say (Radek, 2026-10-28; 2026-10-26: the old knob default of -0.19 let the DA + ANALOG gain through to the host). A lower Master ceiling still wins.
        const double ceilDb = std::min(m_front.limiterCeilSet() ? m_front.limiterCeilDb() : -12.0 + 12.0 * double(effective.limiterCeil) / 127.0, fx::outputLimiterCeilDb);
        const double rate = m_hostRate > 0 ? m_hostRate : 48000.0;
        const bool turbo = m_front.limiterTurbo() && effective.limiterOn;
        m_limiter.configure(effective, rate, ceilDb, turbo);
        // Every extra output pair has the same limiter behind its own DA + ANALOG stage (gain staging: a pair is never unlimited either).
        if(m_taps) for(auto& bus : m_taps->buses) bus.limiter.configure(effective, rate, ceilDb, turbo);
    }

    void Session::setOutputGainStep(const int step)
    {
        m_outputGain.setStep(fx::clampOutputGainStep(step));
        applyLimiter();
    }

    ReturnsMasterCandidate::Plan Session::defaultLiveReturnsPlan(const TableSource source)
    {
        ReturnsMasterCandidate::Plan plan;
        LiveReturnsMap::plan(LiveReturnsMap::defaultKnobs(), 120.0, plan, source);
        return plan;
    }

    // The panel is converted from its knobs, so a change of the lookup source plans it again.
    void Session::setTableSource(const TableSource requested)
    {
        const TableSource source = effectiveTableSource(requested);
        const bool changed = source != m_engine.tableSource();
        m_engine.setTableSource(source);
        if(changed && m_live && !m_live->faulted)
        {
            // Another lookup source converts the words of this moment again, all four sections at once.
            auto& s = *m_live;
            for(unsigned sec = 0; sec < MdReturnsControlClock::sectionCount; ++sec)
            {
                const auto words = s.rclock.sectionWordsOf(MdReturnsControlClock::Section(sec));
                if(LiveReturnsMap::sectionFromWords(MdReturnsControlClock::Section(sec), words, s.publishedTempo, source, s.wanted))
                    s.published[sec] = words;
            }
            queueLiveReturnsPlan(s.wanted);
        }
    }

    bool Session::liveFaulted() const { return m_live && m_live->faulted; }

    // The recovery action of the designed fault state (review M2): clears the latch and restarts the live stream. Control side only.
    bool Session::recoverLive()
    {
        if(!m_live) return false;
        resetLiveStream();
        m_returnsFaultRun = 0;
        return !m_live->faulted;
    }

    // ---- MID and CTR machines ----

    bool Session::setControlMachine(const size_t track, const Engine::ControlRole role, const unsigned midiChannel)
    {
        if(!m_live || track >= m_engine.trackCount()) return false;
        syncLiveEditFrame();
        if(!m_engine.setControlRole(track, role, midiChannel)) return false;
        m_sequencer.setControlTrack(track, role == Engine::ControlRole::None ? Sequencer::ControlKind::None :
            role == Engine::ControlRole::Midi ? Sequencer::ControlKind::Midi : Sequencer::ControlKind::Ctr);
        m_engine.setControlLockRows(track, m_sequencer.controlLockRows(track));
        return true;
    }

    // The parameters a CTR machine has locks on, read when the sequence starts (the locks may have been edited since the role was set).
    void Session::refreshControlLockRows()
    {
        for(size_t t = 0; t < m_engine.trackCount(); ++t)
            if(m_engine.controlRole(t) != Engine::ControlRole::None) m_engine.setControlLockRows(t, m_sequencer.controlLockRows(t));
    }

    void Session::setControlParam(const size_t track, const unsigned parameter, const unsigned value) { m_engine.setControlParam(track, parameter, value); }

    void Session::editControlParam(const size_t track, const unsigned parameter, const unsigned value)
    {
        syncLiveEditFrame();
        m_engine.editControlParam(track, parameter, value);
    }

    size_t Session::takeMidiOut(HostMidi* const out, const size_t capacity)
    {
        if(!m_live || !out) return 0;
        const auto& queue = m_engine.midiOut();
        const uint64_t latency = liveLatencyHostFrames();
        size_t n = 0;
        while(n < queue.size() && n < capacity)
        {
            const auto& m = queue.at(n);
            // internal frame -> host frame (rounded up), plus the latency of the audio path
            const uint64_t host = uint64_t(std::ceil(double(m.frame) * m_hostRate / Engine::internalRate)) + latency;
            if(host >= m_liveHostFrames) break;
            out[n] = {host, m.status, m.data1, m.data2, m.size, m.track};
            ++n;
        }
        m_engine.consumeMidiOut(n);
        return n;
    }

    Session::SongPosition Session::songPosition() const
    {
        SongPosition result;
        if(!m_live) return result;
        // the host horizon as an exact internal frame (liveHorizon rounds up to a whole one)
        const double horizon = std::max(double(m_liveHostFrames) * Engine::internalRate / double(m_live->clock.position().hostRate), double(m_currentFrame));
        const auto position = m_sequencer.songPosition(horizon);
        if(!position.valid) return result;
        result.valid = true;
        result.playing = position.playing;
        result.quarters = position.quarters;
        result.bpm = position.quartersPerFrame * double(Engine::internalRate) * 60.0;
        result.latencyHostFrames = liveLatencyHostFrames() + pocketLatencyHostFrames();
        return result;
    }

    void Session::setPocket(const Pocket::Settings& _settings)
    {
        Pocket::Settings s = _settings;
        const auto finite = [](const float v, const float lo, const float hi, const float fallback) { return std::isfinite(v) ? std::min(std::max(v, lo), hi) : fallback; };
        s.feel = finite(s.feel, -1.0f, 1.0f, 0.0f);
        s.tight = finite(s.tight, 0.0f, 1.0f, 0.0f);
        s.ensemble = finite(s.ensemble, 0.0f, 1.0f, 0.3f);
        s.correction = finite(s.correction, 0.0f, 1.0f, 0.5f);
        for(auto& role : s.placement)
        {
            role[0] = finite(role[0], -50.0f, 0.0f, 0.0f);
            role[1] = finite(role[1], 0.0f, 50.0f, 0.0f);
        }
        if(unsigned(s.strategy) > unsigned(Pocket::Strategy::Anchor)) s.strategy = Pocket::Strategy::Anchor;
        for(auto& role : s.roles) if(role > uint8_t(Pocket::Role::None) && role != Pocket::autoRole) role = Pocket::autoRole;
        m_pocketSettings = s;
    }

    uint32_t Session::pocketLatencyHostFrames() const
    {
        if(!m_pocketSettings.enabled || !m_live || m_hostRate <= 0.0) return 0;
        return uint32_t(std::ceil(double(Pocket::preDelayFrames) * m_hostRate / Engine::internalRate));
    }

    uint32_t Session::liveLatencyHostFrames() const
    { return m_live ? m_live->resampler.totalLatencyHostFrames(ReturnsMasterCandidate::adapterLatencyFrames +
                                                              ReturnsMasterCandidate::dynamixLatencyFrames + m_front.slotLatencyFrames() + m_analog.latencyFrames() + m_engine.busInsertLatencyFrames()) + (m_limiter.on() ? uint32_t(m_limiter.latencyFrames()) : 0u) : 0; }

    uint32_t Session::liveInputLatencyHostFrames() const
    {
        return m_live ? m_live->resampler.totalLatencyHostFrames(ReturnsMasterCandidate::adapterLatencyFrames +
            ReturnsMasterCandidate::dynamixLatencyFrames + m_analog.latencyFrames() + m_analogIn.latencyFrames() + uint32_t(InpCandidate::inputLagFrames) + m_live->hostInput.latencyInternalFrames()) + (m_limiter.on() ? uint32_t(m_limiter.latencyFrames()) : 0u) : 0;
    }

    uint32_t Session::liveInputUnderruns() const { return m_live ? m_live->inputUnderruns : 0; }

    bool Session::setLivePlan(const ReturnsMasterCandidate::Plan& plan)
    {
        if(!m_live || m_live->faulted || !applyReturnsPlan(plan)) return false;
        m_live->plan = plan;
        m_live->wanted = plan;
        return true;
    }

    uint32_t Session::liveReturnsRetries() const { return m_live ? m_live->returnsRetries : 0; }

    LiveReturnsMap::Knobs Session::liveReturnsKnobs() const
    { return m_live ? m_live->knobs : LiveReturnsMap::defaultKnobs(); }

    // Stamps a prepared plan with the host horizon. Edits that share a frame, and edits beyond the
    // small bounded queue, replace the newest entry: only the latest plan up to a block start matters.
    void Session::queueLiveReturnsPlanAt(const uint64_t frame, const ReturnsMasterCandidate::Plan& plan)
    {
        auto& s = *m_live;
        if(s.returnsEditCount > 0 && (s.returnsEdits[s.returnsEditCount - 1].frame == frame ||
                                      s.returnsEditCount == LiveState::maximumReturnsEdits))
            --s.returnsEditCount;
        s.returnsEdits[s.returnsEditCount++] = {frame, plan};
    }

    // The panel values are targets of the CPU's smoother; the DSP words follow when each section's writer runs
    // (MdReturnsControlClock, applied at the block starts in applyLiveReturnsEdits).
    bool Session::setLiveReturnsKnobs(const LiveReturnsMap::Knobs& knobs)
    {
        if(!m_live || m_live->faulted || !LiveReturnsMap::valid(knobs)) return false;
        const uint64_t frame = liveHorizon();
        for(size_t i = 0; i < knobs.size(); ++i)
            if(knobs[i] != m_live->knobs[i]) m_live->rclock.edit(frame, unsigned(i), knobs[i]);
        m_live->knobs = knobs;
        m_live->tempoWord = LiveReturnsMap::tempoWord(m_tempoBpm);
        return true;
    }

    bool Session::setLiveReturnsKnob(const size_t index, const uint32_t value)
    {
        if(!m_live || index >= LiveReturnsMap::knobCount || value > 127) return false;
        auto knobs = m_live->knobs;
        knobs[index] = uint8_t(value);
        return setLiveReturnsKnobs(knobs);
    }

    // The Echo delay depends on the tempo word, which the Echo writer reads each time it runs.
    void Session::replanLiveReturns()
    {
        if(!m_live || m_live->faulted || !std::isfinite(m_tempoBpm)) return;
        m_live->tempoWord = LiveReturnsMap::tempoWord(m_tempoBpm);
    }

    // Called at the start of a 32-frame block, before its input is fed: the latest edit stamped at or
    // before this block wins. A plan the candidate cannot take yet (Echo transition rules) stays queued.
    void Session::applyLiveReturnsEdits()
    {
        auto& s = *m_live;
        // The panel's smoother passes and section writers up to this block start; a writer whose words (or, for the
        // Echo, tempo) did not change since its last publication leaves the plan alone.
        s.rclock.advanceTo(m_currentFrame, [&](const MdReturnsControlClock::Section section, const uint64_t frame)
        {
            const auto words = s.rclock.sectionWordsOf(section);
            const bool tempoChanged = section == MdReturnsControlClock::Echo && s.tempoWord != s.publishedTempo;
            if(words == s.published[section] && !tempoChanged) return;
            if(!LiveReturnsMap::sectionFromWords(section, words, s.tempoWord, m_engine.tableSource(), s.wanted)) return;
            s.published[section] = words;
            if(section == MdReturnsControlClock::Echo) s.publishedTempo = s.tempoWord;
            queueLiveReturnsPlanAt(frame, s.wanted);
        });
        size_t due = 0;
        while(due < s.returnsEditCount && s.returnsEdits[due].frame <= m_currentFrame) ++due;
        if(due == 0) return;
        size_t drop = due;
        if(applyReturnsPlan(s.returnsEdits[due - 1].plan)) { s.plan = s.returnsEdits[due - 1].plan; s.headAttempts = 0; }
        else if(++s.headAttempts < LiveState::maximumReturnsAttempts) { ++s.returnsRetries; drop = due - 1; }
        else s.headAttempts = 0; // permanently refused (another topology): give up on it
        if(drop == 0) return;
        for(size_t i = drop; i < s.returnsEditCount; ++i) s.returnsEdits[i - drop] = s.returnsEdits[i];
        s.returnsEditCount -= drop;
    }

    uint64_t Session::liveHorizon() const
    {
        uint64_t internal = 0;
        if(!m_live || !m_live->clock.hostEventToInternal(m_liveHostFrames, internal)) return m_currentFrame;
        return std::max(internal, m_currentFrame);
    }

    // Output block j+1 is already determined once input block j has been fed, so the FIFO runs
    // one block ahead of the source: the output the host consumes never needs input beyond
    // the host horizon, and the 88-internal-frame latency (32 + 16 + 40) holds.
    void Session::pushLiveOutput(cost::Lap* const spent)
    {
        auto& s = *m_live;
        const auto& block = s.returns.master().ready();
        for(size_t n = 0; n < 32; ++n)
        {
            s.fifoLeft[s.fifoCount + n] = float(block[n][0]);
            s.fifoRight[s.fifoCount + n] = float(block[n][1]);
        }
        // Stereo slot (M11, replaces fx::Width): Mono below and Enhance, then the correlation and removed-side meters.
        m_front.processImage(s.fifoLeft.data() + s.fifoCount, s.fifoRight.data() + s.fifoCount, 32);
        m_meters.put(MeterBank::correlation, m_front.correlation());
        m_meters.raise(MeterBank::removedSide, m_front.removedSide() * mix::wordToMix);
        m_meters.raise(MeterBank::deEsserGr, m_front.deEsserGr());
        m_meters.raise(MeterBank::stageOut + 6, m_front.stagePeak(5) * mix::wordToMix); m_meters.raise(MeterBank::stageOut + 7, m_front.stagePeak(6) * mix::wordToMix);   // G4: Stereo, De-esser (inside the word-scale wrap)
        if(spent) spent->to(cost::master, 0);
        // Output order: gain -> analog model -> host resampler -> safety limiter (in render()).
        m_outputGain.process(s.fifoLeft.data() + s.fifoCount, s.fifoRight.data() + s.fifoCount, 32);
        m_analog.process(s.fifoLeft.data() + s.fifoCount, s.fifoRight.data() + s.fifoCount, 32);
        if(m_daMakeupDb != 0.0)
        {   // the converter's level step: always, the analogue model on or off only changes the colour (a one-pole glide, no libm per sample)
            const float target = m_analog.enabled() ? m_daOnGain : m_daOffGain;
            if(m_daSnap) { m_daGain = target; m_daSnap = false; }
            applyDaGain(m_daGain, target, s.fifoLeft.data() + s.fifoCount, s.fifoRight.data() + s.fifoCount);
        }
        m_meters.raise(MeterBank::stageOut + 8, mix::MasterFront::peakOf(s.fifoLeft.data() + s.fifoCount, s.fifoRight.data() + s.fifoCount, 32));   // G4: Output + analog
        if(spent) spent->to(cost::converters, m_analog.enabled() ? 1u : 0u);
        s.fifoCount += 32;
    }

    void Session::resetLiveStream()
    {
        m_pocket.reset();
        auto& s = *m_live;
        s.returns.reset();
        // The default project has the default returns panel at 120 BPM. Re-plan only when that
        // differs, then clear again so the tails and the Echo's latched controls are exactly a fresh
        // session's. A plan the candidate refuses (a session prepared with another topology) is left as is.
        s.returnsEditCount = 0;
        const auto defaults = LiveReturnsMap::defaultKnobs();
        s.rclock.reset(defaults);
        if(s.knobs != defaults || s.tempoWord != LiveReturnsMap::tempoWord(120.0))
        {
            ReturnsMasterCandidate::Plan plan;
            if(LiveReturnsMap::plan(defaults, 120.0, plan, m_engine.tableSource()) && applyReturnsPlan(plan))
            {
                s.plan = plan;
                s.returns.reset();
            }
            s.knobs = defaults;
            s.tempoWord = LiveReturnsMap::tempoWord(120.0);
        }
        s.returns.master().resetProject();   // the master chain too: Comp and Dynamix slots as fresh ones
        s.wanted = s.plan;
        for(unsigned sec = 0; sec < MdReturnsControlClock::sectionCount; ++sec) s.published[sec] = s.rclock.sectionWordsOf(MdReturnsControlClock::Section(sec));
        s.publishedTempo = LiveReturnsMap::tempoWord(120.0);
        s.resampler.reset();
        s.hostInput.reset();
        s.inputUnderruns = 0;
        s.clock.reset();
        s.fifoCount = 0;
        s.faulted = false;
        m_liveHostFrames = 0;
        settleReturnsStartup();
        pushLiveOutput();
        primeTaps();
    }

    // The recovered Dynamix cold state (and a fresh Echo/Gate/EQ) glides in over about a quarter of a second of input: a first hit
    // right after start was 8-12x quieter than every later one (0.040 against 0.507 at frame 100, docs/MIXER.md (OUTPUT and ANALOG) "Start-up level").
    // The original has the same state after boot but nobody plays within 0.3 s of power-on; the product can start at once. Run silence
    // through the returns/master chain until it has settled, before the first block of the stream (no output is consumed, nothing is
    // heard); the state a hit meets is then the settled one.
    void Session::settleReturnsStartup()
    {
        auto& s = *m_live;
        // Silence through the whole returns chain: the two return processors and the master front, as a live block would.
        std::array<float, 32> silence{}, left{}, right{};
        for(size_t block = 0; block < settleBlocks; ++block)
        {
            left = silence; right = silence;
            s.returns.delay()->process(left.data(), right.data(), 32);
            left = silence; right = silence;
            s.returns.reverb()->setModulation(0);
            s.returns.reverb()->process(left.data(), right.data(), 32);
            if(!s.returns.master().processBlock(silence.data(), silence.data())) { s.faulted = true; return; }
        }
        s.returns.master().captureWarm(settleBlocks);   // what a model swap to the recovered Dynamix (Comp slot) restores
    }

    // CTR-RE / GB / EQ / DX: the engine collected their master effect writes; they are knob turns of the returns panel.
    void Session::applyControlFxWrites()
    {
        auto& s = *m_live;
        for(size_t i = 0; i < m_engine.fxWriteCount(); ++i)
        {
            const auto& w = m_engine.fxWrite(i);
            // the panel's order is Echo, Gate Box, EQ, Dynamix; the kit's (and the machines') is Gate Box, Echo, EQ, Dynamix
            const size_t section = w.fx == 0 ? 1 : w.fx == 1 ? 0 : w.fx;
            const size_t index = section * 8 + w.param;
            if(index >= LiveReturnsMap::knobCount || w.value > 127) continue;
            s.rclock.edit(std::max(w.frame, m_currentFrame), unsigned(index), w.value);
            s.knobs[index] = w.value;
        }
        m_engine.clearFxWrites();
    }

    // An extra Delay or Reverb return is a second instance of the recovered stage on the default panel (the panel knobs edit the session's own pair).
    bool Session::addReturn(const size_t returnIndex, const uint16_t kind)
    {
        if(!m_engine.addReturn(returnIndex, kind)) return false;
        auto* processor = m_engine.mixGraph().processor(m_engine.mixGraph().returnNode(returnIndex));
        const auto plan = defaultLiveReturnsPlan(m_engine.tableSource());
        const bool ok = kind == mix::kindDelay ? static_cast<DelayReturn*>(processor)->configure(plan.echo)
                                               : kind == mix::kindReverb ? static_cast<ReverbReturn*>(processor)->configure(plan.reverb) : true;   // the modulation kinds start on their registry defaults
        if(!ok) m_engine.removeReturn(returnIndex);
        return ok;
    }

    // LiveReturns::setPlan, then the Delay -> Reverb feed of the original (plan.reverb.echoFeed / 2^23) on the graph edge between the two
    // return nodes. Control side, at a block start.
    bool Session::applyReturnsPlan(const ReturnsMasterCandidate::Plan& plan)
    {
        auto& s = *m_live;
        if(!s.returns.setPlan(plan)) return false;
        const float feed = s.returns.echoFeed();
        if(feed != s.echoFeedSent)
        {
            m_engine.mixerSendFactor(true, m_engine.mixGraph().returnNode(0), 1, feed, false);
            s.echoFeedSent = feed;
        }
        return true;
    }

    bool Session::renderLiveBlock()
    {
        auto& s = *m_live;
        FNA_LAP_BEGIN(lap);
        m_engine.cost().beginBlock();
        cost::Lap spent(&m_engine.cost());   // what takes the load (fnaCost.h)
        m_deltaTap.beginBlock();   // M45: the slots write their part of this block into the tap
        applyLiveReturnsEdits();
        servicePerf();
        FNA_LAP(lap, seSetup);
        // The 32 converted input frames of this block (silence when the host supplied none, or if the converter fell behind).
        std::array<float, 32> inputLeft{}, inputRight{};
        if(s.hostInput.available() >= 32) s.hostInput.pull(inputLeft.data(), inputRight.data(), 32);
        else { ++s.inputUnderruns; s.hostInput.pull(inputLeft.data(), inputRight.data(), s.hostInput.available()); }
        spent.to(cost::session, 0);
        m_analogIn.process(inputLeft.data(), inputRight.data(), 32);   // ADC model: bit-exact bypass while off
        m_engine.setInput(inputLeft.data(), inputRight.data(), 32);
        FNA_LAP(lap, seInput);
        spent.toTicks(cost::converters, m_analogIn.enabled() ? cost::adcTicks : 0u);
        size_t pendingCount = 0, renderCount = 0;
        collectEvents(s.sequenced.data(), s.merged.data(), s.merged.size(), 32, pendingCount, renderCount);
        std::array<float*, 6> buses{};
        for(size_t bus = 0; bus < buses.size(); ++bus) buses[bus] = s.buses[bus].data();
        int32_t word = 0;
        if(!s.modulationSource.wordAt(uint32_t(m_currentFrame % ReverbModulationCandidate::cycleIndices), word)) { s.faulted = true; return false; }
        s.returns.reverb()->setModulation(word);
        FNA_LAP(lap, sePre);
        spent.to(cost::session, 1);
        {   // the song position in beats at the first frame of this block, for the grid-synced inserts (Repeat): from the sequencer, free-running at the tempo when it has none
            const auto position = m_sequencer.songPosition(double(m_currentFrame));
            if(position.valid && position.playing) m_mixBeat = position.quarters;
            else m_mixBeat += 32.0 * double(m_tempoBpm) / (60.0 * Engine::internalRate);
            m_engine.setMixerBeat(m_mixBeat);
        }
        // R2: the internal half, the handover through the track converters, the project half. At 44.1 (the only project rate until R3) every
        // converter passes through and the mix reads the engine's own signal: the same statements as the one call this was.
        if(!m_engine.renderTracks(s.merged.data(), renderCount)) { s.faulted = true; return false; }
        for(size_t track = 0; track < m_engine.trackCount(); ++track)
        {
            auto& converter = s.trackConverters[track];
            const float* signal = m_engine.trackSignal(track);
            const float* signalRight = m_engine.trackSignalRight(track);   // a Layers track: the layers' pan travels as a pair
            if(converter.passThrough()) { s.mixInputs[track] = signal; s.mixInputsR[track] = signalRight; continue; }
            // Not reached before R3: a project loop at P pulls 32 project frames per block after enough internal blocks have been pushed.
            const float* const in[1] = {signal};
            float* const out[1] = {s.converted[track].data()};
            if(!converter.push(in, 32) || converter.available() < 32 || !converter.pull(out, 32)) { s.faulted = true; return false; }
            s.mixInputs[track] = s.converted[track].data();
            s.mixInputsR[track] = nullptr;
            if(signalRight)   // the same filter on the right channel (a converter per channel, so the pair keeps its phase)
            {
                auto& converterR = s.trackConvertersR[track];
                const float* const inR[1] = {signalRight};
                float* const outR[1] = {s.convertedR[track].data()};
                if(!converterR.push(inR, 32) || converterR.available() < 32 || !converterR.pull(outR, 32)) { s.faulted = true; return false; }
                s.mixInputsR[track] = s.convertedR[track].data();
            }
        }
        if(!m_engine.mixBlock(s.mixInputs.data(), buses, s.mixInputsR.data())) { s.faulted = true; return false; }
        FNA_LAP_SKIP(lap);
        spent.skip();
        for(size_t track = 0; track < MeterBank::trackCount && track < m_engine.trackCount(); ++track)
        {
            float peak = 0, squares = 0;
            m_engine.liveTrackEnergy(track, peak, squares);
            m_meters.accumulateTrack(track, peak, squares);
        }
        {   // snapshot v3: the post-fader level of every mixer bus and FX return, measured by the graph in this block
            static_assert(MeterBank::busCount == Engine::defaultBusCapacity && MeterBank::returnCount == MixGraph::maxReturns, "the meter bank holds every bus and return");
            const auto& graph = m_engine.mixGraph();
            for(size_t b = 0; b < MeterBank::busCount && b < graph.busCapacity(); ++b) m_meters.accumulateNode(b, graph.busPeak(b), graph.busSumSquares(b));
            for(size_t r = 0; r < MeterBank::returnCount && r < graph.returnCapacity(); ++r) { const size_t node = graph.returnNode(r); m_meters.accumulateNode(MeterBank::busCount + r, graph.busPeak(node), graph.busSumSquares(node)); }
        }
        m_meters.addFrames(32);
        for(size_t k = 0; k < MeterBank::probeCount; ++k)
        {   // G4: the insert probes of this block
            const auto p = m_engine.mixGraph().takeProbe(k);
            if(!p.kind) continue;
            m_meters.raise(MeterBank::probe + 3 * k, p.in); m_meters.raise(MeterBank::probe + 3 * k + 1, p.out); m_meters.raise(MeterBank::probe + 3 * k + 2, p.gr);
        }
        applyControlFxWrites();
        pushTapBlock();
        FNA_LAP(lap, seMeters);
        spent.to(cost::meters, 1);
        // The split returns ran inside the graph (the sends of every track feed the Delay and Reverb nodes, the Echo feeds the Reverb); Main
        // now holds dry + returns. The recovered EQ + Dynamix take it behind the counted int24 soft clip. The float graph itself never clips.
        uint32_t softClipped = s.returns.delay()->takeClipped() + s.returns.reverb()->takeClipped();
        uint32_t nonFinite = s.returns.delay()->takeNonFinite() + s.returns.reverb()->takeNonFinite();
        const uint32_t returnFaults = s.returns.delay()->takeFaults() + s.returns.reverb()->takeFaults();
        // Beat repeat sits at the Main input (M10), so the whole master chain (tone, comp, image, limiter) glues the repeated slice.
        s.repeat.process(s.buses[0].data(), s.buses[1].data(), 32, m_sequencer.playing(), m_sequencer.stepCounter(),
                         Engine::internalRate * 15.0 / std::max(20.0, double(m_tempoBpm)) / m_tempoFactor);
        // Master front (M7): the recovered EQ (Tone model md-eq) and Dynamix first, then Volume, Foundation, Tone on the float Main (fnaLiveMaster.h:168-207; the comment said the reverse until 2026-10-29).
        {   // G2: the master chain's input level (the Input block's meter)
            float pl = 0.0f, pr = 0.0f;
            for(size_t n = 0; n < 32; ++n) { pl = std::max(pl, std::fabs(s.buses[0][n])); pr = std::max(pr, std::fabs(s.buses[1][n])); }
            m_meters.raise(MeterBank::mainInPeak, pl); m_meters.raise(MeterBank::mainInPeak + 1, pr);
        }
        // Gain staging order: the recovered MD EQ and Dynamix first (they see the Main sum, the hardware level), then our own tools (the front: Volume, Foundation, Tone,
        // Resonance, THD, run inside the master between the Dynamix and our comp), then our comp.
        s.returns.master().setFront(&m_front, [](void* front, float* l, float* r, const uint32_t n) { static_cast<mix::MasterFront*>(front)->process(l, r, n); });
        s.returns.master().setEqActive(m_front.mdEqActive());
        { std::array<float, mix::compValueCount> comp; if(m_front.takeCompDirty(comp)) s.returns.master().applyComp(comp); }
        if(const auto faults = m_front.takeFaults()) m_busNonFinite.fetch_add(faults, std::memory_order_relaxed);
        FNA_LAP(lap, seRepeatFront);
        // Normal levels (2026-11-01): the master chain is a word-scale wrap. Main comes in at the mix level and goes down mixToWord onto the hardware's words; the
        // recovered stages, our tools and the DA + ANALOG converter then run exactly as before, and the stage meters inside the wrap read x wordToMix (mix level).
        for(size_t n = 0; n < 32; ++n) { s.buses[0][n] *= mix::mixToWord; s.buses[1][n] *= mix::mixToWord; }
        const bool masterOk = s.returns.master().processBlock(s.buses[0].data(), s.buses[1].data());
        FNA_LAP(lap, seMaster);
        spent.to(cost::master);
        for(size_t k = 0; k < 5; ++k) m_meters.raise(MeterBank::stageOut + k, m_front.stagePeak(k) * mix::wordToMix);   // G4: Volume .. THD
        m_meters.raise(MeterBank::compGr, s.returns.master().grDb());
        {   // G4: the recovered EQ + Comp stage's output
            float p = 0.0f;
            for(const auto& f : s.returns.master().ready()) p = std::max(p, float(std::max(std::fabs(f[0]), std::fabs(f[1]))));
            if(std::isfinite(p)) m_meters.raise(MeterBank::stageOut + 5, p * mix::wordToMix);
        }
        if(const auto faults = s.returns.master().takeBusFaults()) m_busNonFinite.fetch_add(faults, std::memory_order_relaxed);
        softClipped += s.returns.master().takeClipped();
        nonFinite += s.returns.master().takeNonFinite();
        // A non-finite bus value is silence and a count, not a latch (review M2).
        if(nonFinite) m_busNonFinite.fetch_add(nonFinite, std::memory_order_relaxed);
        if(softClipped) m_returnsSoftClips.fetch_add(softClipped, std::memory_order_relaxed);
        if(masterOk && !returnFaults) m_returnsFaultRun = 0;
        else
        {
            // Per-node recovery: a failed stage resets (tails are dropped) and its block is silent. Only a node that keeps failing latches the
            // session; the worklet then shows the designed fault state with a Recover action.
            m_returnsRecoveries.fetch_add(1, std::memory_order_relaxed);
            if(++m_returnsFaultRun >= maximumReturnsFaultRun) { s.faulted = true; return false; }
            if(!masterOk) s.returns.reset();
        }
        spent.to(cost::master, 0);   // the master's meters and fault counts
        FNA_LAP_SKIP(lap);
        pushLiveOutput(&spent);
        FNA_LAP(lap, sePushOut);
        if(deltaActive() && s.deltaCount + 32 <= s.deltaLeft.size())
        {   // M45: the tap's block joins the Delta stream next to the mix's (resampled and swapped in by render)
            std::copy_n(m_deltaTap.left(), 32, s.deltaLeft.begin() + s.deltaCount);
            std::copy_n(m_deltaTap.right(), 32, s.deltaRight.begin() + s.deltaCount);
            s.deltaCount += 32;
        }
        consumeEvents(pendingCount, 32);
        TrackMask appliedMutes;
        if(m_sequencer.takeAppliedMutes(appliedMutes))
        {
            applyMuteMask(appliedMutes);
            publishAppliedMutes(appliedMutes);
        }
        m_passes.store(m_sequencer.passes(), std::memory_order_relaxed);
        if(m_sequencer.takeChainEnded()) m_chainEnded.store(true, std::memory_order_release);
        spent.to(cost::session, 0);
        m_engine.cost().endBlock();
        return true;
    }

    // Peak and RMS of a stereo block into the bank (slot _peak and _peak + 1 = L and R; same for the RMS slots).
    void Session::meterBlock(const float* const _left, const float* const _right, const uint32_t _frames, const size_t _peak, const size_t _rms)
    {
        if(!_frames) return;
        float peakL = 0, peakR = 0, sqL = 0, sqR = 0;
        for(uint32_t n = 0; n < _frames; ++n)
        {
            const float l = _left[n], r = _right[n];
            peakL = std::max(peakL, std::fabs(l)); peakR = std::max(peakR, std::fabs(r));
            sqL += l * l; sqR += r * r;
        }
        const float scale = 1.0f / float(_frames);
        if(!std::isfinite(sqL + sqR + peakL + peakR)) return;
        m_meters.raise(_peak, peakL); m_meters.raise(_peak + 1, peakR);
        m_meters.raise(_rms, std::sqrt(sqL * scale)); m_meters.raise(_rms + 1, std::sqrt(sqR * scale));
    }

    bool Session::render(float* left, float* right, const size_t frames, const float* inLeft, const float* inRight)
    { return render(left, right, frames, inLeft, inRight, nullptr, 0); }

    bool Session::render(float* left, float* right, const size_t frames, const float* inLeft, const float* inRight,
                         const TapPair* taps, const size_t tapCount)
    {
        const DenormalGuard flush;   // native: FTZ + DAZ (x86) / FZ (ARM64) for this render, the caller's state back after it; WASM: no-op (fnaDenormal.h)
        const size_t busCount = m_taps ? m_taps->buses.size() : 0;
        if(busCount && (tapCount != busCount || !taps)) return false;
        for(size_t bus = 0; bus < busCount; ++bus) if(!taps[bus].left || !taps[bus].right || taps[bus].left == taps[bus].right) return false;
        if(m_live && m_live->faulted && m_snapOn) writeSnapshot(true);   // a latched stream still tells the UI so
        if(!m_live || m_live->faulted || (frames && (!left || !right || left == right))) return false;
        auto& s = *m_live;
        m_unlistenFilled = false;
        if(m_outputSnap) { m_outputGain.snap(); m_outputSnap = false; applyLimiter(); }
        for(size_t done = 0; done < frames;)
        {
            const auto chunk = uint32_t(std::min(frames - done, LiveState::maximumHostChunk));
            if(inLeft) meterBlock(inLeft + done, inRight ? inRight + done : inLeft + done, chunk, MeterBank::inputPeak, MeterBank::inputRms);
            // The host input of this chunk joins the converted stream before any block that may need it is rendered.
            if(!s.hostInput.push(inLeft ? inLeft + done : nullptr, inLeft ? (inRight ? inRight + done : inLeft + done) : nullptr, chunk))
            { s.faulted = true; return false; }
            const auto need = s.resampler.internalFramesFor(chunk);
            if(need + 64 > LiveState::fifoCapacity) { s.faulted = true; return false; }
            while(s.fifoCount < need) if(!renderLiveBlock()) return false;
            FNA_LAP_BEGIN(lap);
            cost::Lap spent = cost::Lap::chunk(m_engine.cost());   // what takes the load: the resampler, then the limiter, loudness and output meters, per host chunk
            const uint32_t chunkBlocks = std::max<uint32_t>(1u, chunk / 32u);
            if(!s.resampler.process(s.fifoLeft.data(), s.fifoRight.data(), need, left + done, right + done, chunk))
            { s.faulted = true; return false; }
            FNA_LAP(lap, seResample);
            spent.to(cost::resampler, chunkBlocks);
            // The gain glides on the internal grid; the limiter follows it on and off at the host edge.
            if(m_outputGain.needsLimiter() != m_outputLimiterOn) applyLimiter();
            m_preLoudness.process(left + done, right + done, chunk);   // what reaches the limiter (snapshot preLoudness; nothing runs while no meter is subscribed)
            m_limiter.process(left + done, right + done, chunk);
            m_limiterClips.store(m_limiter.clips(), std::memory_order_relaxed);
            m_meters.put(MeterBank::limiterClips, float(m_limiter.clips()));
            m_meters.raise(MeterBank::stageOut + 9, mix::MasterFront::peakOf(left + done, right + done, chunk));   // G4: Limiter
            { const float g = m_limiter.lastMinGain(); if(g > 0.0f && g < 1.0f) m_meters.raise(MeterBank::limiterGr, -20.0f * std::log10(g)); }
            m_trim.process(left + done, right + done, chunk);   // Output Trim: attenuation after the one clip point
            m_meters.raise(MeterBank::stageOut + 10, mix::MasterFront::peakOf(left + done, right + done, chunk));   // G4: Output Trim
            FNA_LAP(lap, seLimiter);
            const bool delta = deltaActive();
            if(delta)
            {   // M45: the Delta of one slot replaces the speakers' mix, through a short glide so switching it on or off does not click
                if(m_unlistenLeft)
                {   // the take recorder and any bounce of the main out get the mix as it was
                    std::copy_n(left + done, chunk, m_unlistenLeft + done); std::copy_n(right + done, chunk, m_unlistenRight + done);
                    m_unlistenFilled = true;
                }
                auto& dl = s.deltaOutLeft; auto& dr = s.deltaOutRight;
                const auto dneed = s.deltaResampler.internalFramesFor(chunk);
                if(s.deltaCount >= dneed && s.deltaResampler.process(s.deltaLeft.data(), s.deltaRight.data(), dneed, dl.data(), dr.data(), chunk))
                {
                    s.deltaCount -= dneed;
                    std::copy(s.deltaLeft.begin() + dneed, s.deltaLeft.begin() + dneed + s.deltaCount, s.deltaLeft.begin());
                    std::copy(s.deltaRight.begin() + dneed, s.deltaRight.begin() + dneed + s.deltaCount, s.deltaRight.begin());
                }
                else { std::fill_n(dl.begin(), chunk, 0.0f); std::fill_n(dr.begin(), chunk, 0.0f); }
                const float step = float(1.0 / std::max(1.0, 0.005 * m_hostRate)), target = m_deltaWanted ? 1.0f : 0.0f;
                for(uint32_t n = 0; n < chunk; ++n)
                {
                    m_deltaWet = m_deltaWet < target ? std::min(target, m_deltaWet + step) : std::max(target, m_deltaWet - step);
                    const float l = left[done + n], r = right[done + n];
                    const float dlc = std::clamp(dl[n], -1.0f, 1.0f), drc = std::clamp(dr[n], -1.0f, 1.0f);
                    left[done + n] = l + (dlc - l) * m_deltaWet;
                    right[done + n] = r + (drc - r) * m_deltaWet;
                }
                if(!m_deltaWanted && m_deltaWet == 0.0f)
                {   // back at the mix: unplug the slots
                    s.deltaCount = 0;
                    m_engine.mixGraph().setDeltaTap(nullptr);
                    m_engine.mixGraph().setSummingDelta(false);
                    m_front.setDeltaTap(nullptr, -1);
                    s.returns.master().setDeltaTap(nullptr);
                }
            }
            FNA_LAP(lap, seDelta);
            m_scope.push(left + done, right + done, chunk);   // the Master tab's spectrum and goniometer read these frames on another thread (fnaScope.h)
            m_loudness.process(left + done, right + done, chunk);   // M14: nothing runs while no meter is subscribed
            FNA_LAP(lap, seLoudness);
            meterBlock(left + done, right + done, chunk, MeterBank::masterPeak, MeterBank::masterRms);
            FNA_LAP(lap, seMeterBlock);
            spent.to(cost::limiter, chunkBlocks);
            if(!delta && m_unlistenLeft && m_monitor.active())
            {   // the take recorder and any bounce of the main out get the mix as it was before Listen
                std::copy_n(left + done, chunk, m_unlistenLeft + done); std::copy_n(right + done, chunk, m_unlistenRight + done);
                m_unlistenFilled = true;
            }
            m_monitor.process(left + done, right + done, chunk);   // M33: Listen is only what the speakers get; the meters and the stems saw the mix
            for(size_t index = 0; index < busCount; ++index)
            {
                auto& bus = m_taps->buses[index];
                float* const outLeft = taps[index].left + done;
                float* const outRight = taps[index].right + done;
                if(bus.count < need || !bus.resampler.process(bus.left.data(), bus.right.data(), need, outLeft, outRight, chunk))
                { s.faulted = true; return false; }
                // Order on an extra pair: bus -> DA + ANALOG -> the pair's own -1 dBTP limiter -> out. The pair limiter is on exactly when the main one is
                // (configured together in applyLimiter), so its look-ahead is the same latency the main path holds and the pair stays lined up. It runs
                // only while the pair carries signal (plus limHold so a tail passes); an unused pair is zeros and skips it (no CPU), and the next use
                // starts from a reset window, the way the converter does.
                if(bus.daRunning || bus.daHold > 0) bus.limHold = uint32_t(TapState::limHoldSeconds * m_hostRate);
                if(m_limiter.on() && bus.limHold > 0)
                {
                    if(!bus.limRunning) { bus.limiter.reset(); bus.limRunning = true; }
                    bus.limiter.process(outLeft, outRight, chunk);
                    bus.limHold -= std::min(bus.limHold, chunk);
                }
                else bus.limRunning = false;
                bus.count -= need;
                std::copy(bus.left.begin() + need, bus.left.begin() + need + bus.count, bus.left.begin());
                std::copy(bus.right.begin() + need, bus.right.begin() + need + bus.count, bus.right.begin());
            }
            s.fifoCount -= need;
            std::copy(s.fifoLeft.begin() + need, s.fifoLeft.begin() + need + s.fifoCount, s.fifoLeft.begin());
            std::copy(s.fifoRight.begin() + need, s.fifoRight.begin() + need + s.fifoCount, s.fifoRight.begin());
            done += chunk;
            m_liveHostFrames += chunk;
        }
        if(m_snapOn)
        {
            m_snapSince += frames;
            bool moved = false;
            if(m_snapSince >= m_snapMinGap)
                for(size_t t = 0, n = std::min<size_t>(m_engine.trackCount(), m_snapHeads.size()); t < n; ++t)
                    if(m_snapHeads[t] != static_cast<int16_t>(m_sequencer.playheadStep(t))) { moved = true; break; }
            if(moved || m_snapForce.exchange(false, std::memory_order_acq_rel) || m_snapSince >= m_snapInterval)
            {
                FNA_LAP_BEGIN(lap);
                cost::Lap spent(&m_engine.cost());   // what takes the load: the snapshot is charged with the meters (sampled with the last block, as the parts are)
                writeSnapshot(false);
                spent.to(cost::meters, 1);
                FNA_LAP(lap, seSnapshot);
            }
        }
        else m_meters.publish();
        return true;
    }

    void Session::enableSnapshot(const bool _on, const double _perSecond)
    {
        m_snapRate = _perSecond;
        const double rate = m_hostRate > 0 ? m_hostRate : 48000.0;
        m_snapInterval = static_cast<uint64_t>(rate / std::max(1.0, _perSecond));
        m_snapMinGap = static_cast<uint64_t>(rate / 250.0);
        m_snapSince = m_snapInterval;                       // the first render writes one
        m_snapOn = _on;
    }

    // The render thread: fills the free slot from values it already has (meter bank, sequencer, limiter) and publishes it. Bounded work, no allocation.
    void Session::writeSnapshot(const bool _faulted)
    {
        namespace S = snapshot;
        auto& slot = m_snapshot.writeSlot();
        slot.fill(0u);
        SnapshotView w(slot.data());
        std::array<float, MeterBank::wordCount> m;
        m_meters.drain(m.data());
        const size_t tracks = std::min<size_t>(m_engine.trackCount(), MeterBank::trackCount);
        w.u32(S::seq, ++m_snapSeq);
        w.u32(S::appliedSeq, m_appliedSeq.load(std::memory_order_acquire));
        w.u64(S::frame, m_liveHostFrames);
        w.f64(S::hostTime, m_blockStamp);
        const bool playing = m_sequencer.playing();
        uint32_t flags = 0;
        if(playing) flags |= S::flagsBit::playing;
        if(_faulted || m_hostFaulted.load(std::memory_order_relaxed)) flags |= S::flagsBit::faulted;
        if(m[MeterBank::limiterClips] > m_snapClipsSeen) flags |= S::flagsBit::limiterClip;
        m_snapClipsSeen = m[MeterBank::limiterClips];
        if(m_sequencer.patternQueued()) flags |= S::flagsBit::queueHeld;
        if(m_loudness.mask() != 0) flags |= S::flagsBit::loudnessLive;
        if(!playing)
        {   // quiet (2026-10-29): stopped and nothing sounds, by the running peaks of this record: every track, bus, return, Main-input and input peak under
            // -120 dB on the word scale (the recovered Delay keeps a one-LSB residue, 3.6e-7, forever, like the hardware; the master is after the DA + ANALOG noise floor,
            // so not it). The track, bus, return and Main-input meters read at the mix level (x wordToMix), the input at its own level.
            // The worklet posts a quiet record at most every two seconds, so the page's frame loop can sleep.
            constexpr float floor = 1.0e-6f, mixFloor = floor * mix::wordToMix;
            bool quiet = true;
            for(size_t t = 0; t < tracks && quiet; ++t) quiet = m[t] < mixFloor;
            for(size_t i = 0; i < 2 && quiet; ++i) quiet = m[MeterBank::inputPeak + i] < floor && m[MeterBank::mainInPeak + i] < mixFloor;
            for(size_t i = 0; i < MeterBank::busCount && quiet; ++i) quiet = m[MeterBank::busPeak + i] < mixFloor;
            for(size_t i = 0; i < MeterBank::returnCount && quiet; ++i) quiet = m[MeterBank::returnPeak + i] < mixFloor;
            if(quiet) flags |= S::flagsBit::quiet;
        }
        w.u32(S::flags, flags);
        w.i32(S::transport, static_cast<int32_t>(m_sequencer.playheadStep(0)), S::transportIndex::step);
        w.i32(S::transport, static_cast<int32_t>(m_passes.load(std::memory_order_relaxed)), S::transportIndex::passes);
        w.i32(S::transport, static_cast<int32_t>(m_trigFeed.dropped()), S::transportIndex::trigsDropped);
        w.i32(S::transport, static_cast<int32_t>(m_engine.activeVoices()), S::transportIndex::voices);
        w.i32(S::transport, static_cast<int32_t>(tracks), S::transportIndex::tracks);
        w.u32(S::latencySamples, m_hostLatency.load(std::memory_order_relaxed));
        w.f32(S::cpu, m_cpuMean, S::cpuIndex::mean); w.f32(S::cpu, m_cpuPeak, S::cpuIndex::peak);
        w.f32(S::cpu, m_cpuOverruns, S::cpuIndex::overruns); w.f32(S::cpu, m_hostApp.load(std::memory_order_relaxed), S::cpuIndex::app);
        for(size_t i = 0; i < cost::topCount; ++i) { const auto& part = m_engine.cost().top()[i]; w.u32(S::cpuParts, part.permille ? (uint32_t(part.id) << 16) | part.permille : 0u, i); }
        for(size_t t = 0; t < tracks; ++t)
        {
            m_snapHeads[t] = static_cast<int16_t>(m_sequencer.playheadStep(t));
            w.i16(S::heads, m_snapHeads[t], t);
            w.u32(S::playedSource, m_engine.playedSource(t), t);
            for(unsigned k = 0; k < 3; ++k) w.u32(S::modPhase, m_engine.modPhaseWord(t, k), 3 * t + k);
            w.f32(S::peak, m[t], t); w.f32(S::rms, m[MeterBank::trackCount + t], t);
        }
        {
            const auto chaos = m_engine.chaosView();   // fna.snapshot/8: the first live Chaos slot (docs/MODULAR-CHAIN.md section 10)
            w.f32(S::chaos, chaos.on ? 1.0f : 0.0f, S::chaosIndex::on); w.f32(S::chaos, float(chaos.system), S::chaosIndex::system);
            w.f32(S::chaos, float(chaos.xyz[0]), S::chaosIndex::x); w.f32(S::chaos, float(chaos.xyz[1]), S::chaosIndex::y); w.f32(S::chaos, float(chaos.xyz[2]), S::chaosIndex::z);
            w.f32(S::chaos, float(chaos.speed), S::chaosIndex::speed);
            for(size_t i = 0; i < 3; ++i) w.f32(S::chaos, float(chaos.params[i]), S::chaosIndex::a + i);
        }
        {
            const auto circuit = m_engine.circuitView();   // fna.snapshot/10: the first CIRCUIT track (docs/machines/circuit.md): on, board, note, exc, row, misses, resets, then 3 nodes x 32 volts, node-major
            w.f32(S::circuit, circuit.on ? 1.0f : 0.0f, S::circuitIndex::on); w.f32(S::circuit, float(circuit.board), S::circuitIndex::board);
            w.f32(S::circuit, float(circuit.note), S::circuitIndex::note); w.f32(S::circuit, float(circuit.exc), S::circuitIndex::exc);
            w.f32(S::circuit, float(circuit.row), S::circuitIndex::row); w.f32(S::circuit, float(circuit.misses), S::circuitIndex::misses); w.f32(S::circuit, float(circuit.resets), S::circuitIndex::resets);
            for(size_t i = 0; i < 96; ++i) w.f32(S::circuitNodes, circuit.nodes ? circuit.nodes[i] : 0.0f, i);
        }
        for(size_t i = 0; i < 2; ++i)
        {
            w.f32(S::master, m[MeterBank::masterPeak + i], S::masterIndex::peakL + i); w.f32(S::master, m[MeterBank::masterRms + i], S::masterIndex::rmsL + i);
            w.f32(S::input, m[MeterBank::inputPeak + i], S::inputIndex::peakL + i); w.f32(S::input, m[MeterBank::inputRms + i], S::inputIndex::rmsL + i);
            w.f32(S::mainIn, m[MeterBank::mainInPeak + i], i);
        }
        for(size_t i = 0; i < MeterBank::busCount; ++i) { w.f32(S::busPeak, m[MeterBank::busPeak + i], i); w.f32(S::busRms, m[MeterBank::busRms + i], i); }
        for(size_t i = 0; i < MeterBank::returnCount; ++i) { w.f32(S::retPeak, m[MeterBank::returnPeak + i], i); w.f32(S::retRms, m[MeterBank::returnRms + i], i); }
        for(size_t i = 0; i < MeterBank::stageCount; ++i) w.f32(S::stages, m[MeterBank::stageOut + i], i);
        w.f32(S::limiterGain, m_limiter.lastMinGain());
        w.f32(S::limiterGr, m[MeterBank::limiterGr]);
        for(size_t i = 0; i < 3 * MeterBank::probeCount; ++i) w.f32(S::probes, m[MeterBank::probe + i], i);
        w.f32(S::compGr, m[MeterBank::compGr]); w.f32(S::correlation, m[MeterBank::correlation]);
        w.f32(S::removedSide, m[MeterBank::removedSide]); w.f32(S::deEsserGr, m[MeterBank::deEsserGr]);
        w.f32(S::limiterClips, m[MeterBank::limiterClips]);
        for(size_t i = 0; i < 6; ++i) w.f32(S::loudness, -200.0f, i);   // the reader fills these (takeSnapshot)
        for(size_t i = 0; i < 3; ++i) w.f32(S::preLoudness, -200.0f, i);
        {   // the trig log: the internal frame at the output (what is still in the resampler FIFO is not out yet), then the last trigs oldest first
            const uint64_t pending = m_live ? uint64_t(m_live->fifoCount) : 0u;
            w.u64(S::internalFrame, m_currentFrame > pending ? m_currentFrame - pending : 0u);
            const size_t count = std::min<size_t>(m_trigLogTotal, m_trigLog.size());
            w.u32(S::trigTotal, m_trigLogTotal);
            w.u32(S::trigCount, static_cast<uint32_t>(count));
            for(size_t k = 0; k < count; ++k)
            {
                const auto& entry = m_trigLog[(m_trigLogTotal - count + k) % m_trigLog.size()];
                w.u32(S::trigInfo, entry.info, k); w.u32(S::trigStep, entry.step, k);
                std::memcpy(slot.data() + S::trigFrame.off + 2 * k, &entry.frame, 8);
            }
        }
        m_snapshot.publish();
        m_snapSince = 0;
    }

    bool Session::takeSnapshot(SnapshotWords& _out)
    {
        if(!m_snapshot.take(_out)) return false;
        namespace S = snapshot;
        SnapshotView w(_out.data());
        const auto l = m_loudness.poll();   // M14: the reader half of the loudness meter runs here, off the audio thread
        w.f32(S::loudness, l.momentary, S::loudnessIndex::m); w.f32(S::loudness, l.shortTerm, S::loudnessIndex::s);
        w.f32(S::loudness, l.integrated, S::loudnessIndex::i); w.f32(S::loudness, l.range, S::loudnessIndex::lra);
        w.f32(S::loudness, l.truePeakDb, S::loudnessIndex::tp); w.f32(S::loudness, l.dr, S::loudnessIndex::dr);
        const auto pre = m_preLoudness.poll();   // the same meter before the output limiter
        w.f32(S::preLoudness, pre.shortTerm, S::preLoudnessIndex::s); w.f32(S::preLoudness, pre.integrated, S::preLoudnessIndex::i); w.f32(S::preLoudness, pre.truePeakDb, S::preLoudnessIndex::tp);
        return true;
    }

    // G4: insert probe k (0..3) on a bus insert (kind 1) or a track insert (kind 2); kind 0 turns it off. Control rate, no allocation.
    bool Session::setMeterProbe(const size_t k, const uint32_t kind, const size_t index, const size_t slot)
    {
        if(kind == 1 && (index >= Engine::defaultBusCapacity || slot >= mix::maxBusInserts)) return false;
        if(kind == 2 && (index >= m_engine.trackCount() || slot >= mix::maxTrackInserts)) return false;
        return m_engine.mixGraph().setProbe(k, kind, index, slot);
    }

    bool Session::setDelta(const uint32_t kind, const size_t index, const size_t slot)
    {
        if(kind > 4) return false;
        auto& graph = m_engine.mixGraph();
        if(kind == 0)
        {
            m_deltaWanted = false;   // the glide back to the mix runs on; the tap is unplugged once it is done
            return true;
        }
        if(!m_live) return false;
        bool ok = false;
        switch(kind)
        {
        case 1: ok = index < Engine::defaultBusCapacity && slot < mix::maxBusInserts; break;
        case 2: ok = index < m_engine.trackCount() && slot < mix::maxTrackInserts; break;
        case 3: ok = index < MixGraph::maxReturns; break;
        default: ok = index <= 8; break;
        }
        if(!ok) return false;
        graph.setDeltaTap(kind <= 3 || (kind == 4 && index == 8) ? &m_deltaTap : nullptr);
        graph.setSummingDelta(kind == 4 && index == 8);
        graph.setDeltaTarget(kind <= 3 ? kind : 0, index, slot);
        m_front.setDeltaTap(kind == 4 && index < 7 ? &m_deltaTap : nullptr, kind == 4 && index < 7 ? int(index) : -1);
        m_live->returns.master().setDeltaTap(kind == 4 && index == 7 ? &m_deltaTap : nullptr);
        if(!deltaActive()) { m_live->deltaResampler.reset(); m_live->deltaCount = 0; }
        m_deltaTap.clear();
        m_deltaWanted = true;
        return true;
    }

    // ---- Performance scenes, macros and beat repeat (docs/MIXER.md (Performance: scenes + crossfader, macros, beat repeat)) ----

    void Session::resetPerf()
    {
        m_perf.reset();
        m_perfEditCount = 0;
        m_perfReturns.fill(-1);
        for(auto& hold : m_perfHold) hold = PerfHold{};
        if(m_live) m_live->repeat.reset();
    }

    // ---- Mixer targets of the performance slots (perf::Kind::Mixer) ----
    bool Session::setMasterRaw(const uint32_t id, const float value)
    {
        if(!m_front.set(id, value)) return false;
        if(id == mix::masterMonitor) m_monitor.setMode(static_cast<mix::ListenMode>(m_front.monitorMode()));
        if(id >= mix::masterLimCeil && id != mix::masterMonitor) { applyLimiter(); m_trim.setDb(m_front.trimDb(), m_hostRate > 0 ? m_hostRate : 48000.0); }   // host-rate stages (M13)
        return true;
    }

    // The performer's own edit of a parameter a slot is overriding becomes the value the release restores.
    void Session::perfNoteEdit(const uint32_t domain, const size_t track, const uint32_t param, const float value)
    {
        for(auto& hold : m_perfHold)
        {
            if(!hold.active) continue;
            const auto& t = perf::mixerTargets[hold.id];
            if(t.domain == domain && t.param == param && (domain == 0 || hold.track == track)) hold.base = value;
        }
    }

    void Session::perfNoteParam(const uint32_t domain, const size_t track, const uint32_t paramId, const size_t slot, const float value)
    {
        for(auto& hold : m_perfHold)
        {
            if(!hold.active) continue;
            const auto& t = perf::mixerTargets[hold.id];
            PerfFxParam fx;
            if(t.domain == domain && hold.track == track && (domain == 4 || t.slot == slot) && perfFxParam(t, track, fx) && fx.id == paramId) hold.base = value;
        }
    }

    bool Session::perfFxParam(const perf::MixerTarget& target, const size_t track, PerfFxParam& out) const
    {
        uint16_t kind = 0;
        if(target.domain == 3) kind = m_engine.busInsertKind(track, target.slot);
        else if(target.domain == 4) kind = m_engine.returnActive(track) ? m_engine.mixGraph().kindOf(m_engine.mixGraph().returnNode(track)) : uint16_t(0);
        const auto* row = kind ? mix::findKind(kind) : nullptr;
        if(!row) return false;
        for(uint8_t i = 0; i < row->paramCount; ++i)
            if(row->params[i].id == target.param) { const auto& p = row->params[i]; out = PerfFxParam{p.id, i, p.min, p.max, p.def}; return true; }
        return false;
    }

    float Session::perfMixerCurrent(const perf::MixerTarget& target, const size_t track) const
    {
        if(target.domain == 0) return m_front.kept(target.param, target.def);
        if(target.domain == 1) return m_engine.stripValue(track, target.param);
        if(target.domain >= 3)
        {
            float v = 0.0f;
            PerfFxParam fx;
            const bool ok = perfFxParam(target, track, fx) && (target.domain == 3 ? m_engine.mixGraph().insertParamValue(track, target.slot, fx.index, v) : m_engine.mixGraph().returnParamValue(track, fx.index, v));
            return ok ? v : 0.0f;
        }
        return m_engine.mixGraph().busParam(track, target.param);
    }

    bool Session::perfMixerApply(const perf::MixerTarget& target, const size_t track, const float real)
    {
        if(target.domain == 0) return setMasterRaw(target.param, real);
        if(target.domain == 1) return m_engine.setStrip(track, target.param, real);
        if(target.domain >= 3)
        {
            PerfFxParam fx;
            if(!perfFxParam(target, track, fx)) return false;
            return target.domain == 3 ? m_engine.setNodeInsert(false, track, target.slot, 16u + fx.id, real) : m_engine.setReturnParam(track, fx.id, real);   // not the Session's setters: a macro write is not the performer's edit
        }
        return m_engine.setBusParam(track, target.param, std::round(real));
    }

    // The knob (0..127) of a real value of a target: lo..hi of the table, or the registry row of the effect in the slot for the performance FX.
    float Session::perfMixerKnob(const perf::MixerTarget& target, const size_t track, const float real) const
    {
        if(target.domain < 3) return perf::mixerKnobOf(target, real);
        PerfFxParam fx;
        if(!perfFxParam(target, track, fx)) return 0.0f;
        return perf::mixerKnobOf(perf::MixerTarget{target.domain, target.param, fx.lo, fx.hi, fx.def}, real);
    }
    float Session::perfMixerReal(const perf::MixerTarget& target, const size_t track, const float knob) const
    {
        if(target.domain < 3) return perf::mixerRealOf(target, knob);
        PerfFxParam fx;
        if(!perfFxParam(target, track, fx)) return 0.0f;
        return perf::mixerRealOf(perf::MixerTarget{target.domain, target.param, fx.lo, fx.hi, fx.def}, knob);
    }

    // The base of a slot for the scene service: the performer's value (the held one while a slot overrides it) on the 0..127 grid.
    float Session::perfMixerBaseKnob(const size_t track, const size_t id) const
    {
        if(id >= perf::mixerTargets.size()) return 0.0f;
        const auto& target = perf::mixerTargets[id];
        for(const auto& hold : m_perfHold)
            if(hold.active && hold.id == id && hold.track == track) return perfMixerKnob(target, track, hold.base);
        return perfMixerKnob(target, track, perfMixerCurrent(target, track));
    }

    // One write of the scene service: the knob value moves the parameter; the base knob again gives the performer's exact value back.
    void Session::perfMixerWrite(const perf::Write& w)
    {
        if(w.id >= perf::mixerTargets.size()) return;
        const auto& target = perf::mixerTargets[w.id];
        PerfFxParam fx;
        if(target.domain >= 3 && !perfFxParam(target, w.track, fx)) return;   // no such effect in the slot (now): nothing to move
        PerfHold* hold = nullptr;
        PerfHold* free = nullptr;
        for(auto& h : m_perfHold)
        {
            if(h.active && h.id == w.id && h.track == w.track) hold = &h;
            else if(!h.active && !free) free = &h;
        }
        const float current = hold ? hold->base : perfMixerCurrent(target, w.track);
        if(std::round(perfMixerKnob(target, w.track, current)) == w.value)
        {
            if(hold) { perfMixerApply(target, w.track, hold->base); hold->active = false; }
            return;
        }
        if(!hold)
        {
            if(!free || (target.domain == 2 && !m_engine.mixGraph().busActive(w.track))) return;
            *free = PerfHold{true, w.track, w.id, current};
        }
        perfMixerApply(target, w.track, perfMixerReal(target, w.track, w.value));
    }

    void Session::clearPerf()
    {
        for(size_t slot = 0; slot < perf::slotCount; ++slot) m_perf.clearSlot(slot);
        m_perf.setCorners(perf::noScene, perf::noScene, perf::noScene, perf::noScene);
        m_perf.setY(0);
        for(size_t m = 0; m < perf::macroCount; ++m) m_perf.setMacro(m, 0);
    }

    bool Session::setPerfSlot(const size_t slot, const perf::Kind kind, const size_t track, const size_t id)
    { return m_perf.setSlot(slot, kind, track, id, m_engine.trackCount()); }
    bool Session::setPerfSceneValue(const size_t scene, const size_t slot, const int value) { return m_perf.setSceneValue(scene, slot, value); }
    bool Session::setPerfMacroDest(const size_t macro, const size_t dest, const int slot, const int depth) { return m_perf.setMacroDest(macro, dest, slot, depth); }
    // op: 0 crossfader (a = value), 1 macro (a = index, b = value), 2 scenes (a, b), 3 beat repeat (a = division, b = gate, c = stutter),
    // 4 lower scenes C, D (a, b), 5 XY pad y (a)
    bool Session::setPerfScenes(const int a, const int b)
    {
        if(a < -1 || b < -1 || a >= int(perf::sceneCount) || b >= int(perf::sceneCount)) return false;
        queuePerfEdit({0, 2, a, b, 0});
        return true;
    }
    bool Session::setPerfCorners(const int a, const int b, const int c, const int d)
    {
        for(const int v : {a, b, c, d}) if(v < -1 || v >= int(perf::sceneCount)) return false;
        queuePerfEdit({0, 2, a, b, 0});
        queuePerfEdit({0, 4, c, d, 0});
        return true;
    }
    void Session::setPerfXY(const unsigned x, const unsigned y)
    {
        queuePerfEdit({0, 0, int32_t(std::min(x, 127u)), 0, 0});
        queuePerfEdit({0, 5, int32_t(std::min(y, 127u)), 0, 0});
    }
    void Session::setPerfCrossfader(const unsigned value) { queuePerfEdit({0, 0, int32_t(std::min(value, 127u)), 0, 0}); }
    bool Session::setPerfMacro(const size_t macro, const unsigned value)
    {
        if(macro >= perf::macroCount) return false;
        queuePerfEdit({0, 1, int32_t(macro), int32_t(std::min(value, 127u)), 0});
        return true;
    }
    void Session::setBeatRepeat(const int division, const unsigned gate, const bool stutter)
    { if(m_live) queuePerfEdit({0, 3, division, int32_t(std::min(gate, 127u)), stutter ? 1 : 0}); }

    void Session::queuePerfEdit(PerfEdit edit)
    {
        edit.frame = m_live ? liveHorizon() : m_currentFrame;
        if(m_perfEditCount == m_perfEdits.size())
        {   // a flood between two blocks: the oldest takes effect now, the order is kept
            applyPerfEdit(m_perfEdits[0]);
            std::copy(m_perfEdits.begin() + 1, m_perfEdits.end(), m_perfEdits.begin());
            --m_perfEditCount;
        }
        m_perfEdits[m_perfEditCount++] = edit;
    }

    void Session::applyPerfEdit(const PerfEdit& e)
    {
        switch(e.op)
        {
        case 0: m_perf.setCrossfader(unsigned(e.a)); break;
        case 1: m_perf.setMacro(size_t(e.a), unsigned(e.b)); break;
        case 2: m_perf.setScenes(e.a, e.b); break;
        case 4: m_perf.setScenesLower(e.a, e.b); break;
        case 5: m_perf.setY(unsigned(e.a)); break;
        default: if(m_live) m_live->repeat.set(e.a, unsigned(e.b), e.c != 0); break;
        }
    }

    // Once per 32-frame block, before the block is rendered. Idle (no slot assigned, nothing to release) it returns at once.
    void Session::servicePerf()
    {
        auto& s = *m_live;
        size_t due = 0;
        while(due < m_perfEditCount && m_perfEdits[due].frame <= m_currentFrame) applyPerfEdit(m_perfEdits[due++]);
        if(due)
        {
            std::copy(m_perfEdits.begin() + due, m_perfEdits.begin() + m_perfEditCount, m_perfEdits.begin());
            m_perfEditCount -= due;
        }
        m_perf.setCrossfaderLock(m_engine.perfCrossfaderLock());
        if(!m_perf.busy()) return;
        std::array<perf::Write, perf::slotCount * 2> writes;
        const size_t count = m_perf.service([&](const perf::Kind kind, const size_t track, const size_t id)
            { return kind == perf::Kind::Returns ? float(s.knobs[id]) : kind == perf::Kind::Mixer ? perfMixerBaseKnob(track, id) : m_engine.perfBase(kind, track, id); }, writes);
        m_engine.perfApply(writes.data(), count);
        for(size_t i = 0; i < count; ++i) if(writes[i].kind == perf::Kind::Mixer) perfMixerWrite(writes[i]);
        // A returns knob goes through the panel's own smoother and section writers (rclock): the host's knob stays, the performance
        // value is an extra edit, and releasing writes the host's value back.
        for(size_t i = 0; i < count; ++i)
            if(writes[i].kind == perf::Kind::Returns)
            {
                const size_t id = writes[i].id;
                const int value = int(writes[i].value);
                const int held = m_perfReturns[id];
                if(value == int(s.knobs[id])) { if(held >= 0) s.rclock.edit(m_currentFrame, unsigned(id), uint8_t(value)); m_perfReturns[id] = -1; }
                else if(value != held) { s.rclock.edit(m_currentFrame, unsigned(id), uint8_t(value)); m_perfReturns[id] = int16_t(value); }
            }
    }
}

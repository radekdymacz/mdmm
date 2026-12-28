// The sample player and RAM recorder machines of the Engine (docs/DSP-MD.md (MD sample player (ROM-nn, RAM-Pn) and RAM recorder (RAM-Rn): review record)). Kept in its own file so that the machine
// code of the other families in fnaEngine.cpp stays untouched.
#include "fnaEngine.h"

#include <algorithm>
#include <cmath>

namespace fna
{
    namespace
    {
        bool validKnob(const double v) { return std::isfinite(v) && v >= 0.0 && v <= 127.0 && v == std::floor(v); }

        int32_t toWord(const float v)
        {
            const double scaled = std::nearbyint(double(v) * 8388608.0);
            return int32_t(std::clamp(scaled, -8388608.0, 8388607.0));
        }
    }

    bool Engine::setMdSampleKnobs(const size_t track, const std::array<double,8>& knobs)
    {
        if(!settledTrack(track) || m_tracks[track].machine != MachineType::MdSamplePlayerCandidate) return false;
        for(const auto k : knobs) if(!validKnob(k)) return false;
        auto parameters = m_tracks[track];
        for(size_t i = 0; i < 8; ++i) parameters.mdGndFamily.mdSample.knobs[i] = uint8_t(knobs[i]);
        return setTrackParameters(track, parameters);
    }

    bool Engine::setMdRecorderKnobs(const size_t track, const std::array<double,8>& knobs)
    {
        if(!settledTrack(track) || m_tracks[track].machine != MachineType::MdRamRecorderCandidate) return false;
        for(const auto k : knobs) if(!validKnob(k)) return false;
        auto parameters = m_tracks[track];
        for(size_t i = 0; i < 8; ++i) parameters.mdGndFamily.mdSample.recorderKnobs[i] = uint8_t(knobs[i]);
        return setTrackParameters(track, parameters);
    }

    bool Engine::setMdSampleSource(const size_t track, const uint32_t source)
    {
        if(!settledTrack(track) || m_tracks[track].machine != MachineType::MdSamplePlayerCandidate) return false;
        const auto& bank = m_mdSample.bank();
        if(source != 0 && !(source >= MdSampleBank::ramFlag ? bank.ramValid(source - MdSampleBank::ramFlag) : bank.slotValid(source))) return false;
        auto parameters = m_tracks[track];
        parameters.mdGndFamily.mdSample.source = source;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setMdRecordBuffer(const size_t track, const uint32_t buffer, const int64_t capacityCodes)
    {
        if(!settledTrack(track) || m_tracks[track].machine != MachineType::MdRamRecorderCandidate) return false;
        if(!m_mdSample.bank().ramValid(buffer) || capacityCodes < 0) return false;
        auto parameters = m_tracks[track];
        parameters.mdGndFamily.mdSample.recordBuffer = buffer;
        parameters.mdGndFamily.mdSample.recordCapacity = capacityCodes;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setMdSampleFine(const size_t track, const int64_t startFrame, const int64_t endFrame)
    {
        if(!settledTrack(track) || m_tracks[track].machine != MachineType::MdSamplePlayerCandidate || startFrame < -1 || endFrame < -1) return false;
        auto parameters = m_tracks[track];
        parameters.mdGndFamily.mdSample.startFrame = startFrame;
        parameters.mdGndFamily.mdSample.endFrame = endFrame;
        return setTrackParameters(track, parameters);
    }

    bool Engine::setMdRecordFrames(const size_t track, const int64_t frames)
    {
        if(!settledTrack(track) || m_tracks[track].machine != MachineType::MdRamRecorderCandidate || frames < -1) return false;
        auto parameters = m_tracks[track];
        parameters.mdGndFamily.mdSample.recordFrames = frames;
        return setTrackParameters(track, parameters);
    }

    bool Engine::processMdSample(SourceVoice& voice, const TrackParameters& parameters)
    {
        const auto& sp = parameters.mdGndFamily.mdSample;
        MdSampleSource src;
        if(!m_mdSample.playerSource(sp, src, voice.smpSource)) src = MdSampleSource{};
        if(src.streamId >= 0)
        {
            if(!m_streams) src = MdSampleSource{};   // a streamed slot with no streams: silent
            else
            {
                if(!voice.mdReader.matches(m_streams, uint32_t(src.streamId), src.startWord, src.streamWords)) voice.mdReader.setup(m_streams, uint32_t(src.streamId), src.startWord, src.streamWords);
                voice.mdReader.setOfflineWait(m_streamWait, m_streamWaitContext);
                src.provider = &voice.mdReader;
            }
        }
        MdSamplePlayer::Raw raw;
        if(!m_mdSample.playerRaw(sp, voice.pitchRatio, raw, voice.smpSource, voice.smpSliceShift)) return false;
        voice.mdSample().setRaw(raw);
        MdSamplePlayer::WordBlock words{};
        voice.mdSample().render(m_mdSample.tables(), src, words);
        for(size_t i = 0; i < words.size(); ++i) voice.mdRawBlock[i] = float(words[i]) / 8388608.0f;
        return true;
    }

    bool Engine::processMdRecorder(SourceVoice& voice, const TrackParameters& parameters)
    {
        size_t track = m_trackCount;
        for(size_t t = 0; t < m_trackCount; ++t) if(static_cast<SourceVoice*>(&m_voices[t]) == &voice) { track = t; break; }
        voice.mdRawBlock.fill(0.0f);
        if(track >= m_trackCount) return true;     // a pooled voice does not record
        // The external window is the same 32 stereo frames the INP machines read: [T - 48, T - 17] of the engine input ring, left and
        // right interleaved as the codec bus delivers them (docs/DSP-MD.md (RAM-R1..4 recording the external input)). Silence when the host supplies no input.
        MdSampleRecorder::Window external{}, mix{};
        const uint64_t first = m_frame + m_inputWordsLeft.size() - InpCandidate::inputLagFrames;
        for(size_t i = 0; i < 32; ++i)
        {
            const size_t at = size_t((first + i) & (m_inputWordsLeft.size() - 1));
            external[2 * i] = m_inputWordsLeft[at]; external[2 * i + 1] = m_inputWordsRight[at];
        }
        for(size_t i = 0; i < 32; ++i)
        {
            const size_t at = (m_masterTailPos + i) % 32;
            mix[2 * i] = toWord(m_masterTail[2 * at]); mix[2 * i + 1] = toWord(m_masterTail[2 * at + 1]);
        }
        MdSampleRecorder::WordBlock words{};
        m_mdSample.recorderBlock(track, parameters.mdGndFamily.mdSample, external, mix, words);
        for(size_t i = 0; i < words.size(); ++i) voice.mdRawBlock[i] = float(words[i]) / 8388608.0f;
        return true;
    }
}

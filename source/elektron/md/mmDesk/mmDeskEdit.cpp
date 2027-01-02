// The Monomachine's edit intents (DESIGN-UNIFY.md 4.1 and 4.2): pure transforms of the documents the core holds. A
// command row of MmModel::commands() names the document kind and checks the arguments; one function per op runs
// over the pattern, the working kit, a song or the active global, and the result is validated. What the
// Monomachine alone has lives here (note steps and chords, the 62 pooled locks, the arpeggiator, the mix buses, the
// machines' default values, ASSIGN, MULTI ENV and MULTI TRIG, the MULTI MAP); how steps move (rotate, double), the
// song rows and the library's slot actions are deskCore/deskEdits.h, shared with the Machinedrum.

#include "mmDeskModel.h"

#include "deskCore/deskBlocks.h"
#include "deskCore/deskEdits.h"
#include "deskCore/deskSounds.h"
#include "deskCore/deskStarters.h"

#include "elektronData/factoryGlobals.h"
#include "elektronData/mmJson.h"
#include "elektronData/mmLayers.h"
#include "elektronData/mmMachines.h"
#include "elektronData/mmValidate.h"

#include <algorithm>
#include <set>
#include <cctype>
#include <cmath>
#include <map>

namespace mmDesk
{
	namespace ed = elektronData;
	using ed::json::Value;
	using ed::MmPattern;
	using ed::MmKit;
	using ed::MmGlobal;
	using ed::MmSong;

	namespace
	{
		// ---- arguments: the table has checked types and constant ranges; what depends on the document is here ----
		class Args
		{
		public:
			Args(const Value& _cmd, std::vector<std::string>& _errors) : m_cmd(_cmd), m_errors(_errors) {}

			const Value& command() const { return m_cmd; }

			bool has(const char* _key) const
			{
				const auto* v = m_cmd.find(_key);
				return v && !v->isNull();
			}
			int integer(const char* _key, const int _default = 0) const
			{
				const auto* v = m_cmd.find(_key);
				return v && v->isNumber() ? static_cast<int>(v->asNumber()) : _default;
			}
			bool flag(const char* _key) const
			{
				const auto* v = m_cmd.find(_key);
				return v && (v->isBool() ? v->asBool() : v->isNumber() && v->asNumber() != 0);
			}
			const std::string& text(const char* _key) const { return m_cmd.find(_key)->asString(); }
			const Value* value(const char* _key) const { return m_cmd.find(_key); }
			void error(std::string _e) const { m_errors.push_back(std::move(_e)); }

		private:
			const Value& m_cmd;
			std::vector<std::string>& m_errors;
		};

		std::vector<std::string> problemsOf(const Document& _d)
		{
			struct V
			{
				std::vector<std::string> operator()(const MmPattern& _p) const { return ed::validate(_p); }
				std::vector<std::string> operator()(const MmKit& _k) const { return ed::validate(_k); }
				std::vector<std::string> operator()(const ed::MmSong& _s) const { return ed::validate(_s); }
				std::vector<std::string> operator()(const MmGlobal& _g) const { return ed::validate(_g); }
				std::vector<std::string> operator()(const WorkingKit& _w) const { return ed::validate(_w.kit); }
			};
			return std::visit(V{}, _d);
		}

		struct In
		{
			const Args& a;
			Clipboard& clip;
			std::string& note;
			const Documents& docs;
		};

		template<typename T>
		using EditFn = std::optional<T> (*)(T, const In&);
		template<typename T>
		using Edits = std::map<std::string, EditFn<T>>;

		std::string trackName(const int _t)
		{
			if(ed::mmIsSecond(_t))
				return trackName(ed::mmFirstOf(_t)) + "'s sound B";
			return ed::mmIsSynth(_t) ? "T" + std::to_string(ed::mmPlaceOf(_t) + 1) : "M" + std::to_string(_t - 5);
		}

		// ---- a track of the pattern: a synth track (0-5; 12-21 T7-T16 of our own engine, elektronData/mmLayers.h) or a MIDI
		// sequencer track (6-11) ----
		struct Track
		{
			bool midi;
			uint8_t t;		// 0-5 in its kind (and layer)
			uint8_t layer;	// 0 the document itself, 1 and 2 its layers; a kit's 3 to 5: the sounds B (24-39)
		};
		Track trackOf(const int _t)
		{
			if(ed::mmIsMore(_t) || ed::mmIsSecond(_t))
				return {false, static_cast<uint8_t>(ed::mmLayerTrack(_t)), static_cast<uint8_t>(ed::mmLayerOf(_t) + 1)};
			return {_t >= 6, static_cast<uint8_t>(_t >= 6 ? _t - 6 : _t), 0};
		}
		// The document a track is in, given the whole one or its layer already.
		template<typename Doc> Doc& part(Doc& _doc, const Track& _tr) { return _tr.layer && !_doc.more.empty() ? _doc.more[_tr.layer - 1u] : _doc; }

		// The tracks as the editor lists them: T1-T6, T7-T16 when the pattern has them, M1-M6. A block of tracks runs down it.
		int rowCount(const MmPattern& _p) { return _p.more.empty() ? 12 : ed::g_mmTrackEnd; }
		int rowOf(const MmPattern& _p, const int _t)
		{
			return _p.more.empty() ? _t : ed::mmIsSynth(_t) ? ed::mmPlaceOf(_t) : _t + static_cast<int>(ed::g_mmMoreTracks);
		}
		int trackOnRow(const MmPattern& _p, const int _row)
		{
			constexpr auto synths = static_cast<int>(ed::g_mmAllTracks);
			return _p.more.empty() ? _row : _row < synths ? ed::mmTrackAt(_row) : _row - synths + 6;
		}

		// The masks of a track that a step's value lives in (slide and swing are tracks of their own).
		std::vector<uint64_t*> stepMasks(MmPattern& _p, const Track& _tr)
		{
			auto& p = part(_p, _tr);
			if(_tr.midi)
				return {&p.midiTrig[_tr.t], &p.midiNote[_tr.t], &p.midiNoteOff[_tr.t]};
			return {&p.pitch[_tr.t], &p.amp[_tr.t], &p.filter[_tr.t], &p.lfo[_tr.t], &p.noteOff[_tr.t], &p.chord[_tr.t]};
		}
		uint64_t& slideOf(MmPattern& _p, const Track& _tr) { return _tr.midi ? _p.midiSlide[_tr.t] : part(_p, _tr).slide[_tr.t]; }
		uint64_t& swingOf(MmPattern& _p, const Track& _tr) { return _tr.midi ? _p.midiSwing[_tr.t] : part(_p, _tr).swing[_tr.t]; }

		// The steps a lock of this track can sit on (mmValidate: a trig or an envelope trig; a MIDI track's trig).
		uint64_t holds(const MmPattern& _p, const Track& _tr)
		{
			const auto& p = part(_p, _tr);
			return _tr.midi ? p.midiTrig[_tr.t] : p.pitch[_tr.t] | p.amp[_tr.t] | p.filter[_tr.t] | p.lfo[_tr.t];
		}

		// ---- the note pools: entries (track, step, note), kept in (step, track) order as the firmware keeps them ----
		template<size_t N>
		struct Pool
		{
			std::array<uint16_t, N>& e;
			size_t count;

			static int key(const uint16_t _w) { const auto x = ed::mmNoteEntry(_w); return x.step * 8 + x.track; }

			template<typename Pred>
			void remove(Pred _pred)
			{
				size_t out = 0;
				for(size_t i = 0; i < count; ++i)
					if(e[i] == 0xffff || !_pred(ed::mmNoteEntry(e[i])))
						e[out++] = e[i];
				for(size_t i = out; i < count; ++i)
					e[i] = 0xffff;
				count = out;
			}
			// after every entry of a key not above its own, so notes of one step stay in the order given
			bool insert(const ed::MmNoteEntry& _x)
			{
				if(count >= N)
					return false;
				const auto w = ed::mmNoteEntryWord(_x);
				size_t at = count;
				for(size_t i = 0; i < count; ++i)
					if(e[i] != 0xffff && key(e[i]) > key(w))
					{
						at = i;
						break;
					}
				for(size_t i = count; i > at; --i)
					e[i] = e[i - 1];
				e[at] = w;
				++count;
				return true;
			}
			// the entries in (step, track) order again, stably; empty entries keep their places
			void sort()
			{
				std::vector<uint16_t> live;
				for(size_t i = 0; i < count; ++i)
					if(e[i] != 0xffff)
						live.push_back(e[i]);
				std::stable_sort(live.begin(), live.end(), [](const uint16_t _a, const uint16_t _b) { return key(_a) < key(_b); });
				size_t j = 0;
				for(size_t i = 0; i < count; ++i)
					if(e[i] != 0xffff)
						e[i] = live[j++];
			}
		};
		Pool<MmPattern::g_chordNoteCapacity> chordPool(MmPattern& _p) { return {_p.chordNotes, _p.chordNoteCount}; }
		Pool<MmPattern::g_midiNoteCapacity> midiPool(MmPattern& _p) { return {_p.midiNotes, _p.midiNoteCount}; }
		void store(MmPattern& _p, const Pool<MmPattern::g_chordNoteCapacity>& _c) { _p.chordNoteCount = static_cast<uint8_t>(_c.count); }
		void store(MmPattern& _p, const Pool<MmPattern::g_midiNoteCapacity>& _m) { _p.midiNoteCount = static_cast<uint16_t>(_m.count); }

		// ---- the 62 pooled lock rows: one per locked parameter, in (track, page, param) order ----
		ed::MmLockParam lockParam(const Track& _tr, const int _page, const int _i)
		{
			return {_tr.t, static_cast<uint8_t>(_tr.midi ? 7 : _page), static_cast<uint8_t>(_i)};
		}
		void removeRow(MmPattern& _p, const size_t _row)
		{
			const auto params = ed::mmLockParams(_p);
			if(_row >= params.size())
				return;
			const auto& lp = params[_row];
			_p.lockMasks[lp.track][lp.page] &= static_cast<uint8_t>(~(1u << lp.param));
			const auto count = std::min(params.size(), MmPattern::g_lockRows);
			for(size_t r = _row; r + 1 < count; ++r)
				_p.lockRows[r] = _p.lockRows[r + 1];
			_p.lockRows[count - 1].fill(MmPattern::g_noLock);
			ed::mmCountLockRows(_p);
		}
		// the row of a parameter, made when it has none (-1: all 62 are in use)
		int rowFor(MmPattern& _p, const ed::MmLockParam& _lp)
		{
			if(const auto r = ed::mmLockRow(_p, _lp); r >= 0)
				return r;
			ed::mmCountLockRows(_p);
			if(_p.lockRowCount >= MmPattern::g_lockRows)
				return -1;
			_p.lockMasks[_lp.track][_lp.page] |= static_cast<uint8_t>(1u << _lp.param);
			const auto made = ed::mmLockRow(_p, _lp);
			if(made < 0)
			{
				// the masks hold more parameters than the pool has rows (a corrupt dump): no row for this one
				_p.lockMasks[_lp.track][_lp.page] &= static_cast<uint8_t>(~(1u << _lp.param));
				return -1;
			}
			const auto r = static_cast<size_t>(made);
			for(size_t i = _p.lockRowCount; i > r; --i)
				_p.lockRows[i] = _p.lockRows[i - 1];
			_p.lockRows[r].fill(MmPattern::g_noLock);
			++_p.lockRowCount;
			return static_cast<int>(r);
		}
		bool setLock(MmPattern& _p, const ed::MmLockParam& _lp, const size_t _s, const uint8_t _v)
		{
			const auto r = rowFor(_p, _lp);
			if(r < 0)
				return false;
			_p.lockRows[static_cast<size_t>(r)][_s] = _v;
			return true;
		}
		// a row that holds no lock any more goes (its parameter is no longer locked)
		void dropEmptyRow(MmPattern& _p, const ed::MmLockParam& _lp)
		{
			const auto r = ed::mmLockRow(_p, _lp);
			if(r < 0)
				return;
			const auto& row = _p.lockRows[static_cast<size_t>(r)];
			if(std::all_of(row.begin(), row.end(), [](const uint8_t _v) { return _v == MmPattern::g_noLock; }))
				removeRow(_p, static_cast<size_t>(r));
		}
		void clearLock(MmPattern& _p, const ed::MmLockParam& _lp, const size_t _s)
		{
			const auto r = ed::mmLockRow(_p, _lp);
			if(r < 0)
				return;
			_p.lockRows[static_cast<size_t>(r)][_s] = MmPattern::g_noLock;
			dropEmptyRow(_p, _lp);
		}
		// the locked parameters of a track: a synth track's pages 0-6, a MIDI track's page 7
		std::vector<ed::MmLockParam> trackLocks(const MmPattern& _p, const Track& _tr)
		{
			auto& p = part(_p, _tr);
			std::vector<ed::MmLockParam> out;
			for(const auto& lp : ed::mmLockParams(p))
				if(lp.track == _tr.t && (lp.page == 7) == _tr.midi)
					out.push_back(lp);
			return out;
		}
		void clearStepLocks(MmPattern& _p, const Track& _tr, const size_t _s)
		{
			auto& p = part(_p, _tr);
			for(const auto& lp : trackLocks(p, _tr))
				clearLock(p, lp, _s);
		}

		// ---- a step's value ----
		std::optional<StepValue> stepValue(const Value* _v, std::string& _error)
		{
			StepValue s;
			if(!_v || _v->isNull())
				return s;
			if(!_v->isObject())
			{
				_error = "v: null, {off:true} or {n, a, f, l}";
				return {};
			}
			const auto bit = [&](const char* _k)
			{
				const auto* b = _v->find(_k);
				return b && (b->isBool() ? b->asBool() : b->isNumber() && b->asNumber() != 0);
			};
			if(bit("off"))
			{
				s.kind = StepValue::Kind::Off;
				return s;
			}
			s.kind = StepValue::Kind::On;
			s.a = bit("a");
			s.f = bit("f");
			s.l = bit("l");
			if(const auto* n = _v->find("n"); n && !n->isNull())
			{
				if(!n->isArray() || n->asArray().size() > 16)
				{
					_error = "v.n: a list of up to 16 notes";
					return {};
				}
				for(const auto& x : n->asArray())
				{
					if(!x.isNumber() || x.asNumber() != std::floor(x.asNumber()) || x.asNumber() < 0 || x.asNumber() > 127)
					{
						_error = "v.n: notes are 0-127";
						return {};
					}
					s.notes.push_back(static_cast<uint8_t>(x.asNumber()));
				}
			}
			s.trig = !bit("notrig") || !s.notes.empty();
			return s;
		}

		StepValue stepAt(const MmPattern& _p, const Track& _tr, const size_t _s)
		{
			auto& p = part(_p, _tr);
			StepValue v;
			if(_tr.midi)
			{
				if(ed::mmStepSet(p.midiNoteOff[_tr.t], _s))
					v.kind = StepValue::Kind::Off;
				else if(ed::mmStepSet(p.midiTrig[_tr.t], _s))
				{
					v.kind = StepValue::Kind::On;
					v.a = v.f = v.l = true;
					for(size_t i = 0; i < p.midiNoteCount; ++i)
						if(p.midiNotes[i] != 0xffff)
						{
							const auto e = ed::mmNoteEntry(p.midiNotes[i]);
							if(e.track == _tr.t && e.step == _s)
								v.notes.push_back(e.note);
						}
					if(!ed::mmStepSet(p.midiNote[_tr.t], _s))
						v.notes.clear();
				}
				return v;
			}
			if(ed::mmStepSet(p.noteOff[_tr.t], _s))
			{
				v.kind = StepValue::Kind::Off;
				return v;
			}
			const bool trig = ed::mmStepSet(p.pitch[_tr.t], _s);
			if(!(trig || ed::mmStepSet(p.amp[_tr.t], _s) || ed::mmStepSet(p.filter[_tr.t], _s) || ed::mmStepSet(p.lfo[_tr.t], _s)))
				return v;
			v.kind = StepValue::Kind::On;
			v.trig = trig;
			v.a = ed::mmStepSet(p.amp[_tr.t], _s);
			v.f = ed::mmStepSet(p.filter[_tr.t], _s);
			v.l = ed::mmStepSet(p.lfo[_tr.t], _s);
			if(p.notes[_tr.t][_s] != MmPattern::g_noNote)
			{
				v.notes.push_back(p.notes[_tr.t][_s]);
				if(ed::mmStepSet(p.chord[_tr.t], _s))
					for(size_t i = 0; i < p.chordNoteCount; ++i)
						if(p.chordNotes[i] != 0xffff)
						{
							const auto e = ed::mmNoteEntry(p.chordNotes[i]);
							if(e.track == _tr.t && e.step == _s)
								v.notes.push_back(e.note);
						}
			}
			return v;
		}

		// Step s of a track becomes _v: an empty step or a NOTE OFF loses its locks; slide and swing stay (tracks of
		// their own). False (and the reason) when a note pool is full.
		bool setStep(MmPattern& _p, const Track& _tr, const size_t _s, StepValue _v, std::string& _error)
		{
			auto& p = part(_p, _tr);
			const auto bit = ed::mmStepBit(_s);
			for(auto* m : stepMasks(p, _tr))
				*m &= ~bit;
			if(_tr.midi)
			{
				auto pool = midiPool(p);
				pool.remove([&](const ed::MmNoteEntry& _e) { return _e.track == _tr.t && _e.step == _s; });
				if(_v.kind == StepValue::Kind::On)
				{
					p.midiTrig[_tr.t] |= bit;
					if(!_v.notes.empty())
						p.midiNote[_tr.t] |= bit;
					for(const auto n : _v.notes)
						if(!pool.insert({_tr.t, static_cast<uint8_t>(_s), n}))
						{
							_error = "A pattern holds at most 400 MIDI notes";
							return false;
						}
				}
				store(p, pool);
			}
			else
			{
				auto pool = chordPool(p);
				pool.remove([&](const ed::MmNoteEntry& _e) { return _e.track == _tr.t && _e.step == _s; });
				p.notes[_tr.t][_s] = MmPattern::g_noNote;
				// a step with neither a trig nor an envelope trig is empty
				if(_v.kind == StepValue::Kind::On && !_v.trig && !_v.a && !_v.f && !_v.l)
					_v.kind = StepValue::Kind::Empty;
				if(_v.kind == StepValue::Kind::On)
				{
					if(_v.trig)
						p.pitch[_tr.t] |= bit;
					if(_v.a) p.amp[_tr.t] |= bit;
					if(_v.f) p.filter[_tr.t] |= bit;
					if(_v.l) p.lfo[_tr.t] |= bit;
					if(!_v.notes.empty())
					{
						p.notes[_tr.t][_s] = _v.notes.front();
						if(_v.notes.size() > 1)
							p.chord[_tr.t] |= bit;
						for(size_t k = 1; k < _v.notes.size(); ++k)
							if(!pool.insert({_tr.t, static_cast<uint8_t>(_s), _v.notes[k]}))
							{
								_error = "A pattern holds at most 192 chord notes";
								return false;
							}
					}
				}
				store(p, pool);
			}
			if(_v.kind == StepValue::Kind::Off)
				(_tr.midi ? p.midiNoteOff[_tr.t] : p.noteOff[_tr.t]) |= bit;
			if(_v.kind != StepValue::Kind::On)
				clearStepLocks(p, _tr, _s);
			return true;
		}

		void setBit(uint64_t& _bits, const size_t _s, const bool _on) { _bits = _on ? _bits | ed::mmStepBit(_s) : _bits & ~ed::mmStepBit(_s); }

		// ---- pattern edits ----
		int patLength(const MmPattern& _p) { return std::max<int>(2, std::min<int>(64, _p.length)); }

		std::optional<MmPattern> step(MmPattern _p, const In& _in)
		{
			std::string error;
			const auto v = stepValue(_in.a.value("v"), error);
			if(!v || !setStep(_p, trackOf(_in.a.integer("t")), static_cast<size_t>(_in.a.integer("s")), *v, error))
			{
				_in.a.error(error);
				return {};
			}
			return _p;
		}

		std::optional<MmPattern> slide(MmPattern _p, const In& _in)
		{
			setBit(slideOf(_p, trackOf(_in.a.integer("t"))), static_cast<size_t>(_in.a.integer("s")), _in.a.flag("on"));
			return _p;
		}

		std::optional<MmPattern> swingStep(MmPattern _p, const In& _in)
		{
			setBit(swingOf(_p, trackOf(_in.a.integer("t"))), static_cast<size_t>(_in.a.integer("s")), _in.a.flag("on"));
			return _p;
		}

		// the page of a lock's parameter: a synth track names one of 0-6, a MIDI track's is 7
		std::optional<int> lockPage(const In& _in, const Track& _tr)
		{
			if(_tr.midi)
			{
				if(_in.a.has("page") && _in.a.integer("page") != 7)
				{
					_in.a.error("page: a MIDI track's values are on its MIDI page (7)");
					return {};
				}
				return 7;
			}
			if(!_in.a.has("page") || _in.a.integer("page") > 6)
			{
				_in.a.error("page: a synth track's page is 0-6 (SYN AMP FLT EFX LF1 LF2 LF3)");
				return {};
			}
			return _in.a.integer("page");
		}

		std::optional<MmPattern> lock(MmPattern _p, const In& _in)
		{
			const auto tr = trackOf(_in.a.integer("t"));
			auto& p = part(_p, tr);
			const auto page = lockPage(_in, tr);
			if(!page)
				return {};
			const auto s = static_cast<size_t>(_in.a.integer("s"));
			const auto lp = lockParam(tr, *page, _in.a.integer("i"));
			if(!_in.a.has("v"))
			{
				clearLock(p, lp, s);
				return _p;
			}
			if(!ed::mmStepSet(holds(p, tr), s))
			{
				_in.a.error("A step without a trig cannot hold a lock");
				return {};
			}
			if(!setLock(p, lp, s, static_cast<uint8_t>(_in.a.integer("v"))))
			{
				_in.a.error("All 62 locked parameters are in use. Clear one before you lock a new parameter.");
				return {};
			}
			return _p;
		}

		std::optional<MmPattern> clearLane(MmPattern _p, const In& _in)
		{
			const auto tr = trackOf(_in.a.integer("t"));
			auto& p = part(_p, tr);
			const auto page = lockPage(_in, tr);
			if(!page)
				return {};
			if(const auto r = ed::mmLockRow(p, lockParam(tr, *page, _in.a.integer("i"))); r >= 0)
				removeRow(p, static_cast<size_t>(r));
			return _p;
		}

		std::optional<MmPattern> clearLocks(MmPattern _p, const In& _in)
		{
			const int t = _in.a.integer("t");
			auto& p = part(_p, trackOf(t));
			const auto locks = trackLocks(p, trackOf(t));
			for(const auto& lp : locks)
				removeRow(p, static_cast<size_t>(ed::mmLockRow(p, lp)));
			_in.note = locks.empty() ? trackName(t) + " has no locks" : "Cleared every lock of " + trackName(t);
			return _p;
		}

		std::optional<MmPattern> clearPattern(MmPattern _p, const In& _in)
		{
			std::string error;
			for(int row = 0; row < rowCount(_p); ++row)
			{
				const auto tr = trackOf(trackOnRow(_p, row));
				for(size_t s = 0; s < MmPattern::g_steps; ++s)
					setStep(_p, tr, s, StepValue{}, error);
				slideOf(_p, tr) = 0;
			}
			_in.note = "Cleared the pattern: every track's notes, slides and locks";
			return _p;
		}

		// The range edit (the generators, every-n fill): rows [{t, steps: [[s, v]...], slide?, locks?}].
		std::optional<MmPattern> steps(MmPattern _p, const In& _in)
		{
			const int from = _in.a.integer("from"), to = _in.a.integer("to");
			if(to <= from)
			{
				_in.a.error("Empty step range");
				return {};
			}
			const auto& rows = _in.a.value("rows")->asArray();
			if(rows.empty() || rows.size() > static_cast<size_t>(rowCount(_p)))
			{
				_in.a.error("rows: 1 to " + std::to_string(rowCount(_p)) + " rows");
				return {};
			}
			const auto intIn = [](const Value& _x, const int _min, const int _max) -> std::optional<int>
			{
				if(!_x.isNumber() || _x.asNumber() != std::floor(_x.asNumber()) || _x.asNumber() < _min || _x.asNumber() > _max)
					return {};
				return static_cast<int>(_x.asNumber());
			};
			uint32_t seen = 0;
			for(size_t j = 0; j < rows.size(); ++j)
			{
				const auto where = "rows[" + std::to_string(j) + "]";
				const auto& r = rows[j];
				const auto t = r.isObject() && r.find("t") ? intIn(*r.find("t"), 0, rowCount(_p) - 1) : std::nullopt;
				const auto* list = t ? r.find("steps") : nullptr;
				if(!t || !list || !list->isArray())
				{
					_in.a.error(where + ": expected {t, steps: [[s, v]...]}");
					return {};
				}
				if(seen >> *t & 1)
				{
					_in.a.error(where + ": " + trackName(*t) + " is in two rows");
					return {};
				}
				seen |= 1u << *t;
				const auto tr = trackOf(*t);
				auto& p = part(_p, tr);
				std::map<int, StepValue> want;
				for(const auto& e : list->asArray())
				{
					const auto s = e.isArray() && e.asArray().size() == 2 ? intIn(e.asArray()[0], from, to - 1) : std::nullopt;
					std::string error;
					const auto v = s ? stepValue(&e.asArray()[1], error) : std::nullopt;
					if(!v)
					{
						_in.a.error(where + ".steps: " + (error.empty() ? "[s, v] with s in the range" : error));
						return {};
					}
					want[*s] = *v;
				}
				for(int s = from; s < to; ++s)
				{
					std::string error;
					const auto it = want.find(s);
					if(!setStep(p, tr, static_cast<size_t>(s), it == want.end() ? StepValue{} : it->second, error))
					{
						_in.a.error(error);
						return {};
					}
				}
				if(const auto* sl = r.find("slide"); sl && sl->isArray())
				{
					auto& bits = slideOf(p, tr);
					bits &= ~deskCore::stepRange(static_cast<size_t>(from), static_cast<size_t>(to));
					for(const auto& x : sl->asArray())
						if(const auto s = intIn(x, from, to - 1))
							bits |= ed::mmStepBit(static_cast<size_t>(*s));
				}
				if(const auto* lk = r.find("locks"); lk && lk->isArray())
				{
					for(const auto& lp : trackLocks(p, tr))
					{
						for(int s = from; s < to; ++s)
							if(const auto row = ed::mmLockRow(p, lp); row >= 0)
								p.lockRows[static_cast<size_t>(row)][static_cast<size_t>(s)] = MmPattern::g_noLock;
						dropEmptyRow(p, lp);
					}
					for(const auto& x : lk->asArray())
					{
						const auto& a = x.isArray() && x.asArray().size() == 4 ? x.asArray() : Value::Array{};
						const auto pg = a.empty() ? std::nullopt : intIn(a[0], tr.midi ? 7 : 0, tr.midi ? 7 : 6);
						const auto i = a.empty() ? std::nullopt : intIn(a[1], 0, 7);
						const auto s = a.empty() ? std::nullopt : intIn(a[2], from, to - 1);
						const auto v = a.empty() ? std::nullopt : intIn(a[3], 0, 127);
						if(!pg || !i || !s || !v)
						{
							_in.a.error(where + ".locks: [page, i, s, v] with s in the range");
							return {};
						}
						if(!setLock(p, lockParam(tr, *pg, *i), static_cast<size_t>(*s), static_cast<uint8_t>(*v)))
						{
							_in.a.error("All 62 locked parameters are in use");
							return {};
						}
					}
				}
			}
			_in.note = rows.size() == 1 ? "Set the steps of " + trackName(rows[0].find("t") ? static_cast<int>(rows[0].find("t")->asNumber()) : 0)
				: "Set the steps of " + std::to_string(rows.size()) + " tracks";
			return _p;
		}

		std::optional<MmPattern> rotate(MmPattern _p, const In& _in)
		{
			const int t = _in.a.integer("t"), by = _in.a.integer("by");
			const auto tr = trackOf(t);
			auto& p = part(_p, tr);
			const size_t len = static_cast<size_t>(patLength(_p));
			if(by % static_cast<int>(len) == 0)
				return _p;
			for(auto* m : stepMasks(p, tr))
				*m = deskCore::rotatedBits(*m, by, len);
			slideOf(p, tr) = deskCore::rotatedBits(slideOf(p, tr), by, len);
			const auto moveEntries = [&](auto _pool)
			{
				for(size_t i = 0; i < _pool.count; ++i)
				{
					if(_pool.e[i] == 0xffff)
						continue;
					auto x = ed::mmNoteEntry(_pool.e[i]);
					if(x.track == tr.t && x.step < len)
						x.step = static_cast<uint8_t>(deskCore::rotatedStep(x.step, by, len));
					_pool.e[i] = ed::mmNoteEntryWord(x);
				}
				_pool.sort();
			};
			if(tr.midi)
				moveEntries(midiPool(_p));
			else
			{
				deskCore::rotateRow(p.notes[tr.t], by, len);
				moveEntries(chordPool(p));
			}
			for(const auto& lp : trackLocks(p, tr))
				if(const auto row = ed::mmLockRow(p, lp); row >= 0)
					deskCore::rotateRow(p.lockRows[static_cast<size_t>(row)], by, len);
			_in.note = "Rotated " + trackName(t) + (by > 0 ? " later" : " earlier");
			return _p;
		}

		// The second half of one layer becomes a copy of its first _len steps. False: a note pool is full.
		bool doublePart(MmPattern& _p, const size_t _len, const In& _in)
		{
			for(auto* masks : {&_p.amp, &_p.filter, &_p.lfo, &_p.noteOff, &_p.midiTrig, &_p.midiNoteOff, &_p.pitch, &_p.chord, &_p.midiNote,
				&_p.slide, &_p.swing, &_p.midiSlide, &_p.midiSwing})
				for(auto& bits : *masks)
					bits = deskCore::doubledBits(bits, _len);
			for(auto& row : _p.notes)
				deskCore::doubleRow(row, _len, MmPattern::g_noNote);
			ed::mmCountLockRows(_p);
			for(size_t r = 0; r < _p.lockRowCount; ++r)
				deskCore::doubleRow(_p.lockRows[r], _len, MmPattern::g_noLock);
			// the note pools: the new half's entries are copies of the first half's (a chord note belongs to a chord step)
			const auto copyEntries = [&](auto _pool, const auto _attached, const char* _what)
			{
				_pool.remove([&](const ed::MmNoteEntry& _e) { return _e.step >= _len && _e.step < 2 * _len; });
				std::vector<ed::MmNoteEntry> add;
				for(size_t i = 0; i < _pool.count; ++i)
					if(_pool.e[i] != 0xffff)
					{
						const auto x = ed::mmNoteEntry(_pool.e[i]);
						if(x.step < _len && _attached(x))
							add.push_back({x.track, static_cast<uint8_t>(x.step + _len), x.note});
					}
				for(const auto& x : add)
					if(!_pool.insert(x))
					{
						_in.a.error(std::string("The doubled pattern holds more ") + _what + " than the machine can");
						return false;
					}
				store(_p, _pool);
				return true;
			};
			const auto chord = _p.chord;
			if(!copyEntries(chordPool(_p), [&](const ed::MmNoteEntry& _x) { return _x.track < 6 && ed::mmStepSet(chord[_x.track], _x.step); }, "chord notes")
				|| !copyEntries(midiPool(_p), [](const ed::MmNoteEntry& _x) { return _x.track < 6; }, "MIDI notes"))
				return false;
			return true;
		}

		std::optional<MmPattern> doublePattern(MmPattern _p, const In& _in)
		{
			const size_t len = _p.length;
			if(len * 2 > MmPattern::g_steps)
			{
				_in.a.error("A pattern of " + std::to_string(len) + " steps cannot double: 64 steps is the longest");
				return {};
			}
			if(!doublePart(_p, len, _in))
				return {};
			for(auto& l : _p.more)
				if(!doublePart(l, len, _in))
					return {};
			_p.length = static_cast<uint8_t>(len * 2);
			_in.note = "Doubled the pattern: " + std::to_string(len) + " to " + std::to_string(len * 2) + " steps, the new half a copy";
			return _p;
		}

		std::optional<MmPattern> length(MmPattern _p, const In& _in)
		{
			_p.length = static_cast<uint8_t>(_in.a.integer("v"));
			return _p;
		}

		std::optional<MmPattern> speed(MmPattern _p, const In& _in)
		{
			static const std::array<const char*, 4> names{"1X", "2X", "3/4X", "3/2X"};
			for(size_t i = 0; i < names.size(); ++i)
				if(_in.a.text("v") == names[i])
					_p.multiplier = static_cast<uint8_t>(i);
			return _p;
		}

		std::optional<MmPattern> swing(MmPattern _p, const In& _in)
		{
			_p.swingAmount = static_cast<uint8_t>(_in.a.integer("v") - 50);
			return _p;
		}

		std::optional<MmPattern> transpose(MmPattern _p, const In& _in)
		{
			if(!_in.a.has("t"))
			{
				if(!_in.a.has("v") || _in.a.has("scale") || _in.a.has("key"))
				{
					_in.a.error("the pattern's transpose: v only (a track's: t)");
					return {};
				}
				_p.patternTranspose = static_cast<int8_t>(_in.a.integer("v"));
				return _p;
			}
			const auto tr = trackOf(_in.a.integer("t"));
			auto& p = part(_p, tr);
			auto& x = tr.midi ? p.midiTranspose : p.transpose;
			if(_in.a.has("v"))
				x.track[tr.t] = static_cast<int8_t>(_in.a.integer("v"));
			if(_in.a.has("scale"))
				x.scale[tr.t] = static_cast<uint8_t>(_in.a.integer("scale"));
			if(_in.a.has("key"))
				x.key[tr.t] = static_cast<uint8_t>(_in.a.integer("key"));
			return _p;
		}

		std::optional<MmPattern> arp(MmPattern _p, const In& _in)
		{
			const auto tr = trackOf(_in.a.integer("t"));
			auto& p = part(_p, tr);
			auto& a = tr.midi ? p.midiArp : p.arp;
			const auto& f = _in.a.text("field");
			const int v = _in.a.integer("v");
			const auto within = [&](const int _min, const int _max)
			{
				if(v >= _min && v <= _max)
					return true;
				_in.a.error(f + ": " + std::to_string(v) + " is outside " + std::to_string(_min) + ".." + std::to_string(_max));
				return false;
			};
			const auto u8 = static_cast<uint8_t>(v);
			if(f == "play") { if(!within(0, 4)) return {}; a.playOjmp[tr.t] = static_cast<uint8_t>((a.playOjmp[tr.t] & 0xf8) | u8); }
			else if(f == "ojmp") { if(!within(0, 15)) return {}; a.playOjmp[tr.t] = static_cast<uint8_t>((a.playOjmp[tr.t] & 0x07) | ((u8 & 15) << 3)); }
			else if(f == "mode") { if(!within(0, 3)) return {}; a.mode[tr.t] = u8; }
			else if(f == "range") { if(!within(0, 8)) return {}; a.range[tr.t] = u8; }
			else if(f == "speed") { if(!within(0, 127)) return {}; a.speed[tr.t] = u8; }
			else if(f == "length") { if(!within(1, 16)) return {}; a.length[tr.t] = u8; }
			else if(f == "trigs")
			{
				if(tr.midi)
				{
					_in.a.error("trigs: a MIDI track's arpeggiator has no envelope switches");
					return {};
				}
				if(!within(0, 7)) return {};
				a.trigs[tr.t] = u8;
			}
			else if(f == "step")
			{
				if(!_in.a.has("i"))
				{
					_in.a.error("step: i, the arpeggiator's step 0-15");
					return {};
				}
				if(v != 255 && !within(0, 127))
					return {};
				a.steps[tr.t][static_cast<size_t>(_in.a.integer("i"))] = u8;
			}
			return _p;
		}

		// ---- blocks of steps (DESIGN-step-selection.md §7): steps [from, to) of tracks t to t + n - 1 (n 1 without it), a
		// selection or a track page; where a block put down lands is deskCore::blockLanding, as on the Machinedrum ----
		struct StepRange
		{
			int track, rows, from, to;
		};
		std::string tracksName(const MmPattern& _p, const int _t, const int _rows)
		{
			return _rows == 1 ? trackName(_t) : trackName(_t) + "-" + trackName(trackOnRow(_p, rowOf(_p, _t) + _rows - 1));
		}
		std::string rangeName(const MmPattern& _p, const StepRange& _r)
		{
			return tracksName(_p, _r.track, _r.rows) + ", steps " + std::to_string(_r.from + 1) + "-" + std::to_string(_r.to);
		}
		std::optional<StepRange> stepRange(const MmPattern& _p, const In& _in)
		{
			const int t = _in.a.integer("t"), n = _in.a.has("n") ? _in.a.integer("n") : 1, from = _in.a.integer("from"), to = _in.a.integer("to");
			if(rowOf(_p, t) + n > rowCount(_p))
			{
				_in.a.error("n: " + std::to_string(n) + " tracks from " + trackName(t) + " go past M6");
				return {};
			}
			if(to <= from)
			{
				_in.a.error("Empty step range");
				return {};
			}
			return StepRange{t, n, from, to};
		}

		// The block's steps as values, per track: its steps, slides and every lock.
		Clipboard::Steps takeSteps(const MmPattern& _p, const StepRange& _r)
		{
			Clipboard::Steps c;
			c.length = static_cast<size_t>(_r.to - _r.from);
			for(int i = 0; i < _r.rows; ++i)
			{
				const auto tr = trackOf(trackOnRow(_p, rowOf(_p, _r.track) + i));
				const auto& p = part(_p, tr);
				Clipboard::Steps::Row row;
				row.midi = tr.midi;
				const auto locks = trackLocks(p, tr);
				const auto slide = tr.midi ? p.midiSlide[tr.t] : p.slide[tr.t];
				for(int s = _r.from; s < _r.to; ++s)
				{
					const auto rel = static_cast<uint8_t>(s - _r.from);
					row.steps.push_back(stepAt(p, tr, static_cast<size_t>(s)));
					if(ed::mmStepSet(slide, static_cast<size_t>(s)))
						row.slide |= ed::mmStepBit(rel);
					for(const auto& lp : locks)
					{
						const auto lr = ed::mmLockRow(p, lp);
						if(lr < 0)
							continue;
						const auto v = p.lockRows[static_cast<size_t>(lr)][static_cast<size_t>(s)];
						if(v != MmPattern::g_noLock)
							row.locks[{lp.page, lp.param}][rel] = v;
					}
				}
				c.rows.push_back(std::move(row));
			}
			return c;
		}

		// The kit the pattern plays, for the parameters its machines have: the kit that plays when it is there.
		const MmKit* kitOf(const Documents& _docs, const MmPattern& _p)
		{
			if(_docs.working)
				return &_docs.working->kit;
			const auto it = _docs.kits.find(_p.kit);
			return it == _docs.kits.end() ? nullptr : &it->second;
		}

		// What a block put down did: where it landed, and what it left out.
		struct Put
		{
			deskCore::BlockLanding land;
			size_t otherKind = 0, noParam = 0, full = 0;
		};

		// Puts a block down with its first step at _at on track _track: each row replaces what the steps under it
		// held (its steps, slides and locks), _span steps from _at (the block's length; a page paste may ask for more:
		// the steps past the block are cleared). It stops at the pattern's length and at M6; a row lands only on a
		// track of its kind (synth on synth, MIDI on MIDI; others are counted); a lock of a synthesis parameter the
		// track's machine has not, or one that needs a new row while all 62 are in use, is skipped (counted). False
		// (and the error) when no row has a track of its kind, or a note pool is full.
		bool putSteps(MmPattern& _p, const Clipboard::Steps& _c, const int _track, const int _at, const size_t _span, const In& _in, Put& _put)
		{
			_put.land = deskCore::blockLanding(_c.rows.size(), _span, static_cast<size_t>(rowOf(_p, _track)), static_cast<size_t>(_at), static_cast<size_t>(rowCount(_p)),
				static_cast<size_t>(patLength(_p)));
			const auto* kit = kitOf(_in.docs, _p);
			for(size_t r = 0; r < _put.land.rows; ++r)
			{
				const auto& row = _c.rows[r];
				const auto tr = trackOf(trackOnRow(_p, rowOf(_p, _track) + static_cast<int>(r)));
				auto& p = part(_p, tr);
				if(row.midi != tr.midi)
				{
					++_put.otherKind;
					continue;
				}
				// what the steps under the row held goes: their locks too (a step that stays a trig would keep them)
				for(size_t k = 0; k < _put.land.steps; ++k)
					clearStepLocks(p, tr, static_cast<size_t>(_at) + k);
				std::string error;
				for(size_t k = 0; k < _put.land.steps; ++k)
				{
					const auto s = static_cast<size_t>(_at) + k;
					if(!setStep(p, tr, s, k < row.steps.size() ? row.steps[k] : StepValue{}, error))
					{
						_in.a.error(error);
						return false;
					}
					setBit(slideOf(p, tr), s, row.slide >> k & 1);
				}
				const auto* machine = kit && !tr.midi ? ed::mmMachine(part(*kit, tr).machines[tr.t]) : nullptr;
				for(const auto& [param, steps] : row.locks)
				{
					// a synthesis page parameter this track's machine does not have is skipped
					if(param.first == 0 && machine && !(machine->synth[param.second] && *machine->synth[param.second]))
					{
						++_put.noParam;
						continue;
					}
					for(const auto& [rel, v] : steps)
					{
						const auto s = static_cast<size_t>(_at) + rel;
						if(rel >= _put.land.steps || !ed::mmStepSet(holds(p, tr), s))
							continue;
						if(!setLock(p, lockParam(tr, param.first, param.second), s, v))
							++_put.full;
					}
				}
			}
			if(_put.land.rows && _put.otherKind == _put.land.rows)
			{
				_in.a.error("Track pages paste between synth tracks or between MIDI tracks");
				return false;
			}
			return true;
		}
		std::string putNote(const std::string& _verb, const Put& _put, const int _track, const int _at, const MmPattern& _p)
		{
			auto note = deskCore::blockNote(_verb, tracksName(_p, _track, static_cast<int>(_put.land.rows)), static_cast<size_t>(_at), _put.land,
				static_cast<size_t>(patLength(_p)), "M6");
			if(_put.otherKind)
				note += ". " + std::to_string(_put.otherKind) + " track(s) of the other kind left out: synth steps paste onto synth tracks, MIDI steps onto MIDI tracks";
			if(_put.noParam)
				note += ". " + std::to_string(_put.noParam) + " lock(s) skipped: this machine has no such parameter";
			if(_put.full)
				note += ". " + std::to_string(_put.full) + " lock(s) skipped: all 62 locked parameters are in use";
			return note;
		}
		// The first step a block is put down at: within the pattern's length.
		bool putAt(const MmPattern& _p, const In& _in, const int _at)
		{
			if(_at < patLength(_p))
				return true;
			_in.a.error("Step " + std::to_string(_at + 1) + " is past the pattern's length (" + std::to_string(patLength(_p)) + ")");
			return false;
		}

		std::optional<MmPattern> clearSteps(MmPattern _p, const In& _in)
		{
			const auto r = stepRange(_p, _in);
			if(!r)
				return {};
			std::string error;
			for(int i = 0; i < r->rows; ++i)
			{
				const auto tr = trackOf(trackOnRow(_p, rowOf(_p, r->track) + i));
				for(int s = r->from; s < r->to; ++s)
					setStep(_p, tr, static_cast<size_t>(s), StepValue{}, error);
				slideOf(_p, tr) &= ~deskCore::stepRange(static_cast<size_t>(r->from), static_cast<size_t>(r->to));
			}
			_in.note = "Cleared " + rangeName(_p, *r);
			return _p;
		}

		// MM-083, MM-184, MM-203: the locks of the steps in [from, to) of tracks t to t + n - 1 go, their notes stay (the
		// machine's TRIG + PLAY in grid recording, "CLEAR NOTE LOCKS", manual 1-50, 1-57)
		// MM-095: the kit the pattern plays (manual 1-18). The firmware takes it with the dump; over the pattern that plays
		// it loads that kit at once (gapProbesFirmwareTest w12patkit)
		std::optional<MmPattern> patternKit(MmPattern _p, const In& _in)
		{
			_p.kit = static_cast<uint8_t>(_in.a.integer("v"));
			_in.note = ed::mmPatternName(_p.position) + " plays kit " + std::to_string(_p.kit + 1);
			return _p;
		}

		std::optional<MmPattern> clearStepLocks(MmPattern _p, const In& _in)
		{
			const auto r = stepRange(_p, _in);
			if(!r)
				return {};
			// how many locks the pattern holds
			const auto count = [&]
			{
				size_t n = 0;
				const auto add = [&n](const MmPattern& _l)
				{
					for(size_t row = 0; row < std::min<size_t>(ed::mmLockParams(_l).size(), MmPattern::g_lockRows); ++row)
						n += MmPattern::g_steps - static_cast<size_t>(std::count(_l.lockRows[row].begin(), _l.lockRows[row].end(), MmPattern::g_noLock));
				};
				add(_p);
				for(const auto& l : _p.more)
					add(l);
				return n;
			};
			const auto before = count();
			for(int i = 0; i < r->rows; ++i)
				for(int s = r->from; s < r->to; ++s)
					clearStepLocks(_p, trackOf(trackOnRow(_p, rowOf(_p, r->track) + i)), static_cast<size_t>(s));
			const auto after = count();
			_in.note = before == after ? rangeName(_p, *r) + ": no locks" : "Cleared " + std::to_string(before - after) + " lock(s) of " + rangeName(_p, *r) + "; the notes stay";
			return _p;
		}

		std::optional<MmPattern> copySteps(MmPattern _p, const In& _in)
		{
			const auto r = stepRange(_p, _in);
			if(!r)
				return {};
			_in.clip.steps = takeSteps(_p, *r);
			_in.note = "Copied " + rangeName(_p, *r);
			return _p;
		}

		// The clipboard's block with its first step at from on track t; to (a page paste): [from, to) is cleared
		// past the block.
		std::optional<MmPattern> pasteSteps(MmPattern _p, const In& _in)
		{
			if(!_in.clip.steps)
			{
				_in.a.error("Copy a track page first");
				return {};
			}
			const auto& c = *_in.clip.steps;
			const int t = _in.a.integer("t"), from = _in.a.integer("from");
			const int to = _in.a.has("to") ? _in.a.integer("to") : from + static_cast<int>(c.length);
			if(to <= from)
			{
				_in.a.error("Empty step range");
				return {};
			}
			Put put;
			if(!putAt(_p, _in, from) || !putSteps(_p, c, t, from, static_cast<size_t>(to - from), _in, put))
				return {};
			_in.note = putNote("Pasted into", put, t, from, _p);
			return _p;
		}

		// A block of this pattern copied to another place in it (step at, track dt; its own track without dt), the
		// clipboard untouched: duplicate (at = to) and the ⌘-drag of a selection. The block is read before it is put
		// down, so a drop over its own source is fine.
		std::optional<MmPattern> copyStepsTo(MmPattern _p, const In& _in)
		{
			const auto r = stepRange(_p, _in);
			if(!r)
				return {};
			const int at = _in.a.integer("at"), dt = _in.a.has("dt") ? _in.a.integer("dt") : r->track;
			const auto block = takeSteps(_p, *r);
			Put put;
			if(!putAt(_p, _in, at) || !putSteps(_p, block, dt, at, block.length, _in, put))
				return {};
			_in.note = putNote("Copied " + rangeName(_p, *r) + " to", put, dt, at, _p);
			return _p;
		}

		const Edits<MmPattern>& patternEdits()
		{
			static const Edits<MmPattern> edits{
				{"step", step}, {"slide", slide}, {"swingStep", swingStep}, {"lock", lock}, {"clearLane", clearLane},
				{"clearLocks", clearLocks}, {"clearPattern", clearPattern}, {"steps", steps}, {"rotate", rotate},
				{"doublePattern", doublePattern}, {"length", length}, {"speed", speed}, {"swing", swing}, {"transpose", transpose},
				{"arp", arp}, {"clearSteps", clearSteps}, {"clearStepLocks", clearStepLocks}, {"patternKit", patternKit}, {"copySteps", copySteps}, {"pasteSteps", pasteSteps}, {"copyStepsTo", copyStepsTo}};
			return edits;
		}

		// ---- the kit that plays (its working kit) ----
		std::optional<MmKit> level(MmKit _k, const In& _in)
		{
			const auto tr = trackOf(_in.a.integer("t"));
			part(_k, tr).levels[tr.t] = static_cast<uint8_t>(_in.a.integer("v"));
			return _k;
		}

		// as the firmware's 0x5C: on a machine that takes no input (not an FX machine) it clears the input too (measured,
		// mmEditorProbeFirmwareTest inputs)
		std::optional<MmKit> route(MmKit _k, const In& _in)
		{
			const auto tr = trackOf(_in.a.integer("t"));
			auto& k = part(_k, tr);
			const size_t t = tr.t;
			ed::mmSetKitOutputs(k, t, static_cast<uint8_t>(_in.a.integer("out")));
			if(const auto* m = ed::mmMachine(k.machines[t]); !m || !m->fx)
				ed::mmSetKitInput(k, t, std::nullopt);
			return _k;
		}

		// Only an FX machine takes an input: the firmware's 0x5C sets nothing else on another machine (measured,
		// mmEditorProbeFirmwareTest inputs)
		std::optional<MmKit> input(MmKit _k, const In& _in)
		{
			const auto tr = trackOf(_in.a.integer("t"));
			auto& k = part(_k, tr);
			const size_t t = tr.t;
			const auto* m = ed::mmMachine(k.machines[t]);
			if(!m || !m->fx)
			{
				_in.a.error("only an FX machine takes an input; " + trackName(_in.a.integer("t")) + " is " + (m ? m->name : std::string("?")));
				return {};
			}
			ed::mmSetKitInput(k, t, static_cast<uint8_t>(_in.a.integer("v")));
			return _k;
		}

		std::optional<MmKit> param(MmKit _k, const In& _in)
		{
			const auto tr = trackOf(_in.a.integer("t"));
			const auto i = static_cast<size_t>(_in.a.integer("i"));
			const auto v = static_cast<uint8_t>(_in.a.integer("v"));
			if(ed::mmIsSecond(_in.a.integer("t")) && _in.a.integer("page") == 7)	// BLEND and what goes with it
			{
				part(_k, tr).tracks[tr.t].midi[i] = v;
				return _k;
			}
			if(_in.a.integer("page") == ed::g_mmTexturePage)
			{
				if(!ed::mmIsSecond(_in.a.integer("t")) || i >= ed::MmTextureEnd)
				{
					_in.a.error("page: 8 is a sound B's (NOISE, its kind, BREATHE, RATE, VARY, WEAR: i 0-5)");
					return {};
				}
				part(_k, tr).tracks[tr.t].multiEnv[i] = v;
				return _k;
			}
			const auto page = lockPage(_in, tr);
			if(!page)
				return {};
			if(tr.midi)
				_k.tracks[tr.t].midi[i] = v;
			else
				part(_k, tr).tracks[tr.t].pages[static_cast<size_t>(*page)][i] = v;
			return _k;
		}

		std::optional<MmKit> trigPos(MmKit _k, const In& _in)
		{
			const int t = _in.a.integer("t");
			if(_in.a.has("v") && _in.a.integer("v") == t)
			{
				_in.a.error("A track does not forward its notes to itself");
				return {};
			}
			const int to = _in.a.integer("v");
			if(_in.a.has("v") && (!ed::mmIsSynth(to) || (ed::mmIsMore(to) && !ed::mmIsMore(t))))
			{
				_in.a.error("v: T1-T6 forward their notes to one of T1-T6, as on the machine; T7-T16 to any of the sixteen");
				return {};
			}
			const auto tr = trackOf(t);
			part(_k, tr).trigPos[tr.t] = _in.a.has("v") ? static_cast<uint8_t>(ed::mmPlaceOf(to)) : MmKit::g_noTrigPos;
			return _k;
		}

		uint8_t withBit(const uint8_t _mask, const int _t, const bool _on)
		{
			return static_cast<uint8_t>(_on ? _mask | (1u << _t) : _mask & ~(1u << _t));
		}

		std::optional<MmKit> legato(MmKit _k, const In& _in)
		{
			const auto tr = trackOf(_in.a.integer("t"));
			auto& k = part(_k, tr);
			const auto& env = _in.a.text("env");
			auto& mask = env == "amp" ? k.legatoAmp : env == "filter" ? k.legatoFilter : k.legatoLfo;
			mask = withBit(mask, tr.t, _in.a.flag("on"));
			return _k;
		}

		std::optional<MmKit> portamento(MmKit _k, const In& _in)
		{
			// set = ALWAYS, clear = ONLY LEGATO (mm-data-contract.md 4.2, trackMasks)
			const auto tr = trackOf(_in.a.integer("t"));
			auto& k = part(_k, tr);
			k.portamentoMask = withBit(k.portamentoMask, tr.t, _in.a.text("v") == "always");
			return _k;
		}


		// ---- a track's sound: the machine and the values it starts with (the page's own defaults, DESIGN-UNIFY.md 4.6:
		// the intent cases pin the page's writes to these) ----
		// A SYN slot's value when a machine is assigned, by the slot's name (page units: an enumeration's index).
		// B-175, B-176: the firmware's own start values per machine (mmNewKitDefaultsFirmwareTest, ASSIGN MACHINE with init):
		// raw bytes, an enumeration's index; the unused slots 0.
		std::array<int, 8> synStart(const uint8_t _machine)
		{
			static const std::map<uint8_t, std::array<int, 8>> d{
				{0, {0, 0, 0, 0, 0, 0, 0, 0}},	// GND-GND
				{1, {0, 0, 0, 0, 0, 0, 0, 64}},	// GND-SIN
				{2, {0, 0, 0, 0, 0, 0, 0, 64}},	// GND-NOIS
				{3, {0, 0, 1, 0, 0, 0, 64, 64}},	// SID-6581
				{4, {0, 0, 0, 0, 0, 0, 0, 64}},	// SWAVE-SAW
				{5, {0, 0, 0, 0, 64, 0, 0, 64}},	// SWAVE-PULS
				{14, {63, 63, 63, 0, 64, 0, 127, 64}},	// SWAVE-ENS
				{6, {0, 0, 0, 1, 0, 0, 0, 64}},	// DPRO-WAVE
				{7, {64, 0, 0, 0, 0, 0, 0, 0}},	// DPRO-BBOX
				{32, {0, 64, 0, 0, 0, 0, 0, 64}},	// DPRO-DDRW
				{33, {63, 63, 63, 0, 0, 0, 0, 64}},	// DPRO-DENS
				{ed::g_mmRecPlay, {0, 0, 32, 64, 127, 0, 0, 64}},	// REC-PLAY
				{8, {60, 64, 80, 30, 80, 64, 98, 64}},	// FM+STAT
				{9, {60, 64, 80, 64, 102, 80, 98, 64}},	// FM+PAR
				{10, {64, 64, 64, 64, 74, 80, 30, 64}},	// FM+DYN
				{11, {64, 64, 1, 0, 0, 64, 64, 64}},	// VO-6
				{12, {0, 0, 0, 0, 0, 0, 0, 64}},	// FX-THRU
				{13, {64, 2, 127, 32, 0, 127, 0, 64}},	// FX-REVERB
				{15, {64, 64, 64, 127, 0, 0, 127, 64}},	// FX-CHORUS
				{16, {64, 64, 64, 127, 0, 0, 0, 64}},	// FX-DYNAMIX
				{17, {0, 0, 0, 0, 0, 0, 0, 64}},	// FX-RINGMOD
				{18, {64, 64, 64, 127, 45, 0, 0, 64}},	// FX-PHASER
				{19, {64, 64, 64, 127, 45, 0, 0, 64}},	// FX-FLANGER
			};
			const auto it = d.find(_machine);
			return it == d.end() ? std::array<int, 8>{} : it->second;
		}
		// An enumeration's index as the value the firmware stores (the band's lowest value); a plain value as it is.
		uint8_t enumRaw(const int _v, const size_t _n)
		{
			return static_cast<uint8_t>(_n ? ed::mmEnumValue(std::min<int>(_v, static_cast<int>(_n) - 1), static_cast<int>(_n)) : std::clamp(_v, 0, 127));
		}
		// The machine's SYN page as it starts.
		std::array<uint8_t, 8> synDefaults(const uint8_t _machine)
		{
			std::array<uint8_t, 8> v{};
			const auto* m = ed::mmMachine(_machine);
			const auto s = synStart(_machine);
			for(uint8_t i = 0; m && i < 8; ++i)
				if(m->synth[i] && *m->synth[i])
					v[i] = enumRaw(s[i], ed::mmSynthEnum(_machine, i).size());
			return v;
		}
		// The fixed pages' neutral values (AMP FLT EFX, then an LFO page), page units; an LFO's PAGE DEST TRIG WAVE MULT
		// are enumerations.
		constexpr std::array<std::array<uint8_t, 8>, 4> g_neutralPages{{
			{0, 0, 64, 64, 64, 64, 64, 0},		// AMP (B-176: the firmware starts HOLD 0, DEC and REL 64, VOL 64)
			{0, 127, 0, 0, 0, 32, 64, 64},		// FLT: DEC 32; BOFS WOFS 64, no sweep (B-148: signed; the firmware's machine change writes 64)
			{64, 64, 0, 64, 64, 28, 0, 127},	// EFX: DTIM 64, DFB 28
			{0, 4, 0, 0, 0, 64, 0, 0}}};		// LF1-3: PAGE PTCH, DEST 2OCT, TRIG FREE, WAVE TRI, MULT 1X, SPD 64 (indexes)
		std::array<uint8_t, 8> neutralPage(const uint8_t _page)
		{
			if(_page < 4)
				return g_neutralPages[_page - 1];
			const std::array<size_t, 5> n{ed::mmLfoPages().size(), 8, ed::mmLfoTrigs().size(), ed::mmLfoWaves().size(), ed::mmLfoMults().size()};
			auto v = g_neutralPages[3];
			for(size_t i = 0; i < n.size(); ++i)
				v[i] = enumRaw(v[i], n[i]);
			return v;
		}
		// Track _t gets machine _id with its SYN defaults; without _keepFx its other pages go neutral too. A processing
		// machine on a track that had none listens (INP A+B on track 1, the neighbour on the others) and lets the sound
		// through (B-166: AMP DEC and REL at 64, as the hardware starts an FX machine).
		void assignMachine(MmKit& _k, const size_t _t, const uint8_t _id, const bool _keepFx, const bool _first)
		{
			const auto* was = ed::mmMachine(_k.machines[_t]);
			const auto* m = ed::mmMachine(_id);
			_k.machines[_t] = _id;
			_k.tracks[_t].pages[0] = synDefaults(_id);
			if(!_keepFx)
				for(uint8_t pg = 1; pg < 7; ++pg)
					_k.tracks[_t].pages[pg] = neutralPage(pg);
			if(m && m->fx && !(was && was->fx))
			{
				ed::mmSetKitInput(_k, _t, static_cast<uint8_t>(_first ? 3 : 0));
				_k.tracks[_t].pages[1][2] = 64;
				_k.tracks[_t].pages[1][3] = 64;
			}
		}

		std::optional<MmKit> machine(MmKit _k, const In& _in)
		{
			const auto tr = trackOf(_in.a.integer("t"));
			auto& k = part(_k, tr);
			const size_t t = tr.t;
			const auto id = _in.a.integer("model");
			const auto* m = ed::mmMachine(static_cast<uint8_t>(id));
			if(!m)
			{
				_in.a.error("model: " + std::to_string(id) + " is not an OS 1.32B machine");
				return {};
			}
			if(m->fx && ed::mmIsSecond(_in.a.integer("t")))
			{
				_in.a.error(m->name + std::string(" is an effect of the tracks around it: a sound B plays notes"));
				return {};
			}
			if(m->own && !tr.layer)
			{
				_in.a.error(m->name + std::string(" is not in a Monomachine: T7 to T16 and the sounds B play it"));
				return {};
			}
			assignMachine(k, t, static_cast<uint8_t>(id), !_in.a.has("keepFx") || _in.a.flag("keepFx"), !tr.layer && !t);
			_in.note = trackName(_in.a.integer("t")) + " is " + m->name;
			return _k;
		}

		// A synth track of one kit as another has it: its machine and pages, level, outputs and input, its assign rows and its
		// bits of the kit's masks, and the track it forwards its notes to.
		void copyTrack(MmKit& _to, const MmKit& _from, const size_t _t)
		{
			_to.machines[_t] = _from.machines[_t];
			_to.tracks[_t].pages = _from.tracks[_t].pages;
			_to.levels[_t] = _from.levels[_t];
			_to.routing[_t] = _from.routing[_t];
			const auto bus = [](const MmKit& _of) { return static_cast<unsigned>((_of.x1cd[1] << 8) | _of.x1cd[2]); };
			const auto mine = static_cast<unsigned>(3u << (2 * _t));
			const auto word = (bus(_to) & ~mine) | (bus(_from) & mine);
			_to.x1cd[1] = static_cast<uint8_t>(word >> 8);
			_to.x1cd[2] = static_cast<uint8_t>(word & 0xff);
			_to.assignPage[_t] = _from.assignPage[_t];
			_to.assignDest[_t] = _from.assignDest[_t];
			_to.assignAdd[_t] = _from.assignAdd[_t];
			_to.trigPos[_t] = _from.trigPos[_t];
			const auto bit = [_t](uint8_t& _mine, const uint8_t _stored) { _mine = static_cast<uint8_t>((_mine & ~(1u << _t)) | (_stored & (1u << _t))); };
			bit(_to.mirrorMask, _from.mirrorMask);
			bit(_to.lpfMask, _from.lpfMask);
			bit(_to.hpfMask, _from.hpfMask);
			bit(_to.portamentoMask, _from.portamentoMask);
			bit(_to.legatoAmp, _from.legatoAmp);
			bit(_to.legatoFilter, _from.legatoFilter);
			bit(_to.legatoLfo, _from.legatoLfo);
		}
		// A sound B with BLEND and what goes with it.
		void copySecond(MmKit& _to, const MmKit& _from, const size_t _t)
		{
			copyTrack(_to, _from, _t);
			_to.tracks[_t] = _from.tracks[_t];
		}

		// A track's sound B as a kit has it that never used one.
		void clearSecond(MmKit& _k, const int _t)
		{
			if(_k.more.size() < ed::g_mmKitLayers || !ed::mmIsSynth(_t))
				return;
			const auto tr = trackOf(ed::mmSecondOf(_t));
			copySecond(_k.more[tr.layer - 1u], ed::mmBlankLayer(_k, tr.layer - 1u), tr.t);
		}
		std::optional<Clipboard::Second> secondOf(const MmKit& _k, const int _t)
		{
			if(_k.more.size() < ed::g_mmKitLayers || !ed::mmIsSynth(_t))
				return {};
			const auto tr = trackOf(ed::mmSecondOf(_t));
			const auto& k = _k.more[tr.layer - 1u];
			const auto& v = k.tracks[tr.t];
			if(!v.midi[ed::MmSecondOn] && !v.midi[ed::MmSecondDrive] && !v.midi[ed::MmSecondWide] && !v.midi[ed::MmSecondSpace] && !v.midi[ed::MmSecondVoices]
				&& v.multiEnv == ed::g_mmTextureStart)
				return {};
			return Clipboard::Second{k.machines[tr.t], k.levels[tr.t], v.pages, v.midi, v.multiEnv};
		}
		// The sound that goes onto a track brings its sound B, or none.
		void putSecond(MmKit& _k, const int _t, const std::optional<Clipboard::Second>& _second)
		{
			clearSecond(_k, _t);
			if(!_second || _k.more.size() < ed::g_mmKitLayers || !ed::mmIsSynth(_t))
				return;
			const auto tr = trackOf(ed::mmSecondOf(_t));
			auto& k = _k.more[tr.layer - 1u];
			k.machines[tr.t] = _second->machine;
			k.levels[tr.t] = _second->level;
			k.tracks[tr.t].pages = _second->pages;
			k.tracks[tr.t].midi = _second->values;
			k.tracks[tr.t].multiEnv = _second->texture;
		}

		// How a finished sound's filter follows the keys (KEY LP and HP) belongs to the sound: without it one with a narrow
		// WIDTH is nearly silent on the higher keys. Our own engine only: the machine's kits keep their bits. _whole: the
		// portamento and legato bits as well, which a sound with voices and a sound B is made with.
		void putKeys(MmKit& _k, const int _t, const MmKit& _from, const size_t _track, const bool _whole)
		{
			if(_k.more.size() != ed::g_mmKitLayers)
				return;
			const auto tr = trackOf(_t);
			auto& k = part(_k, tr);
			const auto bit = [&](uint8_t& _mine, const uint8_t _theirs) { _mine = static_cast<uint8_t>((_mine & ~(1u << tr.t)) | (((_theirs >> _track) & 1u) << tr.t)); };
			bit(k.lpfMask, _from.lpfMask);
			bit(k.hpfMask, _from.hpfMask);
			if(!_whole)
				return;
			bit(k.portamentoMask, _from.portamentoMask);
			bit(k.legatoAmp, _from.legatoAmp);
			bit(k.legatoFilter, _from.legatoFilter);
			bit(k.legatoLfo, _from.legatoLfo);
		}

		// CLEAR MACHINE: GND-SIN with every page at its start.
		std::optional<MmKit> clearSound(MmKit _k, const In& _in)
		{
			const auto tr = trackOf(_in.a.integer("t"));
			auto& k = part(_k, tr);
			const size_t t = tr.t;
			assignMachine(k, t, 1, false, false);
			clearSecond(_k, _in.a.integer("t"));
			_in.note = trackName(_in.a.integer("t")) + " is GND-SIN again";
			return _k;
		}

		std::optional<MmKit> copySound(MmKit _k, const In& _in)
		{
			const auto tr = trackOf(_in.a.integer("t"));
			auto& k = part(_k, tr);
			const size_t t = tr.t;
			Clipboard::Sound c;
			c.machine = k.machines[t];
			c.pages = k.tracks[t].pages;
			c.second = secondOf(_k, _in.a.integer("t"));
			_in.clip.sound = c;
			const auto* m = ed::mmMachine(c.machine);
			_in.note = "Copied " + trackName(_in.a.integer("t")) + ": " + (m ? m->name : "its machine") + " and its seven pages";
			return _k;
		}

		std::optional<MmKit> pasteSound(MmKit _k, const In& _in)
		{
			if(!_in.clip.sound)
			{
				_in.a.error("Copy a machine first");
				return {};
			}
			if(const auto* m = ed::mmMachine(_in.clip.sound->machine); m && m->fx && ed::mmIsSecond(_in.a.integer("t")))
			{
				_in.a.error(m->name + std::string(" is an effect of the tracks around it: a sound B plays notes"));
				return {};
			}
			const auto tr = trackOf(_in.a.integer("t"));
			auto& k = part(_k, tr);
			const size_t t = tr.t;
			k.machines[t] = _in.clip.sound->machine;
			k.tracks[t].pages = _in.clip.sound->pages;
			putSecond(_k, _in.a.integer("t"), _in.clip.sound->second);
			const auto* m = ed::mmMachine(k.machines[t]);
			_in.note = "Pasted " + std::string(m ? m->name : "the machine") + " onto " + trackName(_in.a.integer("t"));
			return _k;
		}

		// soundPut {k, t, n}: a finished sound (deskSounds.h) onto a track, T7-T16 too: its machine and seven pages. The
		// track keeps its own LEVEL, outputs and assign rows, and but for putKeys its mask bits; the sound's VOL is the list's.
		std::optional<MmKit> soundPut(MmKit _k, const In& _in)
		{
			const auto [sound, from] = deskCore::Sounds<MmKit>::at(_in.a.integer("n"));
			if(!sound)
			{
				_in.a.error("There is no such sound");
				return {};
			}
			const auto tr = trackOf(_in.a.integer("t"));
			auto& k = part(_k, tr);
			k.machines[tr.t] = from->machines[sound->track];
			k.tracks[tr.t].pages = from->tracks[sound->track].pages;
			k.tracks[tr.t].pages[1][5] = sound->volume;
			const auto second = secondOf(*from, static_cast<int>(sound->track));
			putKeys(_k, _in.a.integer("t"), *from, sound->track, second.has_value());
			putSecond(_k, _in.a.integer("t"), second);
			_in.note = "Put " + sound->name + " (" + sound->from + ") onto " + trackName(_in.a.integer("t"));
			return _k;
		}

		// Both sounds of track _from of a kit onto track _t; the track keeps its LEVEL, outputs and assign rows.
		void putSound(MmKit& _to, const int _t, const MmKit& _from, const size_t _track)
		{
			const auto tr = trackOf(_t);
			auto& k = part(_to, tr);
			k.machines[tr.t] = _from.machines[_track];
			k.tracks[tr.t].pages = _from.tracks[_track].pages;
			putKeys(_to, _t, _from, _track, true);
			putSecond(_to, _t, secondOf(_from, static_cast<int>(_track)));
		}

		// soundMake {k, t, group, seed}: a new sound of a group (Sounds::maker), the same for the same seed.
		std::optional<MmKit> soundMake(MmKit _k, const In& _in)
		{
			const auto& make = deskCore::Sounds<MmKit>::maker();
			if(!make)
			{
				_in.a.error("This engine makes no sounds");
				return {};
			}
			const auto group = _in.a.text("group");
			putSound(_k, _in.a.integer("t"), make(group, static_cast<uint32_t>(_in.a.integer("seed"))), 0);
			_in.note = "A new sound (" + group + ") on " + trackName(_in.a.integer("t"));
			return _k;
		}

		// soundSet {k, t, data}: a sound the person saved. data: two hex digits a byte: the machine of A and its seven pages, the
		// machine of B and its seven, B's MIDI page (MmSecond) and the texture (MmTexture).
		constexpr size_t g_soundBytes = 2 * (1 + 56) + 8 + ed::MmTextureEnd;
		std::optional<MmKit> soundSet(MmKit _k, const In& _in)
		{
			const auto hex = _in.a.text("data");
			std::vector<uint8_t> v;
			for(size_t i = 0; i + 1 < hex.size() && v.size() < g_soundBytes; i += 2)
			{
				const auto digit = [&](const char _c) { return _c >= '0' && _c <= '9' ? _c - '0' : _c >= 'a' && _c <= 'f' ? _c - 'a' + 10 : 16; };
				const int high = digit(hex[i]), low = digit(hex[i + 1]);
				if(high > 7 || low > 15)
					break;
				v.push_back(static_cast<uint8_t>(high * 16 + low));
			}
			const auto* const a = v.empty() ? nullptr : ed::mmMachine(v[0]);
			const auto* const b = v.size() < g_soundBytes ? nullptr : ed::mmMachine(v[57]);
			if(hex.size() != g_soundBytes * 2 || !a || !b || b->fx)
			{
				_in.a.error("This is not a saved sound");
				return {};
			}
			auto at = v.begin() + 1;
			const auto take = [&](auto& _to) { std::copy_n(at, _to.size(), _to.begin()); at += static_cast<std::ptrdiff_t>(_to.size()); };
			const auto tr = trackOf(_in.a.integer("t"));
			auto& k = part(_k, tr);
			const auto wasMachine = k.machines[tr.t];
			const auto was = k.tracks[tr.t].pages;
			k.machines[tr.t] = v[0];
			for(auto& p : k.tracks[tr.t].pages)
				take(p);
			// another sound A follows the keys as the finished sound it is, or as those with a sound B do; the same one stays as it is
			if(k.machines[tr.t] != wasMachine || k.tracks[tr.t].pages != was)
			{
				const auto& all = deskCore::Sounds<MmKit>::all();
				const auto it = std::find_if(all.sounds.begin(), all.sounds.end(), [&](const auto& _s)
				{
					const auto& f = all.kits[_s.kit];
					auto pages = f.tracks[_s.track].pages;
					pages[1][5] = _s.volume;
					return f.machines[_s.track] == v[0] && pages == k.tracks[tr.t].pages;
				});
				if(it != all.sounds.end())
					putKeys(_k, _in.a.integer("t"), all.kits[it->kit], it->track, secondOf(all.kits[it->kit], static_cast<int>(it->track)).has_value());
				else
					putKeys(_k, _in.a.integer("t"), MmKit{}, 0, true);
			}
			Clipboard::Second second{};
			second.machine = *at++;
			second.level = 100;
			for(auto& p : second.pages)
				take(p);
			take(second.values);
			take(second.texture);
			putSecond(_k, _in.a.integer("t"), second);
			_in.note = "Put a saved sound onto " + trackName(_in.a.integer("t"));
			return _k;
		}

		// revertTrack {k, t}: track t (0-11) of the kit that plays goes back to how the kit's slot stores it (the Sound
		// page's Revert track), one change of the working kit. A synth track: its machine and seven pages, level, outputs
		// and input, its assign rows and its bits of the kit's masks (JOY mirror, key tracking, portamento, legato), and
		// the track it forwards its notes to. A MIDI track: its MIDI page. What the kit shares between tracks (the multi
		// envelope, MULTI TRIG) stays; the slot itself is not touched.
		std::optional<MmKit> revertTrack(MmKit _k, const In& _in)
		{
			const int t = _in.a.integer("t");
			const auto it = _in.docs.kits.find(_k.position);
			if(it == _in.docs.kits.end())
			{
				_in.a.error("kit " + std::to_string(_k.position + 1) + " is not read from its slot yet");
				return {};
			}
			const auto tr = trackOf(t);
			const auto& s = part(it->second, tr);
			auto& m = part(_k, tr);
			const size_t k = tr.t;
			if(tr.midi)
				m.tracks[k].midi = s.tracks[k].midi;
			else
			{
				if(ed::mmIsSecond(t))
					copySecond(m, s, k);
				else
					copyTrack(m, s, k);
				if(ed::mmIsSynth(t) && _k.more.size() == ed::g_mmKitLayers && it->second.more.size() == ed::g_mmKitLayers)
				{
					const auto b = trackOf(ed::mmSecondOf(t));
					copySecond(_k.more[b.layer - 1u], it->second.more[b.layer - 1u], b.t);
				}
			}
			_in.note = trackName(t) + " is back as kit " + std::to_string(_k.position + 1) + " stores it";
			return _k;
		}

		// Many kit values at once (MUTATE, a screen's handle, Control All): [[t, page, i, v]...], as param's.
		std::optional<MmKit> params(MmKit _k, const In& _in)
		{
			const auto& values = _in.a.value("values")->asArray();
			if(values.size() > ed::g_mmAllTracks * (15 * 8 + ed::MmTextureEnd) + 6 * 8)
			{
				_in.a.error("values: at most 2064 (every value of the kit once)");
				return {};
			}
			for(size_t j = 0; j < values.size(); ++j)
			{
				const auto& e = values[j];
				const auto& a = e.isArray() && e.asArray().size() == 4 ? e.asArray() : Value::Array{};
				const auto num = [&](const size_t _i, const int _min, const int _max) -> std::optional<int>
				{
					if(a.empty() || !a[_i].isNumber() || a[_i].asNumber() != std::floor(a[_i].asNumber()) || a[_i].asNumber() < _min || a[_i].asNumber() > _max)
						return {};
					return static_cast<int>(a[_i].asNumber());
				};
				const auto t = num(0, 0, _k.more.empty() ? 11 : ed::g_mmSecondEnd - 1), pg = num(1, 0, ed::g_mmTexturePage), i = num(2, 0, 7), v = num(3, 0, 127);
				const bool fits = t && pg && (ed::mmIsSynth(*t) ? *pg < 7 : *t < 12 ? *pg == 7 : ed::mmIsSecond(*t) && (*pg < ed::g_mmTexturePage || (i && *i < ed::MmTextureEnd)));
				if(!fits || !i || !v)
				{
					_in.a.error("values[" + std::to_string(j) + "]: expected [t, page (a synth track 0-6, a MIDI track 7, a sound B 0-8), i 0-7 (page 8: 0-5), v 0-127]");
					return {};
				}
				const auto tr = trackOf(*t);
				if(tr.midi)
					_k.tracks[tr.t].midi[static_cast<size_t>(*i)] = static_cast<uint8_t>(*v);
				else if(*pg == ed::g_mmTexturePage)
					part(_k, tr).tracks[tr.t].multiEnv[static_cast<size_t>(*i)] = static_cast<uint8_t>(*v);
				else if(*pg == 7)
					part(_k, tr).tracks[tr.t].midi[static_cast<size_t>(*i)] = static_cast<uint8_t>(*v);
				else
					part(_k, tr).tracks[tr.t].pages[static_cast<size_t>(*pg)][static_cast<size_t>(*i)] = static_cast<uint8_t>(*v);
			}
			return _k;
		}

		// ASSIGN (the joystick, velocity and key): a source's row (src 0 JOY R, 1 JOY L, 2 JOY U, 3 JOY D, 4 VEL, 5 KEY;
		// row 0-1) gets its page, dest and add; and the track's MIRROR, HPF and LPF switches.
		std::optional<MmKit> assign(MmKit _k, const In& _in)
		{
			const auto tr = trackOf(_in.a.integer("t"));
			auto& k = part(_k, tr);
			const size_t t = tr.t;
			const bool row = _in.a.has("page") || _in.a.has("dest") || _in.a.has("add");
			const bool flags = _in.a.has("mirror") || _in.a.has("hpf") || _in.a.has("lpf");
			if(!row && !flags)
			{
				_in.a.error("assign: nothing to set (page, dest, add with src and row; or mirror, hpf, lpf)");
				return {};
			}
			if(row)
			{
				if(!_in.a.has("src") || !_in.a.has("row"))
				{
					_in.a.error("assign: page, dest and add belong to a source's row (src, row)");
					return {};
				}
				const auto at = static_cast<size_t>(_in.a.integer("src") * 2 + _in.a.integer("row"));
				if(_in.a.has("page")) k.assignPage[t][at] = static_cast<uint8_t>(_in.a.integer("page"));
				if(_in.a.has("dest")) k.assignDest[t][at] = static_cast<uint8_t>(_in.a.integer("dest"));
				if(_in.a.has("add")) k.assignAdd[t][at] = static_cast<int8_t>(_in.a.integer("add"));
			}
			const auto bit = [&](uint8_t& _mask, const char* _key)
			{
				if(_in.a.has(_key))
					_mask = static_cast<uint8_t>(_in.a.flag(_key) ? _mask | (1u << t) : _mask & ~(1u << t));
			};
			bit(k.mirrorMask, "mirror");
			bit(k.hpfMask, "hpf");
			bit(k.lpfMask, "lpf");
			return _k;
		}

		// MULTI ENV: one set on the screen, each track's copy in the kit (ATK DEC SUS REL PORT, then the sixth).
		std::optional<MmKit> multiEnv(MmKit _k, const In& _in)
		{
			const auto i = static_cast<size_t>(_in.a.integer("i"));
			const auto v = static_cast<uint8_t>(_in.a.integer("v"));
			for(auto& tr : _k.tracks)
				tr.multiEnv[i] = v;
			// the further tracks; the places after T16 are second sounds, which keep their texture there
			for(size_t t = 0; t < ed::g_mmMoreTracks && t / 6 < _k.more.size(); ++t)
				_k.more[t / 6].tracks[t % 6].multiEnv[i] = v;
			return _k;
		}

		// MULTI TRIG: its mode, split key, split track and timing.
		std::optional<MmKit> multiTrig(MmKit _k, const In& _in)
		{
			if(_in.a.has("mode")) _k.multiTrigMode = static_cast<uint8_t>(_in.a.integer("mode"));
			if(_in.a.has("splitKey")) _k.splitKey = static_cast<uint8_t>(_in.a.integer("splitKey"));
			if(_in.a.has("splitTrack")) _k.splitTrack = static_cast<uint8_t>(_in.a.integer("splitTrack"));
			if(_in.a.has("timing")) _k.multiTrigTiming = static_cast<uint8_t>(_in.a.integer("timing"));
			return _k;
		}

		// A kit name: 7-bit printable, upper case, at most 11 characters.
		std::optional<std::array<uint8_t, MmKit::g_nameSize>> kitNameBytes(const std::string& _name, std::string& _error)
		{
			if(_name.size() > MmKit::g_nameSize)
			{
				_error = "A kit name has at most 11 characters";
				return {};
			}
			std::array<uint8_t, MmKit::g_nameSize> n{};
			for(size_t i = 0; i < _name.size(); ++i)
			{
				const auto c = static_cast<unsigned char>(_name[i]);
				if(c < 0x20 || c > 0x7e)
				{
					_error = "name: 7-bit printable characters only";
					return {};
				}
				n[i] = static_cast<uint8_t>(std::toupper(c));
			}
			return n;
		}

		// The kit that plays, renamed live (SysEx 0x55); SAVE stores the name.
		std::optional<MmKit> kitName(MmKit _k, const In& _in)
		{
			std::string error;
			const auto n = kitNameBytes(_in.a.text("name"), error);
			if(!n)
			{
				_in.a.error(error);
				return {};
			}
			_k.name = *n;
			return _k;
		}

		// The edits a track's sound B (24-39) takes; its outputs, input and notes are the track's.
		bool takesSecond(const std::string& _op)
		{
			static const std::set<std::string> ops{"level", "param", "legato", "portamento", "machine", "clearSound", "copySound", "pasteSound", "soundPut",
				"revertTrack", "assign"};
			return ops.count(_op) != 0;
		}

		const Edits<MmKit>& kitEdits()
		{
			static const Edits<MmKit> edits{{"level", level}, {"route", route}, {"input", input}, {"param", param},
				{"trigPos", trigPos}, {"legato", legato}, {"portamento", portamento}, {"machine", machine}, {"clearSound", clearSound},
				{"copySound", copySound}, {"pasteSound", pasteSound}, {"soundPut", soundPut}, {"soundMake", soundMake}, {"soundSet", soundSet}, {"revertTrack", revertTrack}, {"params", params}, {"assign", assign}, {"multiEnv", multiEnv},
				{"multiTrig", multiTrig}, {"kitName", kitName}};
			return edits;
		}

		// ---- a track's parts: COPY / PASTE / CLEAR what (the machine's SUPER COPY and SUPER CLEAR; deskCore/deskEdits.h
		// trackParts). The whole track: its 64 steps and the pattern's settings of it (arp, transpose), and the kit that
		// plays for its machine and sound. Parts go between tracks of one kind: synth onto synth, MIDI onto MIDI ----

		using deskCore::trackParts::Mask;
		using TrackHome = deskCore::trackParts::Home;
		enum TrackPart : size_t { PartNotes, PartMelody, PartSlide, PartSwing, PartLocks, PartArp, PartTranspose, PartSound };
		bool has(const Mask _m, const TrackPart _p) { return (_m & deskCore::trackParts::bit(_p)) != 0; }
		constexpr uint64_t g_defaultSwing = 0xaaaaaaaaaaaaaaaaull;	// every second 16th, as a new pattern

		std::string trackRefuse(const Mask _m, const int _from, const int _t)
		{
			if(trackOf(_from).midi != trackOf(_t).midi)
				return trackName(_t) + ": a " + (trackOf(_from).midi ? "MIDI" : "synth") + " track's parts paste onto " + (trackOf(_from).midi ? "MIDI" : "synth")
					+ " tracks only";
			if(has(_m, PartSound) && trackOf(_t).midi)
				return trackName(_t) + " is a MIDI track: it has no machine (sound is a synth track's)";
			return {};
		}

		void trackTake(const MmPattern* _p, const MmKit* _k, const int _t, Mask, Clipboard::Track& _v)
		{
			const auto tr = trackOf(_t);
			_v.midi = tr.midi;
			if(_p)
			{
				auto p = part(*_p, tr);
				_v.steps.clear();
				for(size_t s = 0; s < MmPattern::g_steps; ++s)
					_v.steps.push_back(stepAt(p, tr, s));
				_v.slide = slideOf(p, tr);
				_v.swing = swingOf(p, tr);
				for(const auto& lp : trackLocks(p, tr))
				{
					const auto r = ed::mmLockRow(p, lp);
					for(size_t s = 0; r >= 0 && s < MmPattern::g_steps; ++s)
						if(const auto v = p.lockRows[static_cast<size_t>(r)][s]; v != MmPattern::g_noLock)
							_v.locks[{lp.page, lp.param}][static_cast<uint8_t>(s)] = v;
				}
				const auto& a = tr.midi ? p.midiArp : p.arp;
				_v.arpPlayOjmp = a.playOjmp[tr.t];
				_v.arpMode = a.mode[tr.t];
				_v.arpRange = a.range[tr.t];
				_v.arpSpeed = a.speed[tr.t];
				_v.arpTrigs = a.trigs[tr.t];
				_v.arpLength = a.length[tr.t];
				_v.arpSteps = a.steps[tr.t];
				const auto& x = tr.midi ? p.midiTranspose : p.transpose;
				_v.transpose = x.track[tr.t];
				_v.scale = x.scale[tr.t];
				_v.key = x.key[tr.t];
			}
			if(_k && !tr.midi)
			{
				_v.sound.machine = part(*_k, tr).machines[tr.t];
				_v.sound.pages = part(*_k, tr).tracks[tr.t].pages;
				_v.sound.second = secondOf(*_k, _t);
			}
		}

		void trackPut(MmPattern* _p, MmKit* _k, const Clipboard::Track& _v, int, const int _t, const Mask _m, std::vector<std::string>& _skipped)
		{
			const auto tr = trackOf(_t);
			if(_p)
			{
				auto& p = part(*_p, tr);
				std::string error;
				size_t lost = 0;
				if(has(_m, PartNotes))
				{
					for(size_t s = 0; s < MmPattern::g_steps && s < _v.steps.size(); ++s)
						if(!setStep(p, tr, s, _v.steps[s], error))
							++lost;
				}
				else if(has(_m, PartMelody))
				{
					// the copied pitches onto the trigs that are there; a trig whose step the copy has no pitch on keeps its own
					for(size_t s = 0; s < MmPattern::g_steps && s < _v.steps.size(); ++s)
					{
						auto here = stepAt(p, tr, s);
						const auto& from = _v.steps[s];
						if(here.kind != StepValue::Kind::On || from.kind != StepValue::Kind::On || from.notes.empty() || here.notes == from.notes)
							continue;
						here.notes = from.notes;
						here.trig = true;
						if(!setStep(p, tr, s, here, error))
							++lost;
					}
				}
				if(lost)
					_skipped.push_back(trackName(_t) + ": " + std::to_string(lost) + " step(s) left out. " + error);
				if(has(_m, PartSlide))
					slideOf(p, tr) = _v.slide;
				if(has(_m, PartSwing))
					swingOf(p, tr) = _v.swing;
				if(has(_m, PartLocks))
				{
					for(const auto& lp : trackLocks(p, tr))
						removeRow(p, static_cast<size_t>(ed::mmLockRow(p, lp)));
					const auto* machine = _k && !tr.midi ? ed::mmMachine(part(*_k, tr).machines[tr.t]) : nullptr;
					size_t noTrig = 0, noParam = 0, full = 0;
					for(const auto& [param, steps] : _v.locks)
					{
						// a synthesis page parameter this track's machine does not have is left out
						if(param.first == 0 && machine && !(machine->synth[param.second] && *machine->synth[param.second]))
						{
							noParam += steps.size();
							continue;
						}
						for(const auto& [s, v] : steps)
						{
							if(!ed::mmStepSet(holds(p, tr), s))
								++noTrig;
							else if(!setLock(p, lockParam(tr, param.first, param.second), s, v))
								++full;
						}
					}
					if(noTrig)
						_skipped.push_back(trackName(_t) + ": " + std::to_string(noTrig) + " lock(s) left out, on steps without a trig");
					if(noParam)
						_skipped.push_back(trackName(_t) + ": " + std::to_string(noParam) + " lock(s) left out: its machine has no such parameter");
					if(full)
						_skipped.push_back(trackName(_t) + ": " + std::to_string(full) + " lock(s) left out: all 62 locked parameters are in use");
				}
				if(has(_m, PartArp))
				{
					auto& a = tr.midi ? p.midiArp : p.arp;
					a.playOjmp[tr.t] = _v.arpPlayOjmp;
					a.mode[tr.t] = _v.arpMode;
					a.range[tr.t] = _v.arpRange;
					a.speed[tr.t] = _v.arpSpeed;
					if(!tr.midi)
						a.trigs[tr.t] = _v.arpTrigs;
					a.length[tr.t] = _v.arpLength;
					a.steps[tr.t] = _v.arpSteps;
				}
				if(has(_m, PartTranspose))
				{
					auto& x = tr.midi ? p.midiTranspose : p.transpose;
					x.track[tr.t] = _v.transpose;
					x.scale[tr.t] = _v.scale;
					x.key[tr.t] = _v.key;
				}
			}
			if(_k && has(_m, PartSound) && !tr.midi)
			{
				part(*_k, tr).machines[tr.t] = _v.sound.machine;
				part(*_k, tr).tracks[tr.t].pages = _v.sound.pages;
				putSecond(*_k, _t, _v.sound.second);
			}
		}

		void trackClear(MmPattern* _p, MmKit* _k, const int _t, const Mask _m)
		{
			const auto tr = trackOf(_t);
			if(_p)
			{
				auto& p = part(*_p, tr);
				std::string error;
				if(has(_m, PartNotes))
				{
					for(size_t s = 0; s < MmPattern::g_steps; ++s)
						setStep(p, tr, s, StepValue{}, error);
				}
				else if(has(_m, PartMelody))
				{
					for(size_t s = 0; s < MmPattern::g_steps; ++s)
					{
						auto here = stepAt(p, tr, s);
						if(here.kind != StepValue::Kind::On || here.notes.empty())
							continue;
						here.notes.clear();
						setStep(p, tr, s, here, error);
					}
				}
				if(has(_m, PartSlide))
					slideOf(p, tr) = 0;
				if(has(_m, PartSwing))
					swingOf(p, tr) = g_defaultSwing;
				if(has(_m, PartLocks))
					for(const auto& lp : trackLocks(p, tr))
						removeRow(p, static_cast<size_t>(ed::mmLockRow(p, lp)));
				if(has(_m, PartArp))
				{
					auto& a = tr.midi ? p.midiArp : p.arp;
					a.playOjmp[tr.t] = static_cast<uint8_t>(a.playOjmp[tr.t] & 0xf8);	// PLAY OFF
				}
				if(has(_m, PartTranspose))
				{
					auto& x = tr.midi ? p.midiTranspose : p.transpose;
					x.track[tr.t] = 0;
					x.scale[tr.t] = 0;
					x.key[tr.t] = 0;
				}
			}
			if(_k && has(_m, PartSound) && !tr.midi)
			{
				assignMachine(part(*_k, tr), tr.t, 1, false, false);	// CLEAR MACHINE: GND-SIN
				clearSecond(*_k, _t);
			}
		}

		using TrackSpec = deskCore::trackParts::Spec<MmPattern, MmKit, Clipboard::Track>;
		const TrackSpec& trackSpec()
		{
			static const TrackSpec spec{trackParts(), ed::g_mmTrackEnd, trackName, trackRefuse, trackTake, trackPut, trackClear};
			return spec;
		}

		// trackCopy, trackPaste, trackClear: the pattern (p) and the kit that plays (k) the parts need (the kit that plays is
		// read for a lock's parameter even when no kit part is named), the run (deskCore), then one change a document it
		// changed (one undo step).
		// Does the command name one of T7-T16 while the document has none (the ROM engine, a real Monomachine)?
		template<typename Doc>
		bool hasTracks(const Doc& _doc, const Value& _command, std::vector<std::string>& _errors)
		{
			const auto more = [](const Value* const _v) { return _v && _v->isNumber() && _v->asNumber() >= ed::g_mmMoreFirst; };
			const auto any = [&](const char* const _key, const auto& _of)
			{
				const auto* const v = _command.find(_key);
				return v && v->isArray() && std::any_of(v->asArray().begin(), v->asArray().end(), [&](const Value& _x) { return more(_of(_x)); });
			};
			const auto first = [](const Value& _x) { return _x.isArray() && !_x.asArray().empty() ? &_x.asArray()[0] : nullptr; };
			if(!_doc.more.empty() || !(more(_command.find("t")) || more(_command.find("dt"))
				|| any("rows", [](const Value& _x) { return _x.isObject() ? _x.find("t") : nullptr; }) || any("values", first) || any("to", [](const Value& _x) { return &_x; })))
				return true;
			_errors.emplace_back("T7-T16 and sounds B are there on our own engine only: this one has the Monomachine's six tracks");
			return false;
		}

		EditResult applyTrack(const Documents& _docs, const Value& _command, Clipboard& _clipboard, const EditContext& _context)
		{
			namespace tp = deskCore::trackParts;
			EditResult r;
			const auto op = deskCore::opOf(_command);
			const auto mask = tp::parse(_command.find("what"), trackParts(), r.errors);
			if(!mask)
				return r;
			const Args args(_command, r.errors);
			std::optional<MmPattern> pattern;
			std::optional<MmKit> kit;
			if(tp::touches(*mask, trackParts(), TrackHome::Pattern))
			{
				if(!args.has("p"))
					r.errors.emplace_back("p: the pattern the parts are in");
				else if(const auto it = _docs.patterns.find(static_cast<uint8_t>(args.integer("p"))); it != _docs.patterns.end())
					pattern = it->second;
				else
					r.errors.push_back("pattern " + std::to_string(args.integer("p") + 1) + " is not read yet");
			}
			const bool kitParts = tp::touches(*mask, trackParts(), TrackHome::Kit);
			if(args.has("k") && args.integer("k") == _context.currentKit)
				if(const auto* w = _docs.workingKitOf(_context.currentKit))
					kit = *w;
			if(kitParts && !kit)
			{
				if(!args.has("k"))
					r.errors.emplace_back("k: the kit that plays");
				else if(args.integer("k") != _context.currentKit)
					r.errors.push_back("kit " + std::to_string(args.integer("k") + 1) + " is not the kit that plays: " + op + " edits the kit that plays");
				else
					r.errors.emplace_back("the kit that plays is not read yet");
			}
			if((pattern && !hasTracks(*pattern, _command, r.errors)) || (kit && !hasTracks(*kit, _command, r.errors)))
				return r;
			if(!r.errors.empty())
				return r;
			const auto before = pattern;
			const auto kitBefore = kit;
			if(!tp::run(tp::actions().at(op), _command, *mask, pattern ? &*pattern : nullptr, kit ? &*kit : nullptr, _clipboard.track, trackSpec(),
				r.errors, r.note))
			{
				r.note.clear();
				return r;
			}
			std::vector<Change> changes;
			if(pattern && !(*pattern == *before))
				changes.push_back({Document(*before), Document(*pattern)});
			if(kit && !(*kit == *kitBefore))
				changes.push_back({Document(WorkingKit{*kitBefore}), Document(WorkingKit{*kit})});
			for(const auto& c : changes)
				if(auto problems = problemsOf(c.after); !problems.empty())
				{
					r.errors = std::move(problems);
					r.note.clear();
					return r;
				}
			r.changes = std::move(changes);
			return r;
		}

		// ---- the active global ----
		std::optional<MmGlobal> routing(MmGlobal _g, const In& _in)
		{
			static const std::array<const char*, 3> modes{"3xSTEREO+AB=MIX", "3xSTEREO", "6xMONO"};
			for(size_t i = 0; i < modes.size(); ++i)
				if(_in.a.text("v") == modes[i])
					_g.routingMode = static_cast<uint8_t>(i);
			return _g;
		}

		std::optional<MmGlobal> midiTrack(MmGlobal _g, const In& _in)
		{
			const auto t = static_cast<size_t>(_in.a.integer("t"));
			if(_in.a.has("ch"))
				_g.midiSeqChannels[t] = static_cast<uint8_t>(_in.a.integer("ch"));
			if(const auto* cc = _in.a.value("cc"); cc && cc->isArray())
			{
				const auto& l = cc->asArray();
				if(l.size() != 4 || !std::all_of(l.begin(), l.end(), [](const Value& _x)
					{ return _x.isNumber() && _x.asNumber() == std::floor(_x.asNumber()) && _x.asNumber() >= 0 && _x.asNumber() <= 128; }))
				{
					_in.a.error("cc: four CC numbers 0-127, or 128 for AFT");
					return {};
				}
				for(size_t i = 0; i < 4; ++i)
					_g.midiSeqCcs[t][i] = static_cast<uint8_t>(l[i].asNumber());
			}
			return _g;
		}


		// GLOBAL › MIDI: the MIDI CHANNELS (a channel 0-15, null OFF: 0x7f, as the machine stores it) and CONTROL IN
		std::optional<MmGlobal> globalMidi(MmGlobal _g, const In& _in)
		{
			const auto channel = [&](const char* _key, uint8_t& _to)
			{
				if(const auto* v = _in.a.value(_key))
					_to = v->isNull() ? uint8_t{0x7f} : static_cast<uint8_t>(v->asNumber());
			};
			channel("base", _g.baseChannel);
			channel("auto", _g.autoChannel);
			channel("multiTrig", _g.multiTrigChannel);
			channel("multiMap", _g.multiMapChannel);
			if(_in.a.has("span"))
				_g.channelSpan = static_cast<uint8_t>(_in.a.integer("span"));
			if(_in.a.has("clockIn"))
				_g.tempoSync = _in.a.flag("clockIn") ? 1 : 0;
			if(_in.a.has("transportIn"))
				_g.transportIn = _in.a.flag("transportIn") ? 1 : 0;
			if(_in.a.has("clockOut"))
				_g.clockOut = _in.a.flag("clockOut") ? 1 : 0;
			if(_in.a.has("transportOut"))
				_g.transportOut = _in.a.flag("transportOut") ? 1 : 0;
			if(_in.a.has("programChangeOut"))
				_g.programChangeOut = _in.a.flag("programChangeOut") ? 1 : 0;
			// CONTROL OUT1 (0.6, PROBES-manual-gaps.md P2): 0 INT, 1 OUT, 2 INT+OUT
			const char* outs[] = {"sequencerOut", "arpOut", "keyboardOut"};
			for(size_t i = 0; i < 3; ++i)
				if(_in.a.has(outs[i]))
					_g.controlOut1[i] = static_cast<uint8_t>(_in.a.integer(outs[i]));
			return _g;
		}

		// GLOBAL › AUDIO › MASTER TUNE (0.6): tenths of Hz, 4400 = 440.0 Hz; the panel runs 4000-4999 (gapProbesFirmwareTest p8)
		std::optional<MmGlobal> masterTune(MmGlobal _g, const In& _in)
		{
			_g.masterTune = static_cast<uint16_t>(_in.a.integer("v"));
			return _g;
		}

		// B-051, F3: GLOBAL › Clear: the global the machine ships with, measured (elektronData::mmFactoryGlobal)
		std::optional<MmGlobal> globalReset(MmGlobal _g, const In&)
		{
			return ed::mmFactoryGlobal(_g.position);
		}

		// ---- the MULTI MAP: up to 32 key ranges [upper key, pattern (255 CUR), offset (255 ---), length, transpose, timing];
		// the ranges in use end where an upper key repeats (the ones past it repeat the last upper key) ----
		size_t mapRows(const MmGlobal& _g)
		{
			const auto& hi = _g.multiMap[0];
			size_t n = 1;
			while(n < MmGlobal::g_mapRanges && hi[n] > hi[n - 1])
				++n;
			return n;
		}
		// The ranges from _n on are unused again: they repeat the last upper key and hold nothing.
		void resetMapRows(MmGlobal& _g, const size_t _n)
		{
			for(size_t r = _n; r < MmGlobal::g_mapRanges; ++r)
			{
				_g.multiMap[0][r] = _g.multiMap[0][_n - 1];
				_g.multiMap[1][r] = 255;
				_g.multiMap[2][r] = 255;
				_g.multiMap[3][r] = 16;
				_g.multiMap[4][r] = 0;
				_g.multiMap[5][r] = 0;
			}
		}
		std::optional<size_t> mapRow(const MmGlobal& _g, const In& _in)
		{
			const auto i = static_cast<size_t>(_in.a.integer("i")), n = mapRows(_g);
			if(i >= n)
			{
				_in.a.error("i: the MULTI MAP has " + std::to_string(n) + " range(s)");
				return {};
			}
			return i;
		}

		std::optional<MmGlobal> multiMap(MmGlobal _g, const In& _in)
		{
			const auto i = mapRow(_g, _in);
			if(!i)
				return {};
			const auto n = mapRows(_g);
			auto& m = _g.multiMap;
			if(_in.a.has("hi"))
			{
				const int lo = *i ? m[0][*i - 1] + 1 : 0, top = *i + 1 < n ? m[0][*i + 1] - 1 : 127, hi = _in.a.integer("hi");
				if(hi < lo || hi > top)
				{
					_in.a.error("hi: " + std::to_string(hi) + " is outside " + std::to_string(lo) + ".." + std::to_string(top) + " (the neighbouring ranges)");
					return {};
				}
				m[0][*i] = static_cast<uint8_t>(hi);
				for(size_t r = n; r < MmGlobal::g_mapRanges; ++r)
					m[0][r] = m[0][n - 1];
			}
			if(_in.a.has("pat"))
			{
				const auto v = _in.a.integer("pat");
				if(v > 127 && v != 255)
				{
					_in.a.error("pat: a pattern 0-127, or 255 for the current one");
					return {};
				}
				m[1][*i] = static_cast<uint8_t>(v);
			}
			if(_in.a.has("ofs"))
			{
				const auto v = _in.a.integer("ofs");
				if(v > 63 && v != 255)
				{
					_in.a.error("ofs: a step 0-63, or 255 for none");
					return {};
				}
				m[2][*i] = static_cast<uint8_t>(v);
			}
			if(_in.a.has("len")) m[3][*i] = static_cast<uint8_t>(_in.a.integer("len"));
			if(_in.a.has("trn")) m[4][*i] = static_cast<uint8_t>(_in.a.integer("trn") & 0xff);
			if(_in.a.has("tim")) m[5][*i] = static_cast<uint8_t>(_in.a.integer("tim"));
			return _g;
		}

		// A range splits at its middle key: the lower half is a copy of it.
		std::optional<MmGlobal> multiMapSplit(MmGlobal _g, const In& _in)
		{
			const auto i = mapRow(_g, _in);
			if(!i)
				return {};
			const auto n = mapRows(_g);
			auto& m = _g.multiMap;
			if(n >= MmGlobal::g_mapRanges)
			{
				_in.a.error("The MULTI MAP holds 32 ranges");
				return {};
			}
			const int lo = *i ? m[0][*i - 1] + 1 : 0, hi = m[0][*i];
			if(hi - lo < 1)
			{
				_in.a.error("A one-key range cannot be split");
				return {};
			}
			for(auto& col : m)
			{
				for(size_t r = n; r > *i; --r)
					col[r] = col[r - 1];
			}
			m[0][*i] = static_cast<uint8_t>((lo + hi) / 2);
			resetMapRows(_g, n + 1);
			_in.note = "Split the range up to " + std::to_string(hi);
			return _g;
		}

		// A range goes; the last one then reaches the top key.
		std::optional<MmGlobal> multiMapDelete(MmGlobal _g, const In& _in)
		{
			const auto i = mapRow(_g, _in);
			if(!i)
				return {};
			const auto n = mapRows(_g);
			auto& m = _g.multiMap;
			if(n < 2)
			{
				_in.a.error("The MULTI MAP keeps one range");
				return {};
			}
			for(auto& col : m)
				for(size_t r = *i; r + 1 < n; ++r)
					col[r] = col[r + 1];
			if(*i == n - 1)
				m[0][n - 2] = 127;
			resetMapRows(_g, n - 1);
			return _g;
		}

		const Edits<MmGlobal>& globalEdits()
		{
			static const Edits<MmGlobal> edits{{"routing", routing}, {"midiTrack", midiTrack}, {"globalMidi", globalMidi}, {"masterTune", masterTune}, {"globalReset", globalReset}, {"multiMap", multiMap},
				{"multiMapSplit", multiMapSplit}, {"multiMapDelete", multiMapDelete}};
			return edits;
		}

		// ---- a song: its rows edited as the contract's rows (deskCore::songRows, as on the Machinedrum); the codec
		// makes them the song's bytes again. The bytes after END stay where they are (residue, kept as the firmware
		// left it); a row that is no longer used becomes zeros. ----
		std::optional<MmSong> editSong(const MmSong& _s, const deskCore::songRows::Fn _fn, const std::string& _op, const In& _in)
		{
			const auto doc = ed::mmSongToJson(_s);
			const auto* rowsValue = doc.find("rows");
			deskCore::songRows::Rows rows = rowsValue ? rowsValue->asArray() : deskCore::songRows::Rows{};
			// a row carries what T7-T16 have in it: more [{mutes, trackTranspose}, ...], a layer each
			for(size_t i = 0; i < rows.size() && !_s.more.empty(); ++i)
			{
				Value more = Value::array();
				for(const auto& l : _s.more)
				{
					const auto& b = l.rows[i].bytes;
					Value tracks = Value::array();
					for(size_t t = 0; t < 6; ++t)
						tracks.push(static_cast<int8_t>(b[ed::mmSongRow::g_trackTranspose + t]));
					Value o = Value::object();
					o.set("mutes", b[ed::mmSongRow::g_mutes]);
					o.set("trackTranspose", std::move(tracks));
					more.push(std::move(o));
				}
				rows[i].set("more", std::move(more));
			}
			std::vector<std::string> errors;
			const deskCore::songRows::Edit e{_in.a.command(), errors, _in.note, _in.clip.songRow, MmSong::g_rows};
			auto edited = _fn(rows, e);
			for(auto& x : errors)
				_in.a.error(std::move(x));
			if(!edited)
				return {};
			// a row set without a word about T7-T16 keeps what they had
			if(_op == "rowSet" && !_s.more.empty())
				if(const auto i = static_cast<size_t>(_in.a.integer("i")); i < edited->size() && i < rows.size() && !(*edited)[i].find("more"))
					(*edited)[i].set("more", *rows[i].find("more"));
			if(*edited == rows)
				return _s;
			auto temp = deskCore::songRows::withMember(doc, "rows", Value(Value::Array(edited->begin(), edited->end())));
			if(const auto* fw = temp.find("firmware"))
				temp = deskCore::songRows::withMember(temp, "firmware", deskCore::songRows::withMember(*fw, "rowsAfterEnd", Value::array()));
			std::vector<std::string> problems;
			const auto read = ed::mmSongFromJson(temp, problems);
			if(!read)
			{
				for(auto& p : problems)
					_in.a.error(std::move(p));
				return {};
			}
			auto out = _s;
			const auto was = ed::mmSongUsedRows(_s), now = ed::mmSongUsedRows(*read);
			for(size_t i = 0; i < now; ++i)
				out.rows[i] = read->rows[i];
			for(size_t i = now; i < was; ++i)
				out.rows[i].bytes = {};
			for(size_t l = 0; l < out.more.size(); ++l)
				for(size_t i = 0; i < std::max(was, now); ++i)
				{
					auto& b = out.more[l].rows[i].bytes;
					b = {};
					const auto* const more = i < edited->size() ? (*edited)[i].find("more") : nullptr;
					if(!more || !more->isArray() || l >= more->asArray().size() || !more->asArray()[l].isObject())
						continue;
					const auto* const mutes = more->asArray()[l].find("mutes");
					const auto* const tracks = more->asArray()[l].find("trackTranspose");
					if(mutes && mutes->isNumber())
						b[ed::mmSongRow::g_mutes] = static_cast<uint8_t>(std::clamp(static_cast<int>(mutes->asNumber()), 0, 63));
					for(size_t t = 0; t < 6 && tracks && tracks->isArray() && t < tracks->asArray().size(); ++t)
						if(const auto& v = tracks->asArray()[t]; v.isNumber())
							b[ed::mmSongRow::g_trackTranspose + t] = static_cast<uint8_t>(static_cast<int8_t>(std::clamp(static_cast<int>(v.asNumber()), -64, 63)));
				}
			return out;
		}

		// ---- the library: the kit and pattern slots (deskCore::library's actions over these two shelves) ----
		std::string kitLabel(const int _k) { return "K" + std::string(_k < 9 ? "0" : "") + std::to_string(_k + 1); }
		std::string patternLabel(const int _p) { return ed::mmPatternName(static_cast<unsigned>(_p)); }
		std::string kitText(const MmKit& _k) { return kitNameText(_k); }
		std::optional<Document> stored(const Documents& _docs, const Kind _kind, const int _slot)
		{
			return _docs.get({_kind, static_cast<uint8_t>(_slot)});
		}
		Document asStored(const Document& _d)
		{
			if(const auto* w = std::get_if<WorkingKit>(&_d))
				return Document(w->kit);
			return _d;
		}
	}

	const std::vector<deskCore::trackParts::Part>& trackParts()
	{
		using H = deskCore::trackParts::Home;
		static const std::vector<deskCore::trackParts::Part> parts{{"notes", H::Pattern}, {"melody", H::Pattern}, {"slide", H::Pattern},
			{"swing", H::Pattern}, {"locks", H::Pattern}, {"arp", H::Pattern}, {"transpose", H::Pattern}, {"sound", H::Kit}};
		return parts;
	}

	std::array<std::array<uint8_t, 8>, 7> machineStartPages(const uint8_t _machine)
	{
		std::array<std::array<uint8_t, 8>, 7> pages{};
		pages[0] = synDefaults(_machine);
		for(uint8_t pg = 1; pg < 7; ++pg)
			pages[pg] = neutralPage(pg);
		return pages;
	}

	ed::MmKit emptyKit(const ed::MmKit& _like, const uint8_t _slot)
	{
		auto k = _like;
		k.position = _slot;
		k.name.fill(0);
		for(size_t t = 0; t < MmKit::g_tracks; ++t)
		{
			k.machines[t] = 1;	// GND-SIN
			k.tracks[t].pages[0] = synDefaults(1);
			for(uint8_t pg = 1; pg < 7; ++pg)
				k.tracks[t].pages[pg] = neutralPage(pg);
			k.levels[t] = 100;
			ed::mmSetKitOutputs(k, t, 1);	// bus AB, no input (GND-SIN takes none)
			ed::mmSetKitInput(k, t, std::nullopt);
			k.trigPos[t] = MmKit::g_noTrigPos;
		}
		for(auto& l : k.more)
			l = ed::mmBlankLayer(k, static_cast<size_t>(&l - k.more.data()));
		return k;
	}

	ed::MmPattern emptyPattern(const ed::MmPattern& _like)
	{
		auto p = _like;
		std::string error;
		for(int t = 0; t < 12; ++t)
		{
			const auto tr = trackOf(t);
			for(size_t s = 0; s < MmPattern::g_steps; ++s)
				setStep(p, tr, s, StepValue{}, error);
			slideOf(p, tr) = 0;
		}
		p.lockMasks = {};
		p.lockRowCount = 0;
		for(auto& row : p.lockRows)
			row.fill(MmPattern::g_noLock);
		for(auto& l : p.more)
			l = emptyPattern(l);
		return p;
	}

	ed::MmSong emptySong(const ed::MmSong& _like, const uint8_t _slot)
	{
		auto s = _like;
		s.position = _slot;
		s.name.fill(0);
		for(auto& r : s.rows)
			r.bytes = {};
		s.rows[0].bytes[ed::mmSongRow::g_pattern] = MmSong::g_end;
		s.rows[0].bytes[ed::mmSongRow::g_tempo] = s.rows[0].bytes[ed::mmSongRow::g_tempo + 1] = 0xff;	// keep the tempo
		for(auto& l : s.more)
			l = ed::mmBlankLayer(s);
		return s;
	}

	std::string kitNameText(const ed::MmKit& _kit)
	{
		std::string n;
		for(const auto c : _kit.name)
		{
			if(!c || c == 0xff)
				break;
			n += (c >= 0x20 && c < 0x7f) ? static_cast<char>(c) : '?';
		}
		return n;
	}

	std::string songNameText(const ed::MmSong& _song)
	{
		std::string n;
		for(const auto c : _song.name)
		{
			if(!c || c == 0xff)
				break;
			n += (c >= 0x20 && c < 0x7f) ? static_cast<char>(c) : '?';
		}
		return n;
	}

	bool songIsEmpty(const ed::MmSong& _song)
	{
		const auto n = songNameText(_song);
		const bool blank = n.find_first_not_of(' ') == std::string::npos;
		return blank && _song.rows[0].pattern() == MmSong::g_end;
	}

	bool kitIsEmpty(const ed::MmKit& _k)
	{
		if(_k.name[0] == 0xff)
			return true;
		for(const auto c : _k.name)
		{
			if(!c)
				break;
			if(c != ' ')
				return false;
		}
		// a kit saved without a name is a kit: only a cleared one (emptyKit) is empty
		auto cleared = emptyKit(_k, _k.position);
		cleared.name = _k.name;
		return cleared == _k;
	}

	bool patternHasTrigs(const ed::MmPattern& _p)
	{
		for(size_t t = 0; t < MmPattern::g_tracks; ++t)
			if(_p.pitch[t] || _p.amp[t] || _p.filter[t] || _p.lfo[t] || _p.midiTrig[t])
				return true;
		return std::any_of(_p.more.begin(), _p.more.end(), patternHasTrigs);
	}

	namespace
	{
		// _d put where _place was: T7-T16 with it on our own engine, not on another
		template<typename Doc> Document placed(Doc _d, const Document& _place)
		{
			if(std::get<Doc>(_place).more.empty())
				_d.more.clear();
			else
				ed::mmAddLayers(_d);
			ed::mmSyncLayers(_d);
			return Document(std::move(_d));
		}

		using Shelf = deskCore::library::Shelf<MmModel>;
		bool kitPlays(const EditContext& _c, const int _k) { return _c.currentKit == _k; }

		const Shelf g_kits{
			Kind::Kit, "k", "kit", kitLabel,
			// The kit that plays is copied as it sounds (the working kit), another as stored.
			[](const Documents& _docs, const EditContext& _context, const int _k) -> std::optional<Document>
			{
				if(_context.currentKit == _k)
					if(const auto* w = _docs.workingKitOf(_k))
						return Document(WorkingKit{*w});
				return stored(_docs, Kind::Kit, _k);
			},
			[](const Clipboard& _c) { return _c.kit ? std::optional<Document>(*_c.kit) : std::nullopt; },
			[](Clipboard& _c, const Document& _d) { _c.kit = std::get<MmKit>(_d); },
			"Copy a kit first",
			[](const int _k, const Document& _d) { return "Copied " + kitLabel(_k) + " " + kitText(std::get<MmKit>(_d)); },
			[](const Document& _d) { return kitText(std::get<MmKit>(_d)); },
			[](const Document& _src, const Document& _dst, const int _slot)
			{
				auto k = std::get<MmKit>(_src);
				const auto& dst = std::get<MmKit>(_dst);
				k.position = static_cast<uint8_t>(_slot);
				k.version = dst.version;
				k.revision = dst.revision;
				return placed(std::move(k), _dst);
			},
			[](const Document& _d, const int _slot) { return Document(emptyKit(std::get<MmKit>(_d), static_cast<uint8_t>(_slot))); },
			": every track GND-SIN", asStored, kitPlays,
			[](const Document& _d, const std::string& _name, std::string& _error) -> std::optional<Document>
			{
				const auto n = kitNameBytes(_name, _error);
				if(!n)
					return {};
				auto k = std::get<MmKit>(_d);
				k.name = *n;
				ed::mmSyncLayers(k);
				return Document(k);
			},
			problemsOf,
			[](const int _set, std::string& _name) -> std::optional<Document>
			{
				const auto& sets = deskCore::Starters<MmKit>::all();
				if(_set < 0 || _set >= static_cast<int>(sets.size()))
					return {};
				_name = sets[static_cast<size_t>(_set)].first;
				return Document(sets[static_cast<size_t>(_set)].second);
			}};

		const Shelf g_patterns{
			Kind::Pattern, "p", "pattern", patternLabel,
			[](const Documents& _docs, const EditContext&, const int _p) { return stored(_docs, Kind::Pattern, _p); },
			[](const Clipboard& _c) { return _c.pattern ? std::optional<Document>(*_c.pattern) : std::nullopt; },
			[](Clipboard& _c, const Document& _d) { _c.pattern = std::get<MmPattern>(_d); },
			"Copy a pattern first",
			[](const int _p, const Document&) { return "Copied " + patternLabel(_p) + ": notes, locks, arpeggiator, transposes and its kit link"; },
			[](const Document& _d) { return patternLabel(std::get<MmPattern>(_d).position); },
			[](const Document& _src, const Document& _dst, const int _slot)
			{
				auto p = std::get<MmPattern>(_src);
				p.position = static_cast<uint8_t>(_slot);
				return placed(std::move(p), _dst);
			},
			[](const Document& _d, const int) { return Document(emptyPattern(std::get<MmPattern>(_d))); },
			": no notes or locks (length, speed, swing and its kit link stay)", asStored, [](const EditContext&, int) { return false; }, nullptr,
			problemsOf};

		// A song name: 7-bit printable, upper case, at most 14 characters (a name that fills the 14 bytes has no NUL).
		std::optional<Document> songRenamed(const Document& _d, const std::string& _name, std::string& _error)
		{
			auto s = std::get<MmSong>(_d);
			if(_name.size() > s.name.size())
			{
				_error = "A song name has at most 14 characters";
				return {};
			}
			s.name.fill(0);
			for(size_t i = 0; i < _name.size(); ++i)
			{
				const auto c = static_cast<unsigned char>(_name[i]);
				if(c < 0x20 || c > 0x7e)
				{
					_error = "name: 7-bit printable characters only";
					return {};
				}
				s.name[i] = static_cast<uint8_t>(std::toupper(c));
			}
			ed::mmSyncLayers(s);
			return Document(s);
		}
		std::string songLabel(const int _s) { return "S" + std::string(_s < 9 ? "0" : "") + std::to_string(_s + 1); }

		const Shelf g_songs{
			Kind::Song, "s", "song", songLabel,
			[](const Documents& _docs, const EditContext&, const int _s) { return stored(_docs, Kind::Song, _s); },
			[](const Clipboard& _c) { return _c.song ? std::optional<Document>(*_c.song) : std::nullopt; },
			[](Clipboard& _c, const Document& _d) { _c.song = std::get<MmSong>(_d); },
			"Copy a song first",
			[](const int _s, const Document& _d) { return "Copied " + songLabel(_s) + " " + songNameText(std::get<MmSong>(_d)); },
			[](const Document& _d) { return songNameText(std::get<MmSong>(_d)); },
			[](const Document& _src, const Document& _dst, const int _slot)
			{
				auto s = std::get<MmSong>(_src);
				const auto& dst = std::get<MmSong>(_dst);
				s.position = static_cast<uint8_t>(_slot);
				s.version = dst.version;
				s.revision = dst.revision;
				return placed(std::move(s), _dst);
			},
			[](const Document& _d, const int _slot) { return Document(emptySong(std::get<MmSong>(_d), static_cast<uint8_t>(_slot))); },
			": no rows, no name", asStored, [](const EditContext&, int) { return false; }, songRenamed, problemsOf};

		// 0.6: the GLOBAL page's Copy and Paste (the machine's global slot menu): the active global, whole; a paste keeps
		// the target's position and format bytes. Clear is globalReset (the factory global).
		std::string globalLabel(const int _g) { return "GLOBAL " + std::to_string(_g + 1); }

		const Shelf g_globals{
			Kind::Global, "slot", "global", globalLabel,
			[](const Documents& _docs, const EditContext&, const int _g) { return stored(_docs, Kind::Global, _g); },
			[](const Clipboard& _c) { return _c.global ? std::optional<Document>(*_c.global) : std::nullopt; },
			[](Clipboard& _c, const Document& _d) { _c.global = std::get<MmGlobal>(_d); },
			"Copy a global first",
			[](const int _g, const Document&) { return "Copied " + globalLabel(_g) + ": channels, control, multi map, MIDI tracks, routing and tune"; },
			[](const Document& _d) { return globalLabel(std::get<MmGlobal>(_d).position); },
			[](const Document& _src, const Document& _dst, const int _slot)
			{
				auto g = std::get<MmGlobal>(_src);
				const auto& dst = std::get<MmGlobal>(_dst);
				g.position = static_cast<uint8_t>(_slot);
				g.version = dst.version;
				g.revision = dst.revision;
				return Document(g);
			},
			[](const Document&, const int _slot) { return Document(ed::mmFactoryGlobal(static_cast<uint8_t>(_slot))); },
			": the factory settings", asStored, [](const EditContext&, int) { return false; }, nullptr, problemsOf};

		const Shelf* shelfOf(const int _kind)
		{
			for(const auto* sh : {&g_kits, &g_patterns, &g_songs, &g_globals})
				if(static_cast<int>(sh->kind) == _kind)
					return sh;
			return nullptr;
		}
	}

	namespace
	{

		// ---- the document the row's kind names, its op's function, the change ----
		struct Edited
		{
			Document before;
			Document after;
		};

		template<typename T, typename Wrap = T>
		std::optional<Edited> run(const Edits<T>& _edits, const T& _doc, const std::string& _op, const In& _in)
		{
			const auto it = _edits.find(_op);
			if(it == _edits.end())
			{
				_in.a.error("no edit for command " + _op);	// a table row without its function
				return {};
			}
			if constexpr(!std::is_same_v<T, MmGlobal>)
				if(std::vector<std::string> none; !hasTracks(_doc, _in.a.command(), none))
				{
					_in.a.error(none.front());
					return {};
				}
			auto after = it->second(_doc, _in);
			if(!after)
				return {};
			if constexpr(!std::is_same_v<T, MmGlobal>)
				ed::mmSyncLayers(*after);
			return Edited{Document(Wrap{_doc}), Document(Wrap{*after})};
		}

		std::optional<Edited> edit(const Documents& _docs, const Kind _kind, const std::string& _op, const In& _in, const EditContext& _c)
		{
			switch(_kind)
			{
			case Kind::Pattern:
			{
				const int p = _in.a.integer("p");
				const auto it = _docs.patterns.find(static_cast<uint8_t>(p));
				if(it == _docs.patterns.end())
				{
					_in.a.error("pattern " + std::to_string(p + 1) + " is not read yet");
					return {};
				}
				return run(patternEdits(), it->second, _op, _in);
			}
			case Kind::WorkingKit:
			{
				const int k = _in.a.integer("k");
				if(k != _c.currentKit)
				{
					_in.a.error("kit " + std::to_string(k + 1) + " is not the kit that plays: " + _op + " edits the kit that plays");
					return {};
				}
				const auto* kit = _docs.workingKitOf(k);
				if(!kit)
				{
					_in.a.error("the kit that plays is not read yet");
					return {};
				}
				const bool second = _in.a.has("t") && ed::mmIsSecond(_in.a.integer("t"));
				if(_in.a.has("t") && _in.a.integer("t") >= ed::g_mmTrackEnd && !second)
				{
					_in.a.error("t: there is no such track");
					return {};
				}
				if(second && !takesSecond(_op))
				{
					_in.a.error("t: a sound B has no " + _op + " of its own");
					return {};
				}
				if(_in.a.has("t") && !second && !ed::mmIsSynth(_in.a.integer("t")) && _op != "param" && _op != "revertTrack")
				{
					_in.a.error("t: " + trackName(_in.a.integer("t")) + " is not a synth track");
					return {};
				}
				return run<MmKit, WorkingKit>(kitEdits(), *kit, _op, _in);
			}
			case Kind::Global:
			{
				const auto it = _c.currentGlobal < 0 ? _docs.globals.end() : _docs.globals.find(static_cast<uint8_t>(_c.currentGlobal));
				if(it == _docs.globals.end())
				{
					_in.a.error("the active global is not read yet");
					return {};
				}
				return run(globalEdits(), it->second, _op, _in);
			}
			case Kind::Song:
			{
				const int sl = _in.a.integer("s");
				const auto it = _docs.songs.find(static_cast<uint8_t>(sl));
				if(it == _docs.songs.end())
				{
					_in.a.error("song " + std::to_string(sl + 1) + " is not read yet");
					return {};
				}
				const auto fn = deskCore::songRows::edits().find(_op);
				if(fn == deskCore::songRows::edits().end())
				{
					_in.a.error("no edit for command " + _op);
					return {};
				}
				auto after = editSong(it->second, fn->second, _op, _in);
				if(!after)
					return {};
				ed::mmSyncLayers(*after);
				return Edited{Document(it->second), Document(*after)};
			}
			default:
				_in.a.error("unknown command " + _op);
				return {};
			}
		}

	}

	std::vector<std::string> editOps()
	{
		std::vector<std::string> ops;
		const auto add = [&ops](const auto& _edits)
		{
			for(const auto& [op, fn] : _edits)
				ops.push_back(op);
		};
		add(patternEdits());
		add(kitEdits());
		add(globalEdits());
		add(deskCore::songRows::edits());
		for(const auto& op : deskCore::library::ops())
			ops.push_back(op);
		for(const auto& op : deskCore::trackParts::ops())
			ops.push_back(op);
		return ops;
	}

	EditResult apply(const Documents& _docs, const Value& _command, const Clipboard& _clipboard, const EditContext& _context)
	{
		EditResult result;
		const auto op = deskCore::opOf(_command);
		const auto* row = MmModel::commands().find(op);
		if(!row || row->owner != deskCore::Owner::Core || row->core != deskCore::CoreOp::Edit || row->kind < 0)
		{
			result.errors.push_back("unknown command " + op);
			return result;
		}
		// the table's own check (the router runs it too): the edits then trust its types and ranges
		if(auto errors = CommandTable::check(*row, _command); !errors.empty())
		{
			result.errors = std::move(errors);
			return result;
		}
		auto clipboard = _clipboard;
		if(row->group == g_track)
		{
			result = applyTrack(_docs, _command, clipboard, _context);
			if(result.errors.empty() && !(clipboard == _clipboard))
				result.clipboard = std::move(clipboard);
			return result;
		}
		if(row->group == g_library)
		{
			result = deskCore::library::apply<MmModel>(_docs, _command, op, shelfOf(row->kind), clipboard, _context);
			if(result.errors.empty() && !(clipboard == _clipboard))
				result.clipboard = std::move(clipboard);
			return result;
		}
		const Args args(_command, result.errors);
		const In in{args, clipboard, result.note, _docs};
		const auto e = edit(_docs, static_cast<Kind>(row->kind), op, in, _context);
		if(!e || !result.errors.empty())
		{
			result.note.clear();
			return result;
		}
		if(auto problems = problemsOf(e->after); !problems.empty())
		{
			result.errors = std::move(problems);
			result.note.clear();
			return result;
		}
		if(!(e->before == e->after))
			result.changes.push_back({e->before, e->after});
		if(!(clipboard == _clipboard))
			result.clipboard = std::move(clipboard);
		return result;
	}
}

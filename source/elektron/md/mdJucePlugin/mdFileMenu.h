#pragma once

// The standalone apps' File menu: New, Open, Save, Save As, Import and Export SysEx, and when the app last kept the work by
// itself. A project is the plug-in's whole state in a file (what "Save current state..." wrote before, which it still
// opens), named for its machine: <name>.machinedrum or <name>.monomachine. New, Import and Export are the page's own dialogs
// (PageEditor::showFileDialog). The page has the same entries and keys (mdFileActions.h, skins/shared/deskFiles.js): it
// needs them where its web view keeps the keyboard from the menu bar (Windows, Linux). On macOS the menu bar gets a key
// only when the page did not take it, so one press is one save.
//
// Export as WAV is there while our own engine plays: the page's sheet asks what (deskFiles.js), the system's dialog where, and a
// second machine makes the file on a thread of its own (mdWavRender.h).
//
// Header only: mdStandaloneApp.cpp alone includes it, after jucePluginEditorLib/standaloneApp.h.

#include "mdDeskHost.h"
#include "mdFileActions.h"
#include "mdPageEditor.h"
#include "mdPluginProcessor.h"
#include "mdWavRender.h"

#include "jucePluginLib/projectState.h"
#include "juceUiLib/messageRoute.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <exception>
#include <memory>
#include <thread>

namespace mdJucePlugin
{
	class FileMenu : juce::ApplicationCommandTarget, juce::Timer
	{
	public:
		// _noticeOwner: the plug-in instance whose window shows the questions (RecordMenu).
		FileMenu(jucePluginEditorLib::StandaloneWindow& _window, const bool _monomachine, const void* _noticeOwner)
			: m_window(_window)
			, m_machine(_monomachine ? "Monomachine" : "Machinedrum")
			, m_suffix(_monomachine ? ".monomachine" : ".machinedrum")
			, m_otherSuffix(_monomachine ? ".machinedrum" : ".monomachine")
			, m_noticeOwner(_noticeOwner)
		{
			if(auto* s = settings())
				m_file = juce::File::isAbsolutePath(s->getValue(g_fileKey)) ? juce::File(s->getValue(g_fileKey)) : juce::File();
			m_commands.registerAllCommandsForTarget(this);
			m_commands.setFirstCommandTarget(this);
#if !JUCE_MAC
			m_window.addKeyListener(m_commands.getKeyMappings());
#endif
			auto& h = fileActions::handler();
			h.run = [this](const std::string& _what, const elektronData::json::Value& _message) { run(_what, _message); };
			h.state = [this] { return state(); };
		}

		~FileMenu() override
		{
			fileActions::handler() = {};
			stopWav();
#if !JUCE_MAC
			m_window.removeKeyListener(m_commands.getKeyMappings());
#endif
			m_commands.setFirstCommandTarget(nullptr);
		}

		// The menu, as it is now.
		juce::PopupMenu menu()
		{
			juce::PopupMenu m;
			m.addCommandItem(&m_commands, New);
			m.addCommandItem(&m_commands, Open);
			m.addSeparator();
			m.addCommandItem(&m_commands, Save, m_file == juce::File() ? juce::String("Save") : "Save \"" + m_file.getFileNameWithoutExtension() + "\"");
			m.addCommandItem(&m_commands, SaveAs);
			m.addCommandItem(&m_commands, ExportWav);
			m.addSeparator();
			m.addCommandItem(&m_commands, Import);
			m.addCommandItem(&m_commands, Export);
			m.addSeparator();
			const auto kept = m_window.lastAutosave();
			// no action: a note, not an entry that is off (mdMenuLook.h)
			m.addItem(1, kept == juce::Time() ? juce::String("The app keeps your work by itself") : "Your work was kept by itself at " + clock(kept), false, false);
			return m;
		}

	private:
		enum Command : juce::CommandID
		{
			New = 0x4d4d4601,
			Open,
			Save,
			SaveAs,
			Import,
			Export,
			ExportWav
		};

		static constexpr const char* g_fileKey = "projectFile";
		static constexpr size_t g_magicWithin = 64;	// PluginStream writes the state's magic first (Processor::setState)

		ApplicationCommandTarget* getNextCommandTarget() override { return nullptr; }

		void getAllCommands(juce::Array<juce::CommandID>& _commands) override
		{
			_commands.addArray({New, Open, Save, SaveAs, Import, Export, ExportWav});
		}

		void getCommandInfo(const juce::CommandID _id, juce::ApplicationCommandInfo& _info) override
		{
			constexpr auto cmd = juce::ModifierKeys::commandModifier;
			switch(_id)
			{
			case New:
				_info.setInfo("New...", "Starts over; it asks first", "File", 0);
				_info.addDefaultKeypress('n', cmd);
				break;
			case Open:
				_info.setInfo("Open...", "Opens a project", "File", 0);
				_info.addDefaultKeypress('o', cmd);
				break;
			case Save:
				_info.setInfo("Save", "Saves the project", "File", 0);
				_info.addDefaultKeypress('s', cmd);
				break;
			case SaveAs:
				_info.setInfo("Save as...", "Saves the project under another name", "File", 0);
				_info.addDefaultKeypress('s', cmd | juce::ModifierKeys::shiftModifier);
				break;
			case Import:
				_info.setInfo("Import SysEx...", "Kits, patterns and songs from a .syx file", "File", 0);
				break;
			case Export:
				_info.setInfo("Export SysEx...", "Kits, patterns and songs into a .syx file", "File", 0);
				break;
			case ExportWav:
				_info.setInfo("Export as WAV...", "The pattern or the song as a sound file, made by our own engine", "File", 0);
				_info.setActive(ownEngine());
				break;
			default:
				break;
			}
		}

		bool perform(const InvocationInfo& _info) override
		{
			switch(_info.commandID)
			{
			case New:		showPageDialog("new"); return true;
			case Open:		open(); return true;
			case Save:		save({}); return true;
			case SaveAs:	saveAs({}); return true;
			case Import:	showPageDialog("import"); return true;
			case Export:	showPageDialog("export"); return true;
			case ExportWav:	wavSheet(); return true;
			default:		return false;
			}
		}

		void run(const std::string& _what, const elektronData::json::Value& _message)
		{
			if(_what == "new")
				showPageDialog("new");
			else if(_what == "saveFirst")	// New's "Save them first": the new project starts once the old one is in its file
				save([this] { showPageDialog("fresh"); });
			else if(_what == "open")
				open();
			else if(_what == "save")
				save({});
			else if(_what == "saveAs")
				saveAs({});
			else if(_what == "forget")
				setFile({});
			else if(_what == "wav")
				wavSheet();
			else if(_what == "wavMake")
				wavMake(_message);
			else if(_what == "wavStop")
				stopWav();
		}

		fileActions::State state() const
		{
			fileActions::State s;
			s.name = m_file.getFileNameWithoutExtension().toStdString();
			s.saved = m_saved == juce::Time() ? std::string() : clock(m_saved).toStdString();
			const auto kept = m_window.lastAutosave();
			s.autosaved = kept == juce::Time() ? std::string() : clock(kept).toStdString();
			s.say = m_say;
			s.number = m_sayNumber;
			s.wav = ownEngine();
			return s;
		}

		void open()
		{
			m_chooser = std::make_unique<juce::FileChooser>("Open a " + m_machine + " project", folder(), "*");
			m_chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
				[this, alive = std::weak_ptr<int>(m_alive)](const juce::FileChooser& _c)
			{
				if(alive.expired() || _c.getResult() == juce::File())
					return;
				const auto file = _c.getResult();
				if(file.hasFileExtension(m_otherSuffix))
				{
					notify("Cannot open " + file.getFileName(), "It is a project of the other machine's editor.", {"OK"});
					return;
				}
				juce::MemoryBlock data;
				if(!file.loadFileAsData(data) || !isState(data))
				{
					notify("Cannot open " + file.getFileName(), "It is not a project of this editor. A .syx file opens with File > Import SysEx.", {"OK"});
					return;
				}
				notify("Open " + file.getFileNameWithoutExtension() + "?",
					"The kits, patterns, songs and settings you have now are replaced. There is no undo.",
					{"Open", "Save mine first", "Cancel"}, [this, alive, file, data](const int _button)
				{
					if(alive.expired() || (_button != 0 && _button != 1))
						return;
					const auto load = [this, file, data] { this->load(file, data); };
					if(_button == 0)
						load();
					else
						save(load);
				});
			});
		}

		void load(const juce::File& _file, const juce::MemoryBlock& _data)
		{
			auto* p = m_window.getAudioProcessor();
			if(!p)
				return;
			p->setStateInformation(_data.getData(), static_cast<int>(_data.getSize()));
			setFile(_file);
			m_saved = {};
			say("Opened " + _file.getFileNameWithoutExtension());
		}

		// _then: what follows once it is saved (not when the user cancels, or it fails).
		void save(std::function<void()> _then)
		{
			// a project moved or on a disk that is gone: ask where, rather than write a file where nobody looks
			if(m_file == juce::File() || !m_file.getParentDirectory().isDirectory())
				saveAs(std::move(_then));
			else if(write(m_file) && _then)
				_then();
		}

		void saveAs(std::function<void()> _then)
		{
			const auto start = m_file != juce::File() ? m_file : folder().getChildFile("My " + m_machine + m_suffix);
			m_chooser = std::make_unique<juce::FileChooser>("Save the project", start, "*" + m_suffix);
			m_chooser->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
				| juce::FileBrowserComponent::warnAboutOverwriting,
				[this, alive = std::weak_ptr<int>(m_alive), then = std::move(_then)](const juce::FileChooser& _c)
			{
				if(alive.expired() || _c.getResult() == juce::File())
					return;
				const auto chosen = _c.getResult();
				const auto file = chosen.hasFileExtension(m_suffix) ? chosen : chosen.getSiblingFile(chosen.getFileName() + m_suffix);
				// the chooser asked about the name it saw, not about the one with our suffix
				if(file != chosen && file.exists())
				{
					notify("Replace " + file.getFileName() + "?", "A project with this name is there already.", {"Replace", "Cancel"},
						[this, alive, file, then](const int _button)
					{
						if(!alive.expired() && _button == 0 && write(file) && then)
							then();
					});
					return;
				}
				if(write(file) && then)
					then();
			});
		}

		bool write(const juce::File& _file)
		{
			juce::MemoryBlock data;
			if(auto* p = dynamic_cast<AudioPluginAudioProcessor*>(m_window.getAudioProcessor()))
				p->getProjectFile(data);
			// through a temporary file: a full disk leaves the project that was there
			if(!isState(data) || !_file.replaceWithData(data.getData(), data.getSize()))
			{
				notify("Not saved", "Could not write " + _file.getFullPathName() + ".", {"OK"});
				return false;
			}
			setFile(_file);
			m_saved = juce::Time::getCurrentTime();
			say("Saved " + _file.getFileNameWithoutExtension());
			return true;
		}

		static bool isState(const juce::MemoryBlock& _data)
		{
			const std::string magic = pluginLib::g_projectMagic;
			const auto* b = static_cast<const char*>(_data.getData());
			const auto* e = b + std::min(_data.getSize(), g_magicWithin);
			return std::search(b, e, magic.begin(), magic.end()) != e;
		}

		juce::File folder() const
		{
			return m_file != juce::File() && m_file.getParentDirectory().isDirectory() ? m_file.getParentDirectory()
				: fileActions::userFolder();
		}

		void setFile(const juce::File& _file)
		{
			m_file = _file;
			if(_file == juce::File())
				m_saved = {};
			if(auto* s = settings())
				s->setValue(g_fileKey, _file.getFullPathName());
		}

		juce::PropertySet* settings() const
		{
			return m_window.pluginHolder ? m_window.pluginHolder->settings.get() : nullptr;
		}

		void say(const juce::String& _text)
		{
			m_say = _text.toStdString();
			++m_sayNumber;
		}

		PageEditor* page() const
		{
			auto* const p = dynamic_cast<jucePluginEditorLib::Processor*>(m_window.getAudioProcessor());
			auto* const state = p ? p->getEditorState() : nullptr;
			return state ? dynamic_cast<PageEditor*>(state->getEditor()) : nullptr;
		}

		void showPageDialog(const std::string& _which) const
		{
			if(auto* editor = page())
				editor->showFileDialog(_which);
		}

		// ---- Export as WAV ----

		AudioPluginAudioProcessor* processor() const { return dynamic_cast<AudioPluginAudioProcessor*>(m_window.getAudioProcessor()); }

		bool ownEngine() const
		{
			const auto* const p = processor();
			return p && p->machineFacts().kind == MachineFacts::Kind::Native;
		}

		std::vector<uint8_t> content() const
		{
			const auto* const p = processor();
			const auto* const desk = p ? p->getDeskHost() : nullptr;
			return desk ? desk->nativeContent() : std::vector<uint8_t>{};
		}

		bool mono() const { return m_suffix == ".monomachine"; }

		void wavSheet()
		{
			using elektronData::json::Value;
			auto* const editor = page();
			if(!editor || !ownEngine())
				return;
			const auto names = wavRender::names(mono(), content());
			auto* const s = settings();
			Value m = Value::object(), machines = Value::array(), last = Value::object(), ends = Value::object();
			machines.push(mono() ? "MM" : "MD");
			ends.set("pattern", s && s->getValue("wavEndPattern") == "ring" ? "ring" : "loop");
			ends.set("song", s && s->getValue("wavEndSong") == "loop" ? "loop" : "ring");
			last.set("times", s ? std::clamp(s->getIntValue("wavTimes", 4), 1, 8) : 4);
			last.set("ends", std::move(ends));
			m.set("type", "fileMenu");
			m.set("do", "wav");
			m.set("names", std::move(machines));
			m.set("pattern", names.pattern);
			m.set("song", names.song);
			m.set("first", names.inSong ? "song" : "pattern");
			m.set("last", std::move(last));
			editor->sendToPage(std::move(m));
		}

		// _end: the sheet goes, with something to say or without.
		void wavPart(const double _part, const bool _end = false, const juce::String& _note = {}) const
		{
			using elektronData::json::Value;
			auto* const editor = page();
			if(!editor)
				return;
			Value m = Value::object();
			m.set("type", "fileMenu");
			m.set("do", "wavPart");
			m.set("part", _part);
			if(_end)
			{
				m.set("end", true);
				m.set("note", _note.toStdString());
			}
			editor->sendToPage(std::move(m));
		}

		void wavMake(const elektronData::json::Value& _message)
		{
			stopWav();
			if(!ownEngine())
			{
				wavPart(0, true, "Export as WAV works with our own engine.");
				return;
			}
			const auto text = [](const elektronData::json::Value* const _v) { return _v && _v->isString() ? _v->asString() : std::string(); };
			const auto* const ends = _message.find("ends");
			const auto endOf = [&](const char* const _what) { return text(ends && ends->isObject() ? ends->find(_what) : nullptr); };
			wavRender::Job job;
			job.mono = mono();
			job.content = content();
			job.extras = !processor() || processor()->extras();
			job.song = text(_message.find("what")) == "song";
			const auto* const times = _message.find("times");
			job.times = times && times->isNumber() ? std::clamp(static_cast<int>(times->asNumber()), 1, 8) : 4;
			job.loop = endOf(job.song ? "song" : "pattern") != "ring";
			if(auto* s = settings())
			{
				s->setValue("wavTimes", job.times);
				s->setValue("wavEndPattern", juce::String(endOf("pattern")));
				s->setValue("wavEndSong", juce::String(endOf("song")));
			}
#if MDMM_DIAGNOSTICS
			// the journeys: the file goes where the run says, no dialog in front of anything
			if(const auto out = juce::SystemStats::getEnvironmentVariable("GEARMULATOR_MDMM_WAV_EXPORT", {}); out.isNotEmpty())
			{
				startWav(std::move(job), juce::File(out));
				return;
			}
#endif
			const auto names = wavRender::names(job.mono, job.content);
			m_chooser = std::make_unique<juce::FileChooser>("Export as WAV", folder().getChildFile((job.song ? names.song : names.pattern) + ".wav"), "*.wav");
			m_chooser->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
				| juce::FileBrowserComponent::warnAboutOverwriting,
				[this, alive = std::weak_ptr<int>(m_alive), job = std::move(job)](const juce::FileChooser& _c) mutable
			{
				if(alive.expired())
					return;
				const auto chosen = _c.getResult();
				if(chosen == juce::File())
				{
					wavPart(0, true);
					return;
				}
				const auto file = chosen.hasFileExtension("wav") ? chosen : chosen.getSiblingFile(chosen.getFileName() + ".wav");
				// the chooser asked about the name it saw, not about the one with our ending
				startWav(std::move(job), file == chosen ? file : file.getNonexistentSibling());
			});
		}

		void startWav(wavRender::Job _job, const juce::File& _file)
		{
			stopWav();
			m_wavStop = false;
			m_wavDone = false;
			m_wavProgress = 0;
			m_wavNote = {};
			m_wav = std::thread([this, job = std::move(_job), _file]
			{
				juce::String note;
				try
				{
					const auto made = wavRender::render(job, [this](const double _part) { m_wavProgress = _part; }, &m_wavStop);
					if(!made.error.empty())
						note = juce::String(made.error);
					else if(!m_wavStop)
						note = _file.replaceWithData(made.wav.data(), made.wav.size()) ? _file.getFileName() + " is saved"
							: "Not saved. Could not write " + _file.getFileName();
				}
				catch(const std::exception&)
				{
					note = "Not saved. There is not enough memory.";
				}
				m_wavNote = note;
				m_wavDone = true;
			});
			startTimer(100);
		}

		void stopWav()
		{
			stopTimer();
			m_wavStop = true;
			if(m_wav.joinable())
				m_wav.join();
		}

		void timerCallback() override
		{
			if(!m_wavDone)
			{
				wavPart(m_wavProgress);
				return;
			}
			stopWav();
			wavPart(1, true, m_wavNote);
		}

		static juce::String clock(const juce::Time& _t) { return _t.formatted("%H:%M"); }

		// The page's own dialog in this window, else the system's alert (RecordMenu::notify). The last button is the safe answer.
		void notify(const juce::String& _title, const juce::String& _text, const std::vector<juce::String>& _buttons,
			std::function<void(int)> _answered = {}) const
		{
			genericUI::messageRoute::Notice n;
			n.title = _title.toStdString();
			n.text = _text.toStdString();
			for(const auto& b : _buttons)
				n.buttons.push_back(b.toStdString());
			n.answered = _answered;
			const genericUI::messageRoute::OwnerScope owner(m_noticeOwner);
			if(genericUI::messageRoute::offer(std::move(n)))
				return;
			auto options = juce::MessageBoxOptions().withIconType(juce::MessageBoxIconType::QuestionIcon).withTitle(_title).withMessage(_text);
			for(const auto& b : _buttons)
				options = options.withButton(b);
			juce::NativeMessageBox::showAsync(options, [_answered](const int _button)
			{
				if(_answered)
					_answered(_button);
			});
		}

		jucePluginEditorLib::StandaloneWindow& m_window;
		const juce::String m_machine;
		const juce::String m_suffix;
		const juce::String m_otherSuffix;
		const void* const m_noticeOwner;
		juce::ApplicationCommandManager m_commands;
		std::unique_ptr<juce::FileChooser> m_chooser;
		std::thread m_wav;
		std::atomic<bool> m_wavStop{false}, m_wavDone{false};
		std::atomic<double> m_wavProgress{0};
		juce::String m_wavNote;		// the thread's, until m_wavDone
		juce::File m_file;
		juce::Time m_saved;
		std::string m_say;
		int m_sayNumber = 0;
		std::shared_ptr<int> m_alive = std::make_shared<int>(0);
	};
}

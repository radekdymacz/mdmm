// The MD and MM standalones use the shared native-window application
// (jucePluginEditorLib/standaloneApp.h): native title bar, menu bar menus, and the File menu (mdFileMenu.h). On macOS they add
// the Record menu (mdRecordMenu.h), which only the _Standalone targets build and link: this
// file's object is pulled into the app alone (nothing in a plug-in names juce_CreateApplication).
#if JucePlugin_Build_Standalone && JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP
#ifdef __APPLE__
#include "mdBackgroundRun.h"	// first: the JUCE plug-in headers define Component as a macro
#endif
#include "mdPageEditor.h"	// before standaloneApp.h too: juceUiLib/messageBox.h names juce::Component
#include "jucePluginEditorLib/standaloneApp.h"

#include "mdAbout.h"
#include "mdAudioMidiLink.h"
#include "mdFileMenu.h"
#include "mdMenuLook.h"
#include "mdPluginProcessor.h"
#include "mdSettingsMigration.h"
#include "mdUpdater.h"

#include "BinaryData.h"

#if JUCE_MAC
#include "mdRecordMenu.h"
#endif

namespace mdJucePlugin
{
	namespace
	{
		bool isMonomachine(const juce::AudioProcessor& _processor)
		{
			const auto* p = dynamic_cast<const AudioPluginAudioProcessor*>(&_processor);
			return p && p->getModel() == md::MachineModel::Monomachine;
		}

		juce::String editorName(const juce::AudioProcessor& _processor)
		{
			return isMonomachine(_processor) ? MDMM_PRODUCT_NAME_MM : MDMM_PRODUCT_NAME_MD;
		}
	}

	// The window says which editor it is.
	class StandaloneApp : public jucePluginEditorLib::StandaloneApp
	{
	public:
		StandaloneApp() : jucePluginEditorLib::StandaloneApp(ownSettingsName())
		{
#ifdef __APPLE__
			backgroundRun::enterBeforeLaunch();	// the journeys on a person's Mac (mdBackgroundRun.h)
#endif
		}

		juce::String getWindowTitle(juce::AudioProcessor& _processor) const override
		{
			if(!dynamic_cast<const AudioPluginAudioProcessor*>(&_processor))
				return {};
			return editorName(_processor);
		}

		// Our own look for what JUCE draws: the menu bar (windowOpened) and, as the default look, the app's message boxes
		void initialise(const juce::String& _commandLine) override
		{
			const auto face = [](const char* const _data, const int _size) { return juce::Typeface::createSystemTypefaceFor(_data, static_cast<size_t>(_size)); };
			m_look = std::make_unique<MenuLook>(MenuLook::Fonts{face(BinaryData::BarlowCondensedMedium_ttf, BinaryData::BarlowCondensedMedium_ttfSize),
				face(BinaryData::BarlowCondensedSemiBold_ttf, BinaryData::BarlowCondensedSemiBold_ttfSize),
				face(BinaryData::IBMPlexMonoRegular_ttf, BinaryData::IBMPlexMonoRegular_ttfSize)});
			juce::LookAndFeel::setDefaultLookAndFeel(m_look.get());
			menuLookHandler() = [this](const bool _dark)
			{
				if(m_look && _dark != m_look->dark())
					m_look->setDark(_dark);
			};
			jucePluginEditorLib::StandaloneApp::initialise(_commandLine);
		}

		// I-005: an update staged for after exit (Windows, Linux) starts its helper as the app quits
		// (doc/modern-ux/DESIGN-updates.md); "Restart now" has started it already.
		void shutdown() override
		{
			jucePluginEditorLib::StandaloneApp::shutdown();
			menuLookHandler() = {};
			juce::LookAndFeel::setDefaultLookAndFeel(nullptr);
			m_look.reset();
			m_updater->launchPendingSwap(false);
		}

		void windowOpened(jucePluginEditorLib::StandaloneWindow& _window) override
		{
			auto* p = _window.getAudioProcessor();
			if(m_look)
				_window.setMenuLook(*m_look);
			// 0.3.4: About <product> (mdAbout.h): the app menu on macOS, Help elsewhere
			if(p)
			{
				const bool mm = isMonomachine(*p);
				_window.setAbout(editorName(*p), [mm]
				{
					juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::NoIcon,
						juce::String::fromUTF8(about::title(mm).c_str()), juce::String::fromUTF8(about::text().c_str()));
				});
				m_files = std::make_unique<FileMenu>(_window, mm, static_cast<const void*>(dynamic_cast<const AudioPluginAudioProcessor*>(p)));
				_window.setFileMenu([this] { return m_files ? m_files->menu() : juce::PopupMenu(); });
			}
#if JUCE_MAC
			// the journeys on a person's Mac: out of their way (mdBackgroundRun.h)
			backgroundRun::sendWindowBack(_window);
			if(!p)
				return;
			// the notices' owner is the processor as PageEditor names it (mdPageEditor.cpp)
			const void* owner = dynamic_cast<const AudioPluginAudioProcessor*>(p);
			m_record = std::make_unique<RecordMenu>(_window, editorName(*p), isMonomachine(*p) ? "Monomachine" : "Machinedrum", owner);
			_window.addMenu({"Record", [this] { return m_record ? m_record->menu() : juce::PopupMenu(); }});
#endif
		}

		// I-053: the holder's last save at quit writes JUCE's own MIDI list over ours; put the remembered ports back
		void windowClosed(juce::PropertySet& _settings) override
		{
			mdJucePlugin::AudioMidiLink::patchSavedSettings(_settings);
		}

		void windowClosing(jucePluginEditorLib::StandaloneWindow&) override
		{
			m_files.reset();
#if JUCE_MAC
			if(m_record)
				m_record->close();
			m_record.reset();
#endif
		}

	private:
		std::unique_ptr<MenuLook> m_look;
		std::unique_ptr<FileMenu> m_files;
#if JUCE_MAC
		std::unique_ptr<RecordMenu> m_record;
#endif
		// the process's Updater lives as long as the app, so a staged update outlives the window
		juce::SharedResourcePointer<updates::Updater> m_updater;
		// The app's own settings file, not upstream's "Gearmulator MD.settings" (mdSettingsMigration.h), copied
		// from that one the first time. Before the base class is made: it opens the file.
		static juce::String ownSettingsName()
		{
			const auto model = AudioPluginAudioProcessor::getCompiledProductModel();
			const juce::String own(editorStandaloneSettingsName(model));
			copySettingsOnce(settingsOptions(legacyStandaloneSettingsName(model)).getDefaultFile(),
				settingsOptions(own).getDefaultFile());
			return own;
		}
	};
}

JUCE_CREATE_APPLICATION_DEFINE(mdJucePlugin::StandaloneApp)
#endif

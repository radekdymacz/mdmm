// The apps' menu bar and menus as mdMenuLook.h draws them, into pictures: nothing comes on the screen.
//   mdMenuLookTest <folder with the .ttf files> [<folder for the pictures>]
#include "mdMenuLook.h"

#include <cstdlib>
#include <iostream>

namespace
{
	using namespace mdJucePlugin;

	juce::Typeface::Ptr face(const juce::File& _folder, const char* const _name)
	{
		juce::MemoryBlock b;
		if(!_folder.getChildFile(_name).loadFileAsData(b))
			return {};
		return juce::Typeface::createSystemTypefaceFor(b.getData(), b.getSize());
	}

	juce::PopupMenu fileMenu()
	{
		juce::PopupMenu m;
		const auto add = [&](const char* _text, const char* _key, const bool _enabled = true, const bool _ticked = false)
		{
			juce::PopupMenu::Item i(juce::String::fromUTF8(_text));
			i.itemID = m.getNumItems() + 1;
			i.shortcutKeyDescription = _key;
			i.isEnabled = _enabled;
			i.isTicked = _ticked;
			if(_enabled || i.text.startsWith("Export"))	// an entry that is off, not a note
				i.action = [] {};
			m.addItem(std::move(i));
		};
		add("New...", "ctrl + N");
		add("Open...", "ctrl + O");
		m.addSeparator();
		add("Save \"Night Drive\"", "ctrl + S");
		add("Save as...", "ctrl + shift + S");
		add("Export as WAV...", "");
		m.addSeparator();
		add("Import SysEx...", "");
		add("Export SysEx...", "", false);
		juce::PopupMenu sizes;
		sizes.addItem(90, "100 %");
		m.addSubMenu("Window size", sizes);
		add("Start with the last project", "", true, true);
		m.addSeparator();
		add("Your work was kept by itself at 15:42", "", false);
		return m;
	}

	struct Model : juce::MenuBarModel
	{
		juce::StringArray getMenuBarNames() override { return {"File", "Editor", "Audio", "Help"}; }
		juce::PopupMenu getMenuForIndex(int, const juce::String&) override { return fileMenu(); }
		void menuItemSelected(int, int) override {}
	};

	bool save(const juce::Image& _image, const juce::File& _file)
	{
		_file.deleteFile();
		juce::FileOutputStream out(_file);
		return out.openedOk() && juce::PNGImageFormat().writeImageToStream(_image, out);
	}

	// Every entry drawn one under the other, as PopupMenu lays them out.
	juce::Image draw(MenuLook& _look, const float _scale)
	{
		Model model;
		juce::MenuBarComponent bar(&model);
		bar.setLookAndFeel(&_look);
		const auto options = juce::PopupMenu::Options().withTargetComponent(&bar);
		const int barHeight = _look.getDefaultMenuBarHeight(), border = _look.getPopupMenuBorderSizeWithOptions(options);
		const auto menu = fileMenu();
		int width = 0, height = 0;
		const auto each = [&](const std::function<void(const juce::PopupMenu::Item&, int)>& _do)
		{
			juce::PopupMenu::MenuItemIterator it(menu);
			while(it.next())
			{
				const auto& i = it.getItem();
				int w = 0, h = 0;
				_look.getIdealPopupMenuItemSizeWithOptions(i.shortcutKeyDescription.isEmpty() ? i.text : i.text + "   " + i.shortcutKeyDescription, i.isSeparator, 0, w, h, options);
				width = std::max(width, w);
				_do(i, h);
			}
		};
		each([&](const juce::PopupMenu::Item&, const int _h) { height += _h; });
		// as PopupMenu does it: the border only above and below, the rows as wide as the menu
		const int fullWidth = 420, fullHeight = barHeight + height + 2 * border + 24;
		juce::Image image(juce::Image::RGB, juce::roundToInt(fullWidth * _scale), juce::roundToInt(fullHeight * _scale), true);
		juce::Graphics g(image);
		g.addTransform(juce::AffineTransform::scale(_scale));
		g.fillAll(juce::Colour(_look.dark() ? 0xff131412u : 0xffcdcec9u));
		{
			juce::Graphics::ScopedSaveState s(g);
			g.reduceClipRegion(0, 0, fullWidth, barHeight);
			_look.drawMenuBarBackground(g, fullWidth, barHeight, true, bar);
			int x = 0, n = 0;
			for(const auto& name : model.getMenuBarNames())
			{
				const int w = _look.getMenuBarItemWidth(bar, n, name);
				juce::Graphics::ScopedSaveState t(g);
				g.setOrigin(x, 0);
				_look.drawMenuBarItem(g, w, barHeight, n, name, n == 1, n == 0, true, bar);
				x += w;
				++n;
			}
		}
		g.setOrigin(0, barHeight);
		g.reduceClipRegion(0, 0, width, height + 2 * border);	// the menu's own window
		_look.drawMenu(g, width, height + 2 * border, _look.getMenuBarItemWidth(bar, 0, "File"), true);
		int y = border, n = 0;
		each([&](const juce::PopupMenu::Item& _i, const int _h)
		{
			_look.drawPopupMenuItemWithOptions(g, {0, y, width, _h}, ++n == 2, _i, options);
			y += _h;
		});
		bar.setLookAndFeel(nullptr);
		return image;
	}
}

// The file window JUCE makes itself, in a parent that is on no screen.
static juce::Image fileWindow(mdJucePlugin::MenuLook& _look, const juce::File& _folder)
{
	juce::LookAndFeel::setDefaultLookAndFeel(&_look);
	juce::Image image;
	{
		juce::Component parent;
		parent.setSize(640, 540);
		const juce::WildcardFileFilter all("*", "*", {});
		juce::FileBrowserComponent browser(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
			_folder.getChildFile("My Machinedrum.machinedrum"), &all, nullptr);
		juce::FileChooserDialogBox box("Save the project", {}, browser, true, _look.findColour(juce::ResizableWindow::backgroundColourId), &parent);
		box.setBounds(20, 20, 600, 500);
		box.setVisible(true);
		image = box.createComponentSnapshot(box.getLocalBounds(), true, 1.5f);
		// a selected row by hand, under the ones it lists
		if(auto* list = dynamic_cast<juce::Component*>(browser.getDisplayComponent()))
		{
			juce::Graphics g(image);
			g.addTransform(juce::AffineTransform::scale(1.5f));
			const auto at = box.getLocalArea(list, list->getLocalBounds()).reduced(1);
			g.setOrigin(at.getX(), at.getBottom() - 22);
			g.reduceClipRegion(0, 0, at.getWidth(), 22);
			_look.drawFileBrowserRow(g, at.getWidth(), 22, {}, "Night Drive.machinedrum", nullptr, "42 KB", "31 Dec '26 09:47", false, true, 0, *browser.getDisplayComponent());
		}
	}
	juce::LookAndFeel::setDefaultLookAndFeel(nullptr);
	return image;
}

int main(const int _argc, char** _argv)
{
	if(_argc < 2)
		return EXIT_FAILURE;
	const juce::ScopedJuceInitialiser_GUI gui;
	const juce::File fonts(juce::String::fromUTF8(_argv[1]));
	MenuLook::Fonts f{face(fonts, "BarlowCondensed-Medium.ttf"), face(fonts, "BarlowCondensed-SemiBold.ttf"), face(fonts, "IBMPlexMono-Regular.ttf")};
	int failed = 0;
	const auto check = [&](const bool _ok, const char* const _what)
	{
		if(!_ok)
		{
			++failed;
			std::cout << "FAILED: " << _what << '\n';
		}
	};
	check(f.text && f.strong && f.mono, "the three fonts load");
	{
		MenuLook look(std::move(f));
		const juce::PopupMenu::Options options;
		int w = 0, wide = 0, h = 0;
		look.getIdealPopupMenuItemSizeWithOptions("Save as...", false, 0, w, h, options);
		look.getIdealPopupMenuItemSizeWithOptions("Your work was kept by itself at 15:42, and it says so", false, 0, wide, h, options);
		check(h == 28 && wide > w, "a longer entry makes a wider menu");
		check(MenuLook::keyText("ctrl + shift + S") == "Ctrl+Shift+S" && MenuLook::keyText("F5") == "F5" && MenuLook::keyText("Ctrl +") == "Ctrl +", "keys as the page writes them");
		for(const bool dark : {false, true})
		{
			look.setDark(dark);
			const auto plate = look.findColour(juce::AlertWindow::backgroundColourId), ink = look.findColour(juce::PopupMenu::textColourId);
			check(plate.isOpaque() && std::abs(plate.getPerceivedBrightness() - ink.getPerceivedBrightness()) > .6f, "the text stands out from the plate");
			const auto image = draw(look, 2);
			check(image.isValid(), "a picture");
			// the app's own file window: what it writes can be read on what lies under it
			const auto reads = [&](const int _text, const int _ground)
			{
				return std::abs(look.findColour(_text).getPerceivedBrightness() - look.findColour(_ground).getPerceivedBrightness()) > .6f;
			};
			check(reads(juce::FileChooserDialogBox::titleTextColourId, juce::ResizableWindow::backgroundColourId)
				&& reads(juce::Label::textColourId, juce::ResizableWindow::backgroundColourId), "the file window's title and its word for the name");
			check(reads(juce::FileBrowserComponent::currentPathBoxTextColourId, juce::FileBrowserComponent::currentPathBoxBackgroundColourId)
				&& reads(juce::FileBrowserComponent::filenameBoxTextColourId, juce::FileBrowserComponent::filenameBoxBackgroundColourId)
				&& reads(juce::DirectoryContentsDisplayComponent::textColourId, juce::ListBox::backgroundColourId)
				&& reads(juce::DirectoryContentsDisplayComponent::highlightedTextColourId, juce::DirectoryContentsDisplayComponent::highlightColourId)
				&& reads(juce::TextEditor::highlightedTextColourId, juce::TextEditor::highlightColourId), "the file window's path, list and name");
			if(_argc > 2)
				check(save(fileWindow(look, fonts), juce::File(juce::String::fromUTF8(_argv[2])).getChildFile(dark ? "files-dark.png" : "files-light.png")), "written");
			if(_argc > 2)
				check(save(image, juce::File(juce::String::fromUTF8(_argv[2])).getChildFile(dark ? "menu-dark.png" : "menu-light.png")), "written");
		}
	}
	if(failed)
		return EXIT_FAILURE;
	std::cout << "mdMenuLookTest: all passed\n";
	return EXIT_SUCCESS;
}

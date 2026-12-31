#pragma once

// The look of what JUCE draws in the standalone apps: the menu bar in the window and its menus (Linux, Windows; on macOS the
// system draws the menu bar), and the app's own message boxes. The page's: a dark strip on top, the open menu's name on the
// plate as a tab, the menus as the page's own (skins/shared/deskModal.css, .deskmenu), in its fonts and on its plate, light
// or dark; every size and colour is measured there (ux-review, menu-style). No BinaryData here, so a test can draw it with the fonts from their files (mdMenuLookTest.cpp).

#include "juce_gui_basics/juce_gui_basics.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <type_traits>
#include <vector>

namespace mdJucePlugin
{
	// The page's plate is dark: its `look` command says so (deskHost.cpp). The message thread only.
	inline std::function<void(bool _dark)>& menuLookHandler()
	{
		static std::function<void(bool)> h;
		return h;
	}

	// juce's Component: the plug-in headers define that name (and Point) as a macro
	using juce_Component = std::remove_reference_t<decltype(std::declval<juce::MouseEvent>().eventComponent[0])>;

	class MenuLook final : public juce::LookAndFeel_V4
	{
	public:
		struct Fonts
		{
			juce::Typeface::Ptr text, strong, mono;		// Barlow Condensed Medium and SemiBold, IBM Plex Mono
		};

		explicit MenuLook(Fonts _fonts) : m_fonts(std::move(_fonts))
		{
			if(m_fonts.text)
				setDefaultSansSerifTypeface(m_fonts.text);
			setDark(false);
		}

		// From now on: a menu reads it when it opens.
		void setDark(const bool _dark)
		{
			m_dark = _dark;
			m_plate = juce::Colour(_dark ? 0xff161716u : 0xffd9dad6u);
			m_ink = juce::Colour(_dark ? 0xffeeeeeeu : 0xff1c1c1cu);
			// everything JUCE draws starts from the plate and its ink: the app's own file windows too, their title, path, list and name
			// (a Linux without zenity and kdialog shows them)
			const auto field = juce::Colour(_dark ? 0xff232422u : 0xffe9eae6u), line = m_plate.interpolatedWith(m_ink, .4f);
			setColourScheme({m_plate, field, field, line, m_ink, line, m_plate, m_ink, m_ink});
			setColour(juce::CaretComponent::caretColourId, m_ink);
			setColour(juce::TextEditor::highlightColourId, m_ink);
			// not opaque: PopupMenu then asks for a window with an alpha channel, for the round corners
			setColour(juce::PopupMenu::backgroundColourId, m_plate.withAlpha(.99f));
			setColour(juce::PopupMenu::textColourId, m_ink);
			setColour(juce::PopupMenu::highlightedBackgroundColourId, m_ink);
			setColour(juce::PopupMenu::highlightedTextColourId, m_plate);
			setColour(juce::AlertWindow::backgroundColourId, m_plate);
			setColour(juce::AlertWindow::textColourId, m_ink);
			setColour(juce::AlertWindow::outlineColourId, m_ink);
			setColour(juce::TextButton::buttonColourId, juce::Colour(_dark ? 0xff3a3b38u : 0xff252623u));
			setColour(juce::TextButton::textColourOffId, juce::Colour(0xffe7e6dfu));
			setColour(juce::TextButton::textColourOnId, juce::Colour(0xffe7e6dfu));
			setColour(juce::ComboBox::outlineColourId, line);
		}

		bool dark() const { return m_dark; }

		// ---- the menu bar: the web page's tab strip ----

		int getDefaultMenuBarHeight() override { return 24; }

		juce::Font getMenuBarFont(juce::MenuBarComponent&, int, const juce::String&) override { return font(m_fonts.strong, 13).withExtraKerningFactor(.12f); }

		int getMenuBarItemWidth(juce::MenuBarComponent& _bar, const int _index, const juce::String& _text) override
		{
			return juce::roundToInt(width(getMenuBarFont(_bar, _index, _text), _text.toUpperCase())) + 24;
		}

		void drawMenuBarBackground(juce::Graphics& _g, int, int, bool, juce::MenuBarComponent&) override { _g.fillAll(juce::Colour(0xff171716u)); }

		void drawMenuBarItem(juce::Graphics& _g, const int _width, const int _height, const int _index, const juce::String& _text,
			const bool _over, const bool _open, bool, juce::MenuBarComponent& _bar) override
		{
			if(_open || _over)	// a tab: the open menu's is one piece with the menu
			{
				const auto tab = [&](const float _in)
				{
					juce::Path p;
					p.addRoundedRectangle(_in, 3.0f + _in, static_cast<float>(_width) - 2 * _in, static_cast<float>(_height), 6.0f - _in, 6.0f - _in, true, true, false, false);
					return p;
				};
				if(_open && m_dark)
				{
					_g.setColour(m_ink);
					_g.fillPath(tab(0));
				}
				_g.setColour(_open ? m_plate : juce::Colour(0xff2b2b29u));
				_g.fillPath(tab(_open && m_dark ? 1.0f : 0.0f));
			}
			_g.setColour(_open ? m_ink : juce::Colour(_over ? 0xffeeeeeeu : 0xffb4b4acu));
			_g.setFont(getMenuBarFont(_bar, _index, _text));
			_g.drawText(_text.toUpperCase(), 0, 3, _width, _height - 3, juce::Justification::centred, false);
		}

		// ---- a menu ----

		juce::Font getPopupMenuFont() override { return font(m_fonts.text, 13); }

		int getPopupMenuBorderSize() override { return 5; }		// the line and 4 px
		int getPopupMenuBorderSizeWithOptions(const juce::PopupMenu::Options&) override { return 5; }

		void preparePopupMenuWindow(juce_Component& _window) override
		{
			m_windows.erase(std::remove_if(m_windows.begin(), m_windows.end(), [](const auto& _w) { return _w == nullptr; }), m_windows.end());
			m_windows.emplace_back(&_window);
		}

		void drawPopupMenuBackgroundWithOptions(juce::Graphics& _g, const int _width, const int _height, const juce::PopupMenu::Options& _options) override
		{
			drawMenu(_g, _width, _height, titleOver(_width, _height, _options), juce::Desktop::canUseSemiTransparentWindows());
		}

		// _title: how much of the upper line is left out, from the left, where the menu hangs on its title in the bar. _round: the
		// window can be transparent; else its corners would be black (Linux without a compositor).
		void drawMenu(juce::Graphics& _g, const int _width, const int _height, const int _title, const bool _round) const
		{
			const auto shape = [&](const float _in)
			{
				const float r = _round ? 6.0f - _in : 0.0f;
				juce::Path p;
				p.addRoundedRectangle(_in, _in, static_cast<float>(_width) - 2 * _in, static_cast<float>(_height) - 2 * _in, r, r, _title == 0, true, true, true);
				return p;
			};
			_g.setColour(m_ink);
			_g.fillPath(shape(0));
			_g.setColour(m_plate);
			_g.fillPath(shape(1));
			if(_title > 0)	// the title's own edges: a line in the dark look, the plate itself in the light one
				_g.fillRect(m_dark ? 1 : 0, 0, _title - (m_dark ? 2 : 0), 1);
		}

		void getIdealPopupMenuItemSizeWithOptions(const juce::String& _text, const bool _separator, int, int& _width, int& _height,
			const juce::PopupMenu::Options& _options) override
		{
			_width = 210;
			_height = _separator ? 9 : 28;
			if(_separator)
				return;
			// _text: the entry and its key, three spaces between them (PopupMenu's getTextForMeasurement)
			const int key = _text.lastIndexOf("   ");
			const auto words = key < 0 ? _text : _text.substring(0, key);
			float w = width(getPopupMenuFont(), words) + 24;		// 24: a tick or an arrow
			if(key >= 0)
				w += width(font(m_fonts.mono, 11), keyText(_text.substring(key + 3)));
			w = std::max(w, width(font(m_fonts.mono, 11), words));	// a note
			_width = std::max(_width, juce::roundToInt(w + 1) + left(_options, false) + 10 + 2 * g_side);
		}

		void drawPopupMenuItemWithOptions(juce::Graphics& _g, const juce::Rectangle<int>& _area, const bool _over, const juce::PopupMenu::Item& _item,
			const juce::PopupMenu::Options& _options) override
		{
			const auto row = _area.reduced(g_side, 0);
			if(_item.isSeparator)
			{
				_g.setColour(juce::Colour(m_dark ? 0xff4b4b4bu : 0xffa6a6a2u));
				_g.fillRect(row.getX() + 6, row.getCentreY(), row.getWidth() - 12, 1);
				return;
			}
			const bool lit = _over && _item.isEnabled;
			if(lit)
			{
				_g.setColour(m_ink);
				_g.fillRoundedRectangle(row.toFloat(), 4.0f);
			}
			// a line that only tells something: nothing to press, not even at another time
			const bool note = !_item.isEnabled && !_item.action && !_item.subMenu && !_item.commandManager;
			const auto ink = (lit ? m_plate : m_ink).withAlpha(note ? .65f : _item.isEnabled ? 1.0f : .4f);
			auto r = row.withTrimmedRight(10);
			const auto tickArea = r.removeFromLeft(left(_options, _item.isTicked));
			_g.setColour(ink);
			if(_item.isTicked)
			{
				const auto c = tickArea.toFloat().getTopRight().translated(-10.0f, static_cast<float>(tickArea.getHeight()) / 2);
				juce::Path tick;
				tick.startNewSubPath(c.x - 4.0f, c.y + .5f);
				tick.lineTo(c.x - 1.5f, c.y + 3.0f);
				tick.lineTo(c.x + 4.0f, c.y - 3.5f);
				_g.strokePath(tick, juce::PathStrokeType(1.6f));
			}
			if(_item.subMenu)
			{
				const auto c = r.removeFromRight(8).toFloat().getCentre();
				juce::Path arrow;
				arrow.startNewSubPath(c.x - 2.0f, c.y - 4.0f);
				arrow.lineTo(c.x + 2.0f, c.y);
				arrow.lineTo(c.x - 2.0f, c.y + 4.0f);
				_g.strokePath(arrow, juce::PathStrokeType(1.5f));
			}
			_g.setFont(note ? font(m_fonts.mono, 11) : getPopupMenuFont());
			_g.drawText(_item.text, r, juce::Justification::centredLeft, true);
			if(_item.shortcutKeyDescription.isNotEmpty())
			{
				_g.setColour(ink.withMultipliedAlpha(.75f));
				_g.setFont(font(m_fonts.mono, 11));
				_g.drawText(keyText(_item.shortcutKeyDescription), r, juce::Justification::centredRight, false);
			}
		}

		void drawPopupMenuSectionHeaderWithOptions(juce::Graphics& _g, const juce::Rectangle<int>& _area, const juce::String& _name,
			const juce::PopupMenu::Options&) override
		{
			_g.setColour(m_ink.withAlpha(.6f));
			_g.setFont(font(m_fonts.mono, 10).withExtraKerningFactor(.06f));
			_g.drawText(_name.toUpperCase(), _area.withTrimmedLeft(g_side + 10).withTrimmedBottom(3), juce::Justification::bottomLeft, true);
		}

		// JUCE's "ctrl + shift + S" as the page writes it: "Ctrl+Shift+S". The editor's own keys ("Ctrl +") stay as they are.
		static juce::String keyText(const juce::String& _key)
		{
			juce::StringArray parts;
			for(auto rest = _key.trim(); rest.isNotEmpty(); rest = rest.fromFirstOccurrenceOf(" + ", false, false))
			{
				const auto p = rest.upToFirstOccurrenceOf(" + ", false, false);
				parts.add(p.substring(0, 1).toUpperCase() + p.substring(1));
			}
			return parts.joinIntoString("+");
		}

		// ---- the app's own message boxes and file windows ----

		// a window with a frame of its own (the file window): the same line as a menu's, its plate is the page's
		void drawResizableWindowBorder(juce::Graphics& _g, const int _width, const int _height, const juce::BorderSize<int>& _border, juce::ResizableWindow&) override
		{
			if(_border.isEmpty())
				return;
			_g.setColour(m_ink);
			_g.drawRect(0, 0, _width, _height, 1);
		}

		juce::Font getAlertWindowTitleFont() override { return font(m_fonts.strong, 18); }
		juce::Font getAlertWindowMessageFont() override { return font(m_fonts.text, 15); }
		juce::Font getAlertWindowFont() override { return font(m_fonts.text, 14); }
		juce::Font getTextButtonFont(juce::TextButton&, int) override { return font(m_fonts.strong, 14).withExtraKerningFactor(.04f); }

		void drawButtonBackground(juce::Graphics& _g, juce::Button& _button, const juce::Colour& _colour, const bool _over, const bool _down) override
		{
			const auto r = _button.getLocalBounds().toFloat();
			_g.setColour(_down ? _colour.darker(.3f) : _over ? _colour.brighter(.15f) : _colour);
			_g.fillRoundedRectangle(r, 3.0f);
			_g.setColour(juce::Colours::black.withAlpha(.35f));
			_g.fillRect(r.getX() + 2, r.getBottom() - 2, r.getWidth() - 4, 2.0f);
		}

		// JUCE's own writes the size and the date in dark grey on any ground
		void drawFileBrowserRow(juce::Graphics& _g, const int _width, const int _height, const juce::File&, const juce::String& _name, juce::Image*,
			const juce::String& _size, const juce::String& _time, const bool _directory, const bool _selected, int, juce::DirectoryContentsDisplayComponent&) override
		{
			if(_selected)
				_g.fillAll(m_ink);
			const auto ink = _selected ? m_plate : m_ink;
			auto r = juce::Rectangle<int>(_width, _height).reduced(6, 0);
			if(const auto* icon = _directory ? getDefaultFolderImage() : getDefaultDocumentFileImage())
				icon->drawWithin(_g, r.removeFromLeft(20).toFloat().reduced(1.0f, 3.0f), juce::RectanglePlacement::centred | juce::RectanglePlacement::onlyReduceInSize, 1.0f);
			r.removeFromLeft(6);
			if(_width > 450 && !_directory)
			{
				_g.setColour(ink.withAlpha(.75f));
				_g.setFont(font(m_fonts.mono, 11));
				_g.drawText(_time, r.removeFromRight(130), juce::Justification::centredRight, true);
				_g.drawText(_size, r.removeFromRight(80), juce::Justification::centredRight, true);
				r.removeFromRight(8);
			}
			_g.setColour(ink);
			_g.setFont(font(m_fonts.text, 14));
			_g.drawText(_name, r, juce::Justification::centredLeft, true);
		}

	private:
		// JUCE keeps the menu's border only above and below its rows: they get the whole width and keep it free themselves.
		static constexpr int g_side = 5;

		// Where the words start. A submenu (it has no target component) keeps a column for its ticks, so its rows stay in line.
		static int left(const juce::PopupMenu::Options& _options, const bool _ticked) { return _ticked || !_options.getTargetComponent() ? 26 : 10; }

		// The width of the title this menu hangs on, 0 when it does not: another menu, or it opened upwards or was moved to fit the screen.
		int titleOver(const int _width, const int _height, const juce::PopupMenu::Options& _options) const
		{
			if(!dynamic_cast<juce::MenuBarComponent*>(_options.getTargetComponent()))
				return 0;
			const auto title = _options.getTargetScreenArea();
			for(const auto& w : m_windows)
				if(w != nullptr && w->getWidth() == _width && w->getHeight() == _height)
					if(const auto at = w->getScreenBounds(); std::abs(at.getX() - title.getX()) <= 1 && std::abs(at.getY() - title.getBottom()) <= 1)
						return std::min(title.getWidth(), _width);
			return 0;
		}

		static juce::Font font(const juce::Typeface::Ptr& _face, const float _px)
		{
			return (_face ? juce::Font(_face) : juce::Font()).withPointHeight(_px);
		}
		static float width(const juce::Font& _font, const juce::String& _text) { return _font.getStringWidthFloat(_text); }

		Fonts m_fonts;
		bool m_dark = false;
		juce::Colour m_plate, m_ink;
		std::vector<juce::WeakReference<juce_Component>> m_windows;	// the open menus
	};
}

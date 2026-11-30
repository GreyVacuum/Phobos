// Creates the page controls, runs the page state machine and wraps the vanilla
// Game Controls dialog proc.

#include <Phobos.h>

#include <CCFileClass.h>
#include <CCINIClass.h>
#include <GameOptionsClass.h>
#include <SessionClass.h>
#include <ThemeClass.h>
#include <Unsorted.h>

#include <Utilities/GeneralUtils.h>
#include <Utilities/Debug.h>
#include <Utilities/Macro.h>

#include <CommCtrl.h>

#include <algorithm>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <string>
#include <utility>
#include <vector>

#include "UserSettingsDialog.Internal.h"

#include "UserSettingsDialog.h"

namespace UserSettingsDialog
{

	namespace Detail
	{
		// Accepts a plain decimal integer and nothing else. Used to decide whether
		// an Edit field may be applied to a live numeric key; a half typed value
		// such as "1e" or "" must never overwrite the setting.
		bool ParseStrictInt(const std::string& text, int& value)
		{
			if (text.empty())
				return false;

			const char* pText = text.c_str();
			char* pEnd = nullptr;
			const long parsed = std::strtol(pText, &pEnd, 10);

			if (pEnd == pText || *pEnd != '\0'
				|| parsed < INT_MIN || parsed > INT_MAX)
				return false;

			value = static_cast<int>(parsed);
			return true;
		}

		void SetControlText(HWND hControl, const wchar_t* pText)
		{
			// 0x4B2 is the dialog control's "set display text" message. Unlike
			// WM_SETTEXT it accepts an already resolved string instead of treating
			// it as a CSF key.
			if (hControl && pText)
				::SendMessageW(hControl, 0x4B2, 0, reinterpret_cast<LPARAM>(pText));
		}

		// Reads a control's text without a fixed size limit. Filling a 512 character
		// buffer and writing the result back would silently cut a longer value.
		std::wstring GetControlText(HWND hControl)
		{
			const int length = ::GetWindowTextLengthW(hControl);
			std::wstring text(static_cast<size_t>(std::max(0, length)) + 1, L'\0');

			const int copied = ::GetWindowTextW(hControl, &text[0], static_cast<int>(text.size()));
			text.resize(static_cast<size_t>(std::max(0, copied)));
			return text;
		}

		void UpdateScale(HWND hDlg)
		{
			RECT rect { 0, 0, 4, 4 };
			::MapDialogRect(hDlg, &rect);
			ScaleX = rect.right / 4.0;
			ScaleY = rect.bottom / 4.0;
		}

		HWND CreateDialogControl(HWND hDlg, LPCWSTR pClass, DWORD style,
			int x, int y, int w, int h, int id, int heightInDlu = -1)
		{
			const int createHeight = heightInDlu >= 0 ? heightInDlu : h;

			HWND hControl = ::CreateWindowExW(0, pClass, L"", style,
				DluX(x), DluY(y), DluW(x, w), DluH(y, createHeight), hDlg,
				reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);

			if (hControl)
			{
				const HFONT hFont = reinterpret_cast<HFONT>(::SendMessageW(hDlg, WM_GETFONT, 0, 0));

				if (hFont)
					::SendMessageW(hControl, WM_SETFONT, reinterpret_cast<WPARAM>(hFont), TRUE);

				OurWindows.push_back(hControl);
			}

			return hControl;
		}

		void ShowControl(Control& control, bool show)
		{
			const int cmd = show ? SW_SHOW : SW_HIDE;

			if (control.Label && ::IsWindow(control.Label))
				::ShowWindow(control.Label, cmd);

			if (control.Input && ::IsWindow(control.Input))
				::ShowWindow(control.Input, cmd);

			if (control.Value && ::IsWindow(control.Value))
				::ShowWindow(control.Value, cmd);
		}

		// Reads the value a control currently shows. Controls that only draw
		// something (headers, labels, dividers, buttons, panels) have no value and
		// return false, which makes a condition on them count as satisfied.
		bool TryGetControlValue(const Control& control, int& value)
		{
			if (!control.Input || !::IsWindow(control.Input))
				return false;

			switch (control.Type)
			{
			case ControlType::Checkbox:
				value = ::SendMessageW(control.Input, BM_GETCHECK, 0, 0) == BST_CHECKED ? 1 : 0;
				return true;

			case ControlType::Slider:
				value = static_cast<int>(::SendMessageW(control.Input, TBM_GETPOS, 0, 0));
				return true;

			case ControlType::ComboBox:
			case ControlType::ListBox:
			{
				const int position = static_cast<int>(::SendMessageW(control.Input, TBM_GETPOS, 0, 0));

				if (position < 0 || position >= static_cast<int>(control.Options.size()))
					return false;

				value = control.Options[position].first;
				return true;
			}

			case ControlType::Edit:
			{
				const std::string text = Narrow(GetControlText(control.Input).c_str());
				value = std::atoi(text.c_str());
				return true;
			}

			case ControlType::HotKey:
				value = static_cast<int>(LOWORD(::SendMessageW(control.Input, HKM_GETHOTKEY, 0, 0)));
				return true;

			default:
				return false;
			}
		}

		// A condition holds when every term holds. A term without an explicit value
		// means "not zero", so VisibleIf=SomeCheckbox stays the short form of
		// VisibleIf=SomeCheckbox=yes.
		bool EvaluateCondition(const Condition& condition)
		{
			if (condition.Empty())
				return true;

			for (const ConditionTerm& term : condition.Terms)
			{
				if (term.Index < 0 || term.Index >= static_cast<int>(Controls.size()))
					continue;

				int value = 0;

				if (!TryGetControlValue(Controls[term.Index], value))
					continue;

				bool holds = term.HasValue ? (value == term.Value) : (value != 0);

				if (term.Negate)
					holds = !holds;

				if (!holds)
					return false;
			}

			return true;
		}

		void SetControlEnabled(Control& control, bool enabled)
		{
			const BOOL state = enabled ? TRUE : FALSE;

			if (control.Label && ::IsWindow(control.Label))
				::EnableWindow(control.Label, state);

			if (control.Input && ::IsWindow(control.Input))
				::EnableWindow(control.Input, state);

			if (control.Value && ::IsWindow(control.Value))
				::EnableWindow(control.Value, state);

			if (control.Scroll && ::IsWindow(control.Scroll))
				::EnableWindow(control.Scroll, state);
		}

		void MoveWindowDlg(HWND hWnd, int x, int y, int w, int h, bool resize)
		{
			if (!hWnd)
				return;

			::SetWindowPos(hWnd, nullptr, DluX(x), DluY(y),
				resize ? DluW(x, w) : 0, resize ? DluH(y, h) : 0,
				SWP_NOZORDER | SWP_NOACTIVATE | (resize ? 0 : SWP_NOSIZE));
		}

		void MoveControl(Control& control, int baseX, int baseY)
		{
			if (control.Label)
			{
				MoveWindowDlg(control.Label, baseX + control.LabelRect.left, baseY + control.LabelRect.top,
					control.LabelRect.right - control.LabelRect.left, control.LabelRect.bottom - control.LabelRect.top, true);
			}

			if (control.Input)
			{
				MoveWindowDlg(control.Input, baseX + control.InputRect.left, baseY + control.InputRect.top,
					control.InputRect.right - control.InputRect.left, control.InputRect.bottom - control.InputRect.top,
					true);
			}

			if (control.Value)
			{
				MoveWindowDlg(control.Value, baseX + control.ValueRect.left, baseY + control.ValueRect.top,
					control.ValueRect.right - control.ValueRect.left, control.ValueRect.bottom - control.ValueRect.top, true);
			}
		}

		void SetValueText(Control& control, const wchar_t* pText)
		{
			if (!control.Value)
				return;

			if (!pText)
				pText = L"";

			wcsncpy_s(control.ValueText, _countof(control.ValueText), pText, _TRUNCATE);
			SetControlText(control.Value, control.ValueText);
		}

		// A format is used only when it contains exactly one %d and every other
		// percent sign is written as %%. Anything else would reach swprintf with
		// an argument list that does not match the format string.
		bool IsSafeValueFormat(const std::wstring& format)
		{
			int conversions = 0;

			for (size_t i = 0; i < format.size(); ++i)
			{
				if (format[i] != L'%')
					continue;

				if (i + 1 >= format.size())
					return false;

				if (format[i + 1] == L'%')
				{
					++i;
					continue;
				}

				if (format[i + 1] != L'd' || ++conversions > 1)
					return false;

				++i;
			}

			return conversions == 1;
		}

		void UpdateSliderText(Control& control, int value)
		{
			const wchar_t* pFormat = L"%d";

			if (!control.ValueFormat.empty() && IsSafeValueFormat(control.ValueFormat))
				pFormat = control.ValueFormat.c_str();

			wchar_t number[64] = {};
			swprintf_s(number, _countof(number), pFormat, value);

			if (control.Suffix.empty())
				wcsncpy_s(control.ValueText, _countof(control.ValueText), number, _TRUNCATE);
			else
				swprintf_s(control.ValueText, _countof(control.ValueText), L"%s%s",
					number, control.Suffix.c_str());

			SetControlText(control.Value, control.ValueText);
		}

		void UpdateChoiceText(Control& control, int index)
		{
			if (!control.Value)
				return;

			if (index >= 0 && index < static_cast<int>(control.Options.size()))
				SetValueText(control, control.Options[index].second.c_str());
			else
				SetValueText(control, L"");
		}

		void UpdateScrollBar(Control& panel)
		{
			panel.ContentHeight = 0;

			const int panelIndex = static_cast<int>(&panel - Controls.data());

			for (const Control& child : Controls)
			{
				if (child.ParentIndex != panelIndex)
					continue;

				panel.ContentHeight = std::max(panel.ContentHeight, child.Y + child.H);
			}

			const int maxScroll = std::max(0, panel.ContentHeight - panel.H);

			if (panel.ScrollOffset > maxScroll)
				panel.ScrollOffset = maxScroll;

			if (panel.ScrollOffset < 0)
				panel.ScrollOffset = 0;

			SCROLLINFO info {};
			info.cbSize = sizeof(info);
			info.fMask = SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL;
			info.nMin = 0;
			info.nMax = std::max(0, panel.ContentHeight - 1);
			info.nPage = static_cast<UINT>(std::max(0, panel.H));
			info.nPos = panel.ScrollOffset;
			::SetScrollInfo(panel.Scroll, SB_CTL, &info, TRUE);
		}

		// moveChildren is false while a child is being dragged: relocating every
		// child on each scroll notification would fight the trackbar's own mouse
		// capture. Visibility and enabled state are still updated.
		void LayoutPanelChildren(Control& panel, bool moveChildren = true)
		{
			const int panelIndex = static_cast<int>(&panel - Controls.data());

			for (Control& child : Controls)
			{
				if (child.ParentIndex != panelIndex)
					continue;

				const int relativeY = child.Y - panel.ScrollOffset;
				// Only fully visible children are shown; a partially scrolled item would
				// otherwise draw outside the panel and overlap the page content above it.
				const bool visible = EvaluateCondition(child.VisibleCondition)
					&& relativeY >= 0 && relativeY + child.H <= panel.H;

				ShowControl(child, visible);
				SetControlEnabled(child, EvaluateCondition(child.EnableCondition));

				if (visible && moveChildren)
					MoveControl(child, panel.X + child.X, panel.Y + relativeY);
			}
		}

		void ScrollPanelBy(Control& panel, int delta)
		{
			const int maxScroll = std::max(0, panel.ContentHeight - panel.H);
			int offset = panel.ScrollOffset + delta;

			if (offset < 0)
				offset = 0;
			else if (offset > maxScroll)
				offset = maxScroll;

			panel.ScrollOffset = offset;
			UpdateScrollBar(panel);
			LayoutPanelChildren(panel);
		}

		// Applies the VisibleIf / EnableIf conditions to the page. Panel children are
		// handled by LayoutPanelChildren so they stay clipped to the panel viewport.
		// relocatePanels is false while the player drags a control, so the page is
		// not rearranged under the pointer on every scroll notification.
		void RefreshVisibility(bool relocatePanels = true)
		{
			// Only meaningful while the page is on screen. While it is hidden the
			// controls must stay hidden no matter what the conditions say.
			if (!PageActive)
				return;

			for (size_t i = 0; i < Controls.size(); ++i)
			{
				Control& control = Controls[i];

				if (control.Type == ControlType::ScrollPanel || control.ParentIndex >= 0)
					continue;

				// While dragging, only controls whose state depends on a condition
				// can change. Skipping the rest keeps a scroll notification cheap
				// even on a page with a hundred items.
				if (!relocatePanels
					&& control.VisibleCondition.Empty() && control.EnableCondition.Empty())
					continue;

				ShowControl(control, EvaluateCondition(control.VisibleCondition));
				SetControlEnabled(control, EvaluateCondition(control.EnableCondition));
			}

			for (size_t i = 0; i < Controls.size(); ++i)
			{
				Control& panel = Controls[i];

				if (panel.Type != ControlType::ScrollPanel)
					continue;

				const bool show = EvaluateCondition(panel.VisibleCondition);

				if (panel.Scroll && ::IsWindow(panel.Scroll))
				{
					::ShowWindow(panel.Scroll, show ? SW_SHOW : SW_HIDE);
					::EnableWindow(panel.Scroll, EvaluateCondition(panel.EnableCondition) ? TRUE : FALSE);
				}

				if (show)
				{
					LayoutPanelChildren(panel, relocatePanels);
					continue;
				}

				for (Control& child : Controls)
				{
					if (child.ParentIndex == static_cast<int>(i))
						ShowControl(child, false);
				}
			}
		}

		void ShowPageContent(bool show)
		{
			const int cmd = show ? SW_SHOW : SW_HIDE;
			::ShowWindow(PageTitle, cmd);
			::ShowWindow(HintLabel, cmd);

			for (Control& control : Controls)
			{
				if (control.Type == ControlType::ScrollPanel)
					continue;

				if (!control.Parent.empty())
				{
					if (!show)
						ShowControl(control, false);

					continue;
				}

				ShowControl(control, show);
			}

			// Panels are laid out last so their children get the final position.
			for (Control& control : Controls)
			{
				if (control.Type != ControlType::ScrollPanel)
					continue;

				::ShowWindow(control.Scroll, cmd);

				if (show)
				{
					UpdateScrollBar(control);
					LayoutPanelChildren(control);
				}
				else
				{
					for (Control& child : Controls)
					{
						if (child.ParentIndex == static_cast<int>(&control - Controls.data()))
							ShowControl(child, false);
					}
				}
			}
		}

		void RefreshStates()
		{
			SuppressNotifications = true;

			for (Control& control : Controls)
			{
				if (IsResolutionChoice(control))
				{
					if (!control.Input || !::IsWindow(control.Input))
						continue;

					if (control.HasSyntheticOption && !control.Options.empty())
					{
						control.Options.pop_back();
						control.HasSyntheticOption = false;
					}

					const int width = CCINIClass::INI_RA2MD.ReadInteger("Video", "ScreenWidth",
						GameOptionsClass::Instance.ScreenWidth);
					const int height = CCINIClass::INI_RA2MD.ReadInteger("Video", "ScreenHeight",
						GameOptionsClass::Instance.ScreenHeight);
					const int value = EncodeResolution(width, height);

					int selected = -1;

					for (size_t i = 0; i < control.Options.size(); ++i)
					{
						if (control.Options[i].first == value)
						{
							selected = static_cast<int>(i);
							break;
						}
					}

					if (selected < 0)
					{
						AddResolutionOption(control.Options, width, height);
						control.HasSyntheticOption = true;
						selected = static_cast<int>(control.Options.size()) - 1;
					}

					const int count = static_cast<int>(control.Options.size());
					::SendMessageW(control.Input, TBM_SETRANGE, TRUE, MAKELONG(0, count > 0 ? count - 1 : 0));
					::SendMessageW(control.Input, TBM_SETPOS, TRUE, selected < 0 ? 0 : selected);
					UpdateChoiceText(control, selected);
					continue;
				}

				if (!control.Input || !::IsWindow(control.Input))
					continue;

				// A display only checkbox has no key to read, but its Default still
				// decides the starting state used by VisibleIf / EnableIf.
				if (control.Type == ControlType::Checkbox
					&& (control.Key.empty() || control.Section.empty()))
				{
					::SendMessageW(control.Input, BM_SETCHECK,
						ParseBoolDefault(control.DefaultValue) ? BST_CHECKED : BST_UNCHECKED, 0);
					continue;
				}

				if (control.Key.empty() || control.Section.empty())
					continue;

				switch (control.Type)
				{
				case ControlType::Checkbox:
					::SendMessageW(control.Input, BM_SETCHECK,
						ReadBoolKey(control) ? BST_CHECKED : BST_UNCHECKED, 0);
					break;

				case ControlType::Slider:
				{
					int value = ReadIntKey(control);

					if (value < control.Min)
						value = control.Min;
					else if (value > control.Max)
						value = control.Max;

					::SendMessageW(control.Input, TBM_SETRANGE, TRUE, MAKELONG(control.Min, control.Max));
					::SendMessageW(control.Input, TBM_SETPOS, TRUE, value);

					if (control.Step > 0)
					{
						::SendMessageW(control.Input, TBM_SETLINESIZE, 0, control.Step);
						::SendMessageW(control.Input, TBM_SETPAGESIZE, 0, control.Step);
					}

					UpdateSliderText(control, value);
					break;
				}

				case ControlType::ComboBox:
				case ControlType::ListBox:
				{
					// Drop the entry added for an unknown value last time, so a value
					// changed outside this page does not leave a growing option list.
					if (control.HasSyntheticOption && !control.Options.empty())
					{
						control.Options.pop_back();
						control.HasSyntheticOption = false;
					}

					const int value = ReadIntKey(control);
					int selected = -1;

					for (size_t i = 0; i < control.Options.size(); ++i)
					{
						if (control.Options[i].first == value)
						{
							selected = static_cast<int>(i);
							break;
						}
					}

					// Snapping an unknown stored value to the first entry would
					// silently rewrite the configuration on the first click. Keep
					// the real value selectable instead and say so in the log.
					if (selected < 0)
					{
						wchar_t label[32] = {};
						swprintf(label, 32, L"%d", value);

						control.Options.emplace_back(value, label);
						control.HasSyntheticOption = true;
						selected = static_cast<int>(control.Options.size()) - 1;

						Debug::Log("UserSettings: item \"%s\" has value %d for %s.%s, which is not "
							"listed in Options. It was added as a selectable entry.\n",
							control.Name.c_str(), value, control.Section.c_str(), control.Key.c_str());
					}

					const int count = static_cast<int>(control.Options.size());
					::SendMessageW(control.Input, TBM_SETRANGE, TRUE, MAKELONG(0, count > 0 ? count - 1 : 0));
					::SendMessageW(control.Input, TBM_SETPOS, TRUE, selected);
					UpdateChoiceText(control, selected);
					break;
				}

				case ControlType::Edit:
				{
					const std::wstring text = Widen(ReadStringKey(control));
					::SetWindowTextW(control.Input, text.c_str());
					break;
				}

				case ControlType::HotKey:
				{
					const int value = ReadIntKey(control);
					const WORD hotkey = MAKEWORD(static_cast<BYTE>(value & 0xFF),
						static_cast<BYTE>((value >> 8) & 0xFF));
					::SendMessageW(control.Input, HKM_SETHOTKEY, hotkey, 0);
					break;
				}

				default:
					break;
				}
			}

			SuppressNotifications = false;
			RefreshVisibility();
		}

		// Resolves the tooltip text once and registers it with the shared tooltip
		// window. Called after the skin pass, together with the captions.
		void RefreshTooltips()
		{
			if (!ToolTipWindow || !CurrentDialog)
				return;

			for (Control& control : Controls)
			{
				const wchar_t* pText = ResolveText(control.TooltipKey, control.TooltipFallback);

				if (!pText || !pText[0])
					continue;

				wcsncpy_s(control.TooltipText, _countof(control.TooltipText), pText, _TRUNCATE);

				HWND hTarget = control.Input ? control.Input : control.Label;

				if (!hTarget || !::IsWindow(hTarget))
					continue;

				TOOLINFOW info = {};
				info.cbSize = sizeof(info);
				info.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
				info.hwnd = CurrentDialog;
				info.uId = reinterpret_cast<UINT_PTR>(hTarget);
				info.lpszText = control.TooltipText;
				::SendMessageW(ToolTipWindow, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&info));
			}
		}

		void ApplyTexts()
		{
			SetControlText(EntryButton, ResolveText(EntryKey, EntryFallback));
			SetControlText(PageTitle, ResolveText(TitleKey, TitleFallback));
			SetControlText(HintLabel, ResolveText(HintKey, HintFallback));

			// The entry button lives on the vanilla page and is not part of Items,
			// so it gets its own tooltip registration.
			if (ToolTipWindow && EntryButton && ::IsWindow(EntryButton))
			{
				const wchar_t* pText = ResolveText(EntryTooltipKey, EntryTooltipFallback);

				if (pText && pText[0])
				{
					wcsncpy_s(EntryTooltipText, _countof(EntryTooltipText), pText, _TRUNCATE);

					TOOLINFOW info = {};
					info.cbSize = sizeof(info);
					info.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
					info.hwnd = CurrentDialog;
					info.uId = reinterpret_cast<UINT_PTR>(EntryButton);
					info.lpszText = EntryTooltipText;
					::SendMessageW(ToolTipWindow, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&info));
				}
			}

			RefreshTooltips();

			for (Control& control : Controls)
			{
				switch (control.Type)
				{
				case ControlType::Checkbox:
					// A checkbox is a button window; its caption lives on the button itself.
					SetControlText(control.Input, ResolveText(control.TextKey, control.TextFallback));
					break;

				case ControlType::Button:
					SetControlText(control.Input, ResolveText(control.TextKey, control.TextFallback));
					break;

				case ControlType::Header:
				case ControlType::Label:
					SetControlText(control.Input, ResolveText(control.TextKey, control.TextFallback));
					break;

				case ControlType::Slider:
					SetControlText(control.Label, ResolveText(control.TextKey, control.TextFallback));
					break;

				case ControlType::ComboBox:
				case ControlType::ListBox:
					SetControlText(control.Label, ResolveText(control.TextKey, control.TextFallback));
					break;

				case ControlType::Edit:
				case ControlType::HotKey:
					SetControlText(control.Label, ResolveText(control.TextKey, control.TextFallback));
					break;

				default:
					break;
				}
			}
		}


		// Height used when an item does not declare H. Chosen per type so a
		// checkbox row is not as tall as a button.
		int DefaultHeightForType(ControlType type)
		{
			switch (type)
			{
			case ControlType::Checkbox:    return 14;
			case ControlType::Header:      return 14;
			case ControlType::Label:       return 12;
			case ControlType::Button:      return 23;
			case ControlType::Slider:      return 14;
			case ControlType::ComboBox:    return 14;
			case ControlType::ListBox:     return 14;
			case ControlType::Edit:        return 16;
			case ControlType::HotKey:      return 16;
			case ControlType::Divider:     return 8;
			case ControlType::ScrollPanel: return 120;
			default:                       return 12;
			}
		}

		// Author friendly layout. An item that omits X, Y or W inherits a sensible
		// value instead of landing on the same fixed coordinate as every other
		// item, so a page can be written as a bare list of captions and keys.
		// Explicitly declared coordinates always win and push the cursor down.
		void ApplyAutoLayout()
		{
			if (!AutoLayout)
				return;

			int rootCursor = PageTop;

			for (Control& control : Controls)
			{
				if (control.ParentIndex >= 0)
					continue;

				if (control.HText.empty())
					control.H = DefaultHeightForType(control.Type);

				if (control.XText.empty())
					control.X = PageLeft;

				if (control.WText.empty())
					control.W = std::max(40, PageDlgW - PageLeft - PageRight);

				if (control.YText.empty())
				{
					control.Y = rootCursor;
					rootCursor += control.H + RowSpacing;
				}
				else if (control.Y + control.H + RowSpacing > rootCursor)
				{
					rootCursor = control.Y + control.H + RowSpacing;
				}
			}

			// Panel children stack inside their panel, leaving room for the bar.
			for (Control& panel : Controls)
			{
				if (panel.Type != ControlType::ScrollPanel)
					continue;

				const int panelIndex = static_cast<int>(&panel - Controls.data());
				const int innerLeft = 4;
				const int innerRight = 18;
				int innerCursor = innerLeft;

				for (Control& child : Controls)
				{
					if (child.ParentIndex != panelIndex)
						continue;

					if (child.HText.empty())
						child.H = DefaultHeightForType(child.Type);

					if (child.XText.empty())
						child.X = innerLeft;

					if (child.WText.empty())
						child.W = std::max(40, panel.W - innerLeft - innerRight);

					if (child.YText.empty())
					{
						child.Y = innerCursor;
						innerCursor += child.H + RowSpacing;
					}
					else if (child.Y + child.H + RowSpacing > innerCursor)
					{
						innerCursor = child.Y + child.H + RowSpacing;
					}
				}
			}
		}

		void CreateControlWindows(HWND hDlg)
		{
			// Resolve $DlgW$ / $Other.X$ style expressions first, so auto layout
			// works with the final sizes rather than the raw text.
			for (Control& control : Controls)
				ResolveLayout(control);

			ApplyAutoLayout();

			for (size_t i = 0; i < Controls.size(); ++i)
			{
				Control& control = Controls[i];
				control.Id = ID_ControlBase + static_cast<int>(i) * IdsPerControl;

				if (control.Indent > 0)
					control.X += control.Indent;

				const int originX = ControlOriginX(control);
				const int originY = ControlOriginY(control);

				switch (control.Type)
				{
				case ControlType::Divider:
					control.InputRect = { 0, 0, control.W, control.H };
					control.Input = CreateDialogControl(hDlg, L"Static", StyleStatic | 0x10 /* SS_ETCHEDHORZ */,
						originX + control.X, originY + control.Y, control.W, control.H, control.Id);
					break;

				case ControlType::Checkbox:
					control.InputRect = { 0, 0, control.W, control.H };
					control.Input = CreateDialogControl(hDlg, L"Button", StyleCheckbox,
						originX + control.X, originY + control.Y, control.W, control.H, control.Id);
					break;

				case ControlType::Header:
				case ControlType::Label:
					control.InputRect = { 0, 0, control.W, control.H };
					control.Input = CreateDialogControl(hDlg, L"Static", StyleStatic,
						originX + control.X, originY + control.Y, control.W, control.H, control.Id);
					break;

				case ControlType::Button:
					control.InputRect = { 0, 0, control.W, control.H };
					control.Input = CreateDialogControl(hDlg, L"Button", StyleOwnerdrawButton,
						originX + control.X, originY + control.Y, control.W, control.H, control.Id);
					break;

				case ControlType::Slider:
				{
					const int labelWidth = control.W * 34 / 100;
					const int valueWidth = 40;
					int inputWidth = control.W - labelWidth - valueWidth - 8;

					if (inputWidth < 40)
						inputWidth = 40;

					control.LabelRect = { 0, 0, labelWidth, control.H };
					control.InputRect = { labelWidth + 4, 1, labelWidth + 4 + inputWidth, 14 };
					control.ValueRect = { control.W - valueWidth, 0, control.W, control.H };

					control.Label = CreateDialogControl(hDlg, L"Static", StyleStatic,
						originX + control.X + control.LabelRect.left, originY + control.Y + control.LabelRect.top,
						labelWidth, control.H, control.Id + 1);

					control.Input = CreateDialogControl(hDlg, L"msctls_trackbar32", StyleTrackbar,
						originX + control.X + control.InputRect.left, originY + control.Y + control.InputRect.top,
						inputWidth, 13, control.Id);

					control.Value = CreateDialogControl(hDlg, L"Static", StyleStatic,
						originX + control.X + control.ValueRect.left, originY + control.Y + control.ValueRect.top,
						valueWidth, control.H, control.Id + 2);
					break;
				}

				case ControlType::ComboBox:
				case ControlType::ListBox:
				{
					// The vanilla UI has no usable combo box or list box artwork, so
					// choices are presented with the native trackbar plus a text label
					// that shows the currently selected option.
					const int labelWidth = control.W * 34 / 100;
					const int valueWidth = 64;
					int inputWidth = control.W - labelWidth - valueWidth - 8;

					if (inputWidth < 40)
						inputWidth = 40;

					control.LabelRect = { 0, 0, labelWidth, control.H };
					control.InputRect = { labelWidth + 4, 1, labelWidth + 4 + inputWidth, 14 };
					control.ValueRect = { control.W - valueWidth, 0, control.W, control.H };

					control.Label = CreateDialogControl(hDlg, L"Static", StyleStatic,
						originX + control.X + control.LabelRect.left, originY + control.Y + control.LabelRect.top,
						labelWidth, control.H, control.Id + 1);

					control.Input = CreateDialogControl(hDlg, L"msctls_trackbar32", StyleTrackbar,
						originX + control.X + control.InputRect.left, originY + control.Y + control.InputRect.top,
						inputWidth, 13, control.Id);

					control.Value = CreateDialogControl(hDlg, L"Static", StyleStatic,
						originX + control.X + control.ValueRect.left, originY + control.Y + control.ValueRect.top,
						valueWidth, control.H, control.Id + 2);
					break;
				}

				case ControlType::HotKey:
				{
					const int labelWidth = control.W * 45 / 100;
					const int inputWidth = control.W - labelWidth - 4;

					control.LabelRect = { 0, 0, labelWidth, control.H };
					control.InputRect = { labelWidth + 4, 0, labelWidth + 4 + inputWidth, control.H };

					control.Label = CreateDialogControl(hDlg, L"Static", StyleStatic,
						originX + control.X + control.LabelRect.left, originY + control.Y + control.LabelRect.top,
						labelWidth, control.H, control.Id + 1);

					control.Input = nullptr;
					control.Value = nullptr;
					break;
				}

				case ControlType::Edit:
				{
					const int labelWidth = control.W * 45 / 100;
					const int inputWidth = control.W - labelWidth - 4;

					control.LabelRect = { 0, 0, labelWidth, control.H };
					control.InputRect = { labelWidth + 4, 0, labelWidth + 4 + inputWidth, control.H };

					control.Label = CreateDialogControl(hDlg, L"Static", StyleStatic,
						originX + control.X + control.LabelRect.left, originY + control.Y + control.LabelRect.top,
						labelWidth, control.H, control.Id + 1);

					control.Input = nullptr;
					break;
				}

				case ControlType::ScrollPanel:
				{
					constexpr int scrollWidth = 16;
					control.ScrollRect = { control.W - scrollWidth, 0, scrollWidth, control.H };

					control.Scroll = CreateDialogControl(hDlg, L"ScrollBar", StyleVerticalScroll,
						originX + control.X + control.ScrollRect.left, originY + control.Y + control.ScrollRect.top,
						scrollWidth, control.H, control.Id + 2);

					control.Viewport.left = DluX(control.X);
					control.Viewport.top = DluY(control.Y);
					control.Viewport.right = DluX(control.X + control.W - scrollWidth - 2);
					control.Viewport.bottom = DluY(control.Y + control.H);
					break;
				}
				}
			}
		}

		bool GetControlRectInDlu(HWND hDlg, int id, RECT& rect)
		{
			HWND hWnd = ::GetDlgItem(hDlg, id);
			RECT windowRect {};

			if (!hWnd || !::GetWindowRect(hWnd, &windowRect))
				return false;

			POINT points[2] { { windowRect.left, windowRect.top }, { windowRect.right, windowRect.bottom } };
			::MapWindowPoints(HWND_DESKTOP, hDlg, points, 2);

			rect.left = static_cast<LONG>(points[0].x / ScaleX + 0.5);
			rect.top = static_cast<LONG>(points[0].y / ScaleY + 0.5);
			rect.right = static_cast<LONG>(points[1].x / ScaleX + 0.5);
			rect.bottom = static_cast<LONG>(points[1].y / ScaleY + 0.5);
			return true;
		}

		// Without explicit EntryX/Y/W/H the button is placed below the last vanilla
		// category button and takes its size, so it looks like part of the sidebar.
		void ResolveEntryRect(HWND hDlg, int& x, int& y, int& w, int& h)
		{
			if (x >= 0 && y >= 0 && w > 0 && h > 0)
				return;

			RECT lower {};
			bool found = false;

			for (int id : { 1324, 1325 })
			{
				RECT rect {};

				if (!GetControlRectInDlu(hDlg, id, rect))
					continue;

				if (!found || rect.bottom > lower.bottom)
				{
					lower = rect;
					found = true;
				}
			}

			if (!found)
			{
				if (x < 0) x = 425;
				if (y < 0) y = 176;
				if (w <= 0) w = 108;
				if (h <= 0) h = 23;
				return;
			}

			if (x < 0) x = lower.left;
			if (w <= 0) w = lower.right - lower.left;
			if (h <= 0) h = lower.bottom - lower.top;
			if (y < 0) y = lower.bottom + 4;
		}

		void ResolveEntryLayout(HWND hDlg, int& x, int& y, int& w, int& h)
		{
			x = EntryX;
			y = EntryY;
			w = EntryW;
			h = EntryH;

			int layoutValue = 0;

			if (EntryXText.find('$') != std::string::npos && EvaluateLayout(EntryXText, layoutValue))
				x = layoutValue;

			if (EntryYText.find('$') != std::string::npos && EvaluateLayout(EntryYText, layoutValue))
				y = layoutValue;

			if (EntryWText.find('$') != std::string::npos && EvaluateLayout(EntryWText, layoutValue))
				w = layoutValue;

			if (EntryHText.find('$') != std::string::npos && EvaluateLayout(EntryHText, layoutValue))
				h = layoutValue;

			ResolveEntryRect(hDlg, x, y, w, h);
		}

		void PositionEntryButton(HWND hDlg)
		{
			if (!EntryButton || !::IsWindow(EntryButton))
				return;

			int x = 0;
			int y = 0;
			int w = 0;
			int h = 0;
			ResolveEntryLayout(hDlg, x, y, w, h);
			MoveWindowDlg(EntryButton, x, y, w, h, true);
		}

		void CreateDeferredControls(HWND hDlg)
		{
			const HFONT hFont = reinterpret_cast<HFONT>(::SendMessageW(hDlg, WM_GETFONT, 0, 0));

			for (Control& control : Controls)
			{
				if (control.Type != ControlType::Edit && control.Type != ControlType::HotKey)
					continue;

				if (control.Input)
					continue;

				if (control.Type == ControlType::Edit)
				{
					const int originX = ControlOriginX(control);
					const int originY = ControlOriginY(control);
					control.Input = CreateDialogControl(hDlg, L"Edit", StyleEdit,
						originX + control.X + control.InputRect.left, originY + control.Y + control.InputRect.top,
						control.InputRect.right - control.InputRect.left, control.InputRect.bottom - control.InputRect.top, control.Id);
				}
				else
				{
					const int originX = ControlOriginX(control);
					const int originY = ControlOriginY(control);
					control.Input = CreateDialogControl(hDlg, L"msctls_hotkey32", StyleHotKey,
						originX + control.X + control.InputRect.left, originY + control.Y + control.InputRect.top,
						control.InputRect.right - control.InputRect.left, control.InputRect.bottom - control.InputRect.top, control.Id);
				}

				if (control.Input && hFont)
					::SendMessageW(control.Input, WM_SETFONT, reinterpret_cast<WPARAM>(hFont), TRUE);

				// The page starts hidden; ShowPageContent already ran before this.
				if (control.Input)
					::ShowWindow(control.Input, SW_HIDE);
			}
		}

		void CreateControls(HWND hDlg)
		{
			PageActive = false;
			SuppressNotifications = false;
			VanillaWindowsToRestore.clear();
			OurWindows.clear();
			CurrentDialog = hDlg;

			// Make sure the common control classes used by the page (trackbar,
			// hotkey, ...) are registered even if the game initialized only a subset.
			INITCOMMONCONTROLSEX controls = {};
			controls.dwSize = sizeof(controls);
			controls.dwICC = ICC_WIN95_CLASSES | ICC_BAR_CLASSES | ICC_HOTKEY_CLASS;
			::InitCommonControlsEx(&controls);

			// One tooltip window shared by every item on the page.
			ToolTipWindow = ::CreateWindowExW(0, TOOLTIPS_CLASSW, nullptr,
				WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
				CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
				hDlg, nullptr, nullptr, nullptr);

			if (ToolTipWindow)
			{
				// Lets a multi line tooltip ("line 1\nline 2") wrap instead of
				// running off the screen edge.
				::SendMessageW(ToolTipWindow, TTM_SETMAXTIPWIDTH, 0, 420);
			}

			UpdateScale(hDlg);
			LoadDefinitions();

			RECT clientRect = {};
			::GetClientRect(hDlg, &clientRect);

			if (ScaleX > 0.0 && ScaleY > 0.0)
			{
				const int dialogWidth = static_cast<int>(clientRect.right / ScaleX + 0.5);
				const int dialogHeight = static_cast<int>(clientRect.bottom / ScaleY + 0.5);

				if (dialogWidth > 0)
					PageDlgW = dialogWidth;

				if (dialogHeight > 0)
					PageDlgH = dialogHeight;
			}

			int entryX = 0;
			int entryY = 0;
			int entryW = 0;
			int entryH = 0;
			ResolveEntryLayout(hDlg, entryX, entryY, entryW, entryH);

			EntryButton = CreateDialogControl(hDlg, L"Button", StyleOwnerdrawButton,
				entryX, entryY, entryW, entryH, ID_EntryButton);

			// Title and hint default to the vanilla positions but can be moved with
			// the same $token$ syntax as any other item.
			auto resolveRect = [](const std::string& text, int& value)
			{
				int evaluated = 0;

				if (text.find('$') != std::string::npos && EvaluateLayout(text, evaluated))
					value = evaluated;
			};

			int titleX = TitleX;
			int titleY = TitleY;
			int titleW = TitleW;
			int titleH = TitleH;
			resolveRect(TitleXText, titleX);
			resolveRect(TitleYText, titleY);
			resolveRect(TitleWText, titleW);
			resolveRect(TitleHText, titleH);

			int hintX = HintX;
			int hintY = HintY;
			int hintW = HintW;
			int hintH = HintH;
			resolveRect(HintXText, hintX);
			resolveRect(HintYText, hintY);
			resolveRect(HintWText, hintW);
			resolveRect(HintHText, hintH);

			PageTitle = CreateDialogControl(hDlg, L"Static", StyleStatic,
				titleX, titleY, titleW, titleH, ID_Title);

			HintLabel = CreateDialogControl(hDlg, L"Static", StyleStatic,
				hintX, hintY, hintW, hintH, ID_Hint);

			CreateControlWindows(hDlg);
			ShowPageContent(false);
		}

		bool IsOurWindow(HWND hWnd)
		{
			return std::find(OurWindows.begin(), OurWindows.end(), hWnd) != OurWindows.end();
		}

		// The game picks between the standard dialog button artwork and a generic
		// gray surface with per dialog "dialog ID + control ID" whitelists. Our
		// controls are not part of those lists, so answer the whitelist checks for
		// them. Without this the entry button and Button controls are drawn as a
		// plain gray bar instead of the blue vanilla button.
		bool ShouldUseStandardButtonArt(HWND hParent, HWND hButton)
		{
			if (!hParent || !CurrentDialog || hParent != CurrentDialog || !::IsWindow(CurrentDialog))
				return false;

			if (!hButton || !::IsWindow(hButton) || !IsOurWindow(hButton))
				return false;

			// BS_TYPEMASK, not the raw low bits: only an owner-draw button is
			// skinned by the artwork path this hook is answering for.
			return (::GetWindowLongA(hButton, GWL_STYLE) & BS_TYPEMASK) == BS_OWNERDRAW;
		}

		BOOL CALLBACK EnumHideVanillaControls(HWND hWnd, LPARAM)
		{
			if (IsOurWindow(hWnd))
				return TRUE;

			const int id = ::GetDlgCtrlID(hWnd);

			// Keep the category navigation and the Back button usable.
			if (id == 1670 || id == 1324 || id == 1325)
				return TRUE;

			const bool visible = ::IsWindowVisible(hWnd) != FALSE;
			VanillaWindowsToRestore.push_back({ hWnd, visible });

			if (visible)
				::ShowWindow(hWnd, SW_HIDE);

			return TRUE;
		}

		void EnterPage(HWND hDlg)
		{
			if (PageActive)
				return;

			PageActive = true;
			VanillaWindowsToRestore.clear();
			::EnumChildWindows(hDlg, EnumHideVanillaControls, 0);
			ShowPageContent(true);
			RefreshStates();
		}

		// Flushes values that are still in an input control (the edit field and the
		// hotkey field) before the page is left, so the final text is never lost if
		// the control did not receive a focus change.
		void CommitPendingInput()
		{
			for (Control& control : Controls)
			{
				if (control.Key.empty() || control.Section.empty()
					|| !control.Input || !::IsWindow(control.Input))
					continue;

				switch (control.Type)
				{
				case ControlType::Edit:
				{
					const std::string value = Narrow(GetControlText(control.Input).c_str());
					CCINIClass::INI_RA2MD.WriteString(control.Section.c_str(), control.Key.c_str(), value.c_str());
					break;
				}

				case ControlType::HotKey:
				{
					const WORD hotkey = LOWORD(::SendMessageW(control.Input, HKM_GETHOTKEY, 0, 0));
					CCINIClass::INI_RA2MD.WriteInteger(control.Section.c_str(), control.Key.c_str(), hotkey, false);
					break;
				}

				default:
					break;
				}
			}
		}

		void LeavePage()
		{
			if (!PageActive)
				return;

			CommitPendingInput();
			PageActive = false;
			ShowPageContent(false);

			for (const WindowToRestore& window : VanillaWindowsToRestore)
			{
				if (window.Visible && ::IsWindow(window.Handle))
					::ShowWindow(window.Handle, SW_SHOW);
			}

			VanillaWindowsToRestore.clear();
			SaveToINI();
		}

		void PersistBool(Control& control, bool value)
		{
			// Invert=yes describes a key that stores the opposite of the checkbox,
			// for example DisableSomething=yes.
			const bool stored = control.Invert > 0 ? !value : value;
			CCINIClass::INI_RA2MD.WriteBool(control.Section.c_str(), control.Key.c_str(), stored);
			ApplyLiveBool(control, value);
			SaveToINI();
		}

		void PersistInt(Control& control, int value)
		{
			if (IsResolutionChoice(control))
			{
				Debug::Log("UserSettings: internal error, Resolution \"%s\" reached PersistInt "
					"and was discarded.\n", control.Name.c_str());
				return;
			}

			WriteIntKey(control, value);
			ApplyLiveInt(control, value);
			SaveToINI();
		}

		void ResetToDefaults()
		{
			for (Control& control : Controls)
			{
				if (IsResolutionChoice(control))
				{
					// Only the INI pair is written. Rebuilding the display surfaces
					// requires an engine routine whose signature is not verified
					// here, and changing ScreenWidth/ScreenHeight in the live options
					// object without rebuilding them would leave the engine drawing
					// at the old size. A saved value that is applied on the next
					// launch is the only outcome that is correct either way.
					const size_t separator = control.DefaultValue.find_first_of("xX");

					if (separator != std::string::npos)
					{
						const int width = std::atoi(control.DefaultValue.substr(0, separator).c_str());
						const int height = std::atoi(control.DefaultValue.substr(separator + 1).c_str());

						if (width > 0 && height > 0)
						{
							CCINIClass::INI_RA2MD.WriteInteger("Video", "ScreenWidth", width, false);
							CCINIClass::INI_RA2MD.WriteInteger("Video", "ScreenHeight", height, false);
						}
					}

					continue;
				}

				if (control.Key.empty() || control.Section.empty())
					continue;

				switch (control.Type)
				{
				case ControlType::Checkbox:
				{
					const bool value = ParseBoolDefault(control.DefaultValue);
					const bool stored = control.Invert > 0 ? !value : value;
					CCINIClass::INI_RA2MD.WriteBool(control.Section.c_str(), control.Key.c_str(), stored);
					ApplyLiveBool(control, value);
					break;
				}

				case ControlType::Slider:
				{
					// Without a Default the current value is kept: atoi("") is 0,
					// which would silently reset the slider to the bottom of its
					// range and write a value the player never chose.
					if (control.DefaultValue.empty())
						break;

					int value = std::atoi(control.DefaultValue.c_str());

					if (value < control.Min)
						value = control.Min;
					else if (value > control.Max)
						value = control.Max;

					WriteIntKey(control, value);
					ApplyLiveInt(control, value);
					break;
				}

				case ControlType::HotKey:
				{
					const int value = std::atoi(control.DefaultValue.c_str());
					WriteIntKey(control, value);
					ApplyLiveInt(control, value);
					break;
				}

				case ControlType::ComboBox:
				case ControlType::ListBox:
				{
					int value = 0;

					// No usable Default means "keep the current value" instead of
					// resetting a choice to whatever atoi("Auto") happens to return.
					if (!ResolveChoiceDefault(control, value))
						break;

					WriteIntKey(control, value);
					ApplyLiveInt(control, value);
					break;
				}

				case ControlType::Edit:
					CCINIClass::INI_RA2MD.WriteString(control.Section.c_str(), control.Key.c_str(),
						control.DefaultValue.c_str());
					break;

				default:
					break;
				}
			}

			SaveToINI();
			RefreshStates();
		}

		void HandleButtonAction(Control& control)
		{
			switch (control.Action)
			{
			case ButtonAction::ResetDefaults:
				ResetToDefaults();
				break;

			case ButtonAction::ClosePage:
				LeavePage();
				break;

			default:
				break;
			}
		}

		Control* FindControlByWindow(HWND hControl)
		{
			for (Control& control : Controls)
			{
				if (control.Input == hControl || control.Label == hControl)
					return &control;
			}

			return nullptr;
		}

		Control* FindSlider(HWND hSlider)
		{
			for (Control& control : Controls)
			{
				const bool isTrackbar = control.Type == ControlType::Slider
					|| control.Type == ControlType::ComboBox
					|| control.Type == ControlType::ListBox
					|| IsResolutionChoice(control);

				if (isTrackbar && control.Input == hSlider)
					return &control;
			}

			return nullptr;
		}

		Control* FindPanel(HWND hScroll)
		{
			for (Control& control : Controls)
			{
				if (control.Type == ControlType::ScrollPanel && control.Scroll == hScroll)
					return &control;
			}

			return nullptr;
		}

		Control* FindPanelAtCursor(HWND hDlg)
		{
			POINT cursor {};
			::GetCursorPos(&cursor);
			::ScreenToClient(hDlg, &cursor);

			for (Control& control : Controls)
			{
				if (control.Type != ControlType::ScrollPanel)
					continue;

				RECT rect = control.Viewport;

				if (::PtInRect(&rect, cursor))
					return &control;
			}

			return nullptr;
		}

		INT_PTR CALLBACK DialogProc(HWND hDlg, UINT uMsg, WPARAM wParam, LPARAM lParam)
		{
			using DialogProcType = INT_PTR(__stdcall*)(HWND, UINT, WPARAM, LPARAM);
			static const DialogProcType OriginalDialogProc = reinterpret_cast<DialogProcType>(0x4E1FE0);

			switch (uMsg)
			{
			case WM_INITDIALOG:
			{
				if (!IsPageEnabled())
					return OriginalDialogProc(hDlg, uMsg, wParam, lParam);

				CreateControls(hDlg);

				const INT_PTR result = OriginalDialogProc(hDlg, uMsg, wParam, lParam);

				// Created after the skin pass so it keeps the native edit behaviour.
				CreateDeferredControls(hDlg);

				// The vanilla proc has skinned the child controls by now, so the labels
				// and the custom text message are usable.
				ApplyTexts();
				RefreshStates();
				return result;
			}

			case WM_CTLCOLOREDIT:
			case WM_CTLCOLORSTATIC:
			{
				// The text fields are painted by the game skin with a white font on a
				// light background, which made their content unreadable. Use the dialog
				// colours (yellow on black) for our edit and hotkey fields instead.
				HWND hControl = reinterpret_cast<HWND>(lParam);

				for (const Control& control : Controls)
				{
					if (control.Input != hControl)
						continue;

					if (control.Type != ControlType::Edit && control.Type != ControlType::HotKey)
						break;

					const HDC hdc = reinterpret_cast<HDC>(wParam);
					::SetTextColor(hdc, RGB(255, 255, 64));
					::SetBkColor(hdc, RGB(0, 0, 0));

					if (!InputBackgroundBrush)
						InputBackgroundBrush = ::CreateSolidBrush(RGB(0, 0, 0));

					return reinterpret_cast<INT_PTR>(InputBackgroundBrush);
				}

				break;
			}

			case WM_DESTROY:
				if (PageActive)
				{
					CommitPendingInput();
					SaveToINI();
				}

				if (ToolTipWindow)
				{
					::DestroyWindow(ToolTipWindow);
					ToolTipWindow = nullptr;
				}

				if (InputBackgroundBrush)
				{
					::DeleteObject(InputBackgroundBrush);
					InputBackgroundBrush = nullptr;
				}

				Controls.clear();
				OurWindows.clear();
				VanillaWindowsToRestore.clear();
				EntryButton = nullptr;
				PageTitle = nullptr;
				HintLabel = nullptr;
				CurrentDialog = nullptr;
				PageActive = false;
				break;

			case WM_COMMAND:
			{
				const int id = LOWORD(wParam);
				const int notification = HIWORD(wParam);

				if (id == ID_EntryButton && (notification == BN_CLICKED || notification == STN_CLICKED))
				{
					if (PageActive)
						LeavePage();
					else
						EnterPage(hDlg);

					return FALSE;
				}

				if (PageActive)
				{
					// Let the vanilla page switches (Sound / Keyboard) work, but drop this
					// page first so its controls do not overlap the next page.
					if (id == 1324 || id == 1325)
					{
						LeavePage();
						break;
					}

					if (id == 1670) // Back: return to the game options page, do not close.
					{
						LeavePage();
						return FALSE;
					}

					// Match by window handle instead of by control ID so vanilla controls
					// that happen to use a nearby ID are never treated as ours.
					HWND hControl = reinterpret_cast<HWND>(lParam);
					Control* pControl = (hControl && IsOurWindow(hControl))
						? FindControlByWindow(hControl) : nullptr;

					if (pControl && SuppressNotifications)
						return FALSE;

					if (pControl)
					{
						Control& control = *pControl;

						switch (control.Type)
						{
						case ControlType::Checkbox:
						{
							// A checkbox without a key is display only, but it can still
							// drive VisibleIf / EnableIf conditions, so the page has to be
							// refreshed either way.
							if (control.Section.empty() || control.Key.empty())
							{
								RefreshVisibility();
								return FALSE;
							}

							// The game's checkbox skin sends WM_COMMAND with the new check
							// state in HIWORD(wParam), not BN_CLICKED. Read the authoritative
							// state with BM_GETCHECK instead of relying on the notification.
							const bool checked = ::SendMessageW(control.Input, BM_GETCHECK, 0, 0) == BST_CHECKED;
							PersistBool(control, checked);

							// Items gated by VisibleIf have to follow the new state.
							RefreshVisibility();
							return FALSE;
						}

						case ControlType::Button:
							if (notification == STN_CLICKED || notification == BN_CLICKED)
							{
								HandleButtonAction(control);
								return FALSE;
							}

							break;

						case ControlType::Edit:
							// Persist when the field loses focus instead of on every
							// keystroke, so the INI is not rewritten while typing.
							// An Edit without a key is display only; writing it would
							// create an entry under an empty section name.
							if (control.Section.empty() || control.Key.empty())
								break;

							if (notification == EN_KILLFOCUS && !SuppressNotifications)
							{
								const std::string value = Narrow(GetControlText(control.Input).c_str());
								CCINIClass::INI_RA2MD.WriteString(control.Section.c_str(), control.Key.c_str(),
									value.c_str());

								// A numeric field bound to a live Phobos key has to be
								// applied as a number, otherwise the page would show a
								// changed value that the game keeps ignoring until the
								// next launch.
								int numericValue = 0;

								if (ParseStrictInt(value, numericValue)
									&& HasLiveNumericKey(control.Section, control.Key))
									ApplyLiveInt(control, numericValue);

								SaveToINI();
								RefreshVisibility();
								return FALSE;
							}

							break;

						case ControlType::HotKey:
							if (control.Section.empty() || control.Key.empty())
								break;

							if (notification == EN_KILLFOCUS && !SuppressNotifications)
							{
								const WORD hotkey = LOWORD(::SendMessageW(control.Input, HKM_GETHOTKEY, 0, 0));
								PersistInt(control, static_cast<int>(hotkey));
								RefreshVisibility();
								return FALSE;
							}

							break;

						default:
							break;
						}
					}
				}

				break;
			}

			case WM_HSCROLL:
			{
				if (PageActive && !SuppressNotifications)
				{
					Control* pControl = FindSlider(reinterpret_cast<HWND>(lParam));

					if (pControl)
					{
						const int position = static_cast<int>(::SendMessageW(pControl->Input, TBM_GETPOS, 0, 0));

						if (pControl->Type != ControlType::Slider)
						{
							if (position < 0 || position >= static_cast<int>(pControl->Options.size()))
								return FALSE;

							UpdateChoiceText(*pControl, position);

							const int value = pControl->Options[position].first;

							if (!IsResolutionChoice(*pControl)
								&& (pControl->Section.empty() || pControl->Key.empty()))
								return FALSE;

							if (IsResolutionChoice(*pControl))
							{
								const int width = (value >> 16) & 0xFFFF;
								const int height = value & 0xFFFF;

								// See ResetToDefaults: the pair is saved to RA2MD.INI and
								// applied on the next launch. Changing the live options
								// object without rebuilding the display surfaces is worse
								// than not changing it at all.
								CCINIClass::INI_RA2MD.WriteInteger("Video", "ScreenWidth", width, false);
								CCINIClass::INI_RA2MD.WriteInteger("Video", "ScreenHeight", height, false);
								ScheduleSettingsSave();
							}
							else
							{
								ApplyLiveInt(*pControl, value);
								WriteIntKey(*pControl, value);
								ScheduleSettingsSave();
							}

							// A choice control can drive VisibleIf / EnableIf too.
							RefreshVisibility(false);
							return FALSE;
						}

						if (pControl->Section.empty() || pControl->Key.empty())
							return FALSE;

						int value = position;

						if (value < pControl->Min)
							value = pControl->Min;
						else if (value > pControl->Max)
							value = pControl->Max;

						// Snap to Step so dragging and keyboard scrolling land on the
						// declared values instead of every intermediate position.
						// The top of the range stays reachable: with Min=0, Max=100 and
						// Step=30 a pure modulo snap would stop at 90 and the maximum
						// could never be selected.
						if (pControl->Step > 0)
						{
							const int offset = value - pControl->Min;
							const int span = pControl->Max - pControl->Min;
							value = (offset >= span)
								? pControl->Max
								: pControl->Min + offset - offset % pControl->Step;

							if (value != position)
								::SendMessageW(pControl->Input, TBM_SETPOS, TRUE, value);
						}

						UpdateSliderText(*pControl, value);
						ApplyLiveInt(*pControl, value);
						WriteIntKey(*pControl, value);
						ScheduleSettingsSave();

						// Sliders are condition sources as well. Panel children are
						// not relocated here so the drag keeps its mouse capture.
						RefreshVisibility(false);
						return FALSE;
					}
				}

				break;
			}

			case WM_TIMER:
				if (wParam == Timer_SettingsSave)
				{
					SaveToINI();
					return TRUE;
				}

				break;

			case WM_VSCROLL:
			{
				if (PageActive)
				{
					Control* pPanel = FindPanel(reinterpret_cast<HWND>(lParam));

					if (pPanel)
					{
						const int maxScroll = std::max(0, pPanel->ContentHeight - pPanel->H);
						int offset = pPanel->ScrollOffset;

						switch (LOWORD(wParam))
						{
						case SB_LINEUP:
							offset -= 14;
							break;

						case SB_LINEDOWN:
							offset += 14;
							break;

						case SB_PAGEUP:
							offset -= pPanel->H;
							break;

						case SB_PAGEDOWN:
							offset += pPanel->H;
							break;

						case SB_THUMBTRACK:
						case SB_THUMBPOSITION:
							offset = HIWORD(wParam);
							break;

						case SB_TOP:
							offset = 0;
							break;

						case SB_BOTTOM:
							offset = maxScroll;
							break;

						default:
							return FALSE;
						}

						if (offset < 0)
							offset = 0;
						else if (offset > maxScroll)
							offset = maxScroll;

						pPanel->ScrollOffset = offset;
						UpdateScrollBar(*pPanel);
						LayoutPanelChildren(*pPanel);
						return FALSE;
					}
				}

				break;
			}

			case WM_MOUSEWHEEL:
			{
				if (PageActive)
				{
					Control* pPanel = FindPanelAtCursor(hDlg);

					if (pPanel)
					{
						const int delta = static_cast<short>(HIWORD(wParam));
						ScrollPanelBy(*pPanel, delta > 0 ? -42 : 42);
						return TRUE;
					}
				}

				break;
			}

			default:
				break;
			}

			return OriginalDialogProc(hDlg, uMsg, wParam, lParam);
		}
	}
}

namespace UserSettingsDialog
{
	INT_PTR CALLBACK DialogProc(HWND hDlg, UINT uMsg, WPARAM wParam, LPARAM lParam)
	{
		return Detail::DialogProc(hDlg, uMsg, wParam, lParam);
	}

	bool ShouldUseStandardButtonArt(HWND hParent, HWND hButton)
	{
		return Detail::ShouldUseStandardButtonArt(hParent, hButton);
	}
}

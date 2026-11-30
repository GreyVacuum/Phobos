// Parses the [UserSettings] section of uimd.ini into the internal control list
// and owns the state shared by the other translation units of this feature.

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

namespace UserSettingsDialog
{

	namespace Detail
	{
		std::vector<Control> Controls;
		std::vector<HWND> OurWindows;
		std::vector<WindowToRestore> VanillaWindowsToRestore;
		HBRUSH InputBackgroundBrush = nullptr;

		// Upper bound for Items, from [UserSettings] MaxControls.
		int MaxControls = DefaultMaxControls;

		HWND EntryButton = nullptr;
		HWND PageTitle = nullptr;
		HWND HintLabel = nullptr;
		HWND CurrentDialog = nullptr;
		HWND ToolTipWindow = nullptr;

		std::string TitleKey;
		std::wstring TitleFallback = L"More Settings";
		std::string HintKey;
		std::wstring HintFallback = L"Changes are saved to RA2MD.INI immediately.";
		std::string EntryKey;
		std::wstring EntryFallback = L"Phobos";

		std::string EntryTooltipKey;
		std::wstring EntryTooltipFallback;
		wchar_t EntryTooltipText[512] = {};

		int EntryX = -1;
		int EntryY = -1;
		int EntryW = -1;
		int EntryH = -1;

		std::string EntryXText;
		std::string EntryYText;
		std::string EntryWText;
		std::string EntryHText;

		// Page title and hint geometry. The defaults match the vanilla page.
		int TitleX = 12;
		int TitleY = 16;
		int TitleW = 300;
		int TitleH = 14;
		std::string TitleXText;
		std::string TitleYText;
		std::string TitleWText;
		std::string TitleHText;

		int HintX = 12;
		int HintY = 296;
		int HintW = 400;
		int HintH = 12;
		std::string HintXText;
		std::string HintYText;
		std::string HintWText;
		std::string HintHText;

		bool VerboseLog = false;

		bool AutoLayout = true;
		int PageLeft = 12;
		int PageTop = 52;
		int PageRight = 12;
		int RowSpacing = 4;

		// Dialog client size in dialog units, used by $DlgW$ / $DlgH$ tokens.
		int PageDlgW = 533;
		int PageDlgH = 369;

		double ScaleX = 1.0;
		double ScaleY = 1.0;

		bool PageActive = false;
		bool SuppressNotifications = false;

		std::wstring Widen(const std::string& text)
		{
			if (text.empty())
				return std::wstring();

			const int length = ::MultiByteToWideChar(CP_ACP, 0, text.c_str(), -1, nullptr, 0);

			if (length <= 1)
				return std::wstring();

			std::vector<wchar_t> buffer(static_cast<size_t>(length));
			::MultiByteToWideChar(CP_ACP, 0, text.c_str(), -1, buffer.data(), length);
			return std::wstring(buffer.data());
		}

		std::string Narrow(const wchar_t* text)
		{
			if (!text || !text[0])
				return std::string();

			const int length = ::WideCharToMultiByte(CP_ACP, 0, text, -1, nullptr, 0, nullptr, nullptr);

			if (length <= 1)
				return std::string();

			std::vector<char> buffer(static_cast<size_t>(length));
			::WideCharToMultiByte(CP_ACP, 0, text, -1, buffer.data(), length, nullptr, nullptr);
			return std::string(buffer.data());
		}

		bool ParseBoolDefault(const std::string& value)
		{
			if (value.empty())
				return false;

			return !_stricmp(value.c_str(), "yes")
				|| !_stricmp(value.c_str(), "true")
				|| std::atoi(value.c_str()) != 0;
		}

		bool LooksLikeCsfKey(const std::string& text)
		{
			return !_strnicmp(text.c_str(), "GUI:", 4)
				|| !_strnicmp(text.c_str(), "TXT_", 4)
				|| !_strnicmp(text.c_str(), "MSG:", 4);
		}

		// "GUI:Key|Fallback" -> CSF key with English fallback, "Plain text" -> literal.
		void ParseText(const std::string& raw, std::string& key, std::wstring& fallback)
		{
			const size_t separator = raw.find('|');

			if (separator == std::string::npos)
			{
				if (LooksLikeCsfKey(raw))
				{
					key = raw;
					fallback = Widen(raw);
				}
				else
				{
					key.clear();
					fallback = Widen(raw);
				}

				return;
			}

			key = raw.substr(0, separator);
			fallback = Widen(raw.substr(separator + 1));
		}

		const wchar_t* ResolveText(const std::string& key, const std::wstring& fallback)
		{
			const wchar_t* pDefault = fallback.empty() ? L"" : fallback.c_str();

			if (key.empty())
				return pDefault;

			return GeneralUtils::LoadStringUnlessMissing(key.c_str(), pDefault);
		}

		std::string Trim(const std::string& value)
		{
			size_t first = value.find_first_not_of(" \t\r\n");

			if (first == std::string::npos)
				return std::string();

			size_t last = value.find_last_not_of(" \t\r\n");
			return value.substr(first, last - first + 1);
		}

		int ParseInteger(const std::string& text, int defaultValue)
		{
			if (text.empty() || text.find('$') != std::string::npos)
				return defaultValue;

			const char* start = text.c_str();
			char* end = nullptr;
			const long value = std::strtol(start, &end, 10);

			while (end && (*end == ' ' || *end == '\t'))
				++end;

			if (end == start || !end || *end != '\0')
				return defaultValue;

			if (value < INT_MIN)
				return INT_MIN;

			if (value > INT_MAX)
				return INT_MAX;

			return static_cast<int>(value);
		}

		// Parses a VisibleIf / EnableIf expression into terms. Terms are joined by
		// '&' and must all hold. A term is "Name", "!Name" or "Name=Value", where
		// Value accepts yes/true/on, no/false/off or an integer.
		bool ParseConditionText(const std::string& raw, Condition& condition)
		{
			condition.Clear();

			size_t start = 0;

			for (;;)
			{
				const size_t separator = raw.find('&', start);
				const size_t length = (separator == std::string::npos)
					? std::string::npos : separator - start;
				const std::string piece = Trim(raw.substr(start, length));

				if (!piece.empty())
				{
					ConditionTerm term;
					std::string body = piece;

					if (body[0] == '!')
					{
						term.Negate = true;
						body = Trim(body.substr(1));
					}

					const size_t equals = body.find('=');

					if (equals != std::string::npos)
					{
						term.Name = Trim(body.substr(0, equals));
						const std::string value = Trim(body.substr(equals + 1));
						term.HasValue = true;

						if (!_stricmp(value.c_str(), "yes") || !_stricmp(value.c_str(), "true")
							|| !_stricmp(value.c_str(), "on"))
						{
							term.BoolValue = true;
							term.Value = 1;
						}
						else if (!_stricmp(value.c_str(), "no") || !_stricmp(value.c_str(), "false")
							|| !_stricmp(value.c_str(), "off"))
						{
							term.BoolValue = false;
							term.Value = 0;
						}
						else
						{
							term.Value = std::atoi(value.c_str());
							term.BoolValue = term.Value != 0;
						}
					}
					else
					{
						term.Name = body;
					}

					if (term.Name.empty())
						return false;

					condition.Terms.push_back(term);
				}

				if (separator == std::string::npos)
					break;

				start = separator + 1;
			}

			return !condition.Empty();
		}

		std::vector<std::string> SplitList(const char* value)
		{
			std::vector<std::string> result;

			if (!value)
				return result;

			std::string current;

			for (const char* p = value; *p; ++p)
			{
				if (*p == ',')
				{
					std::string item = Trim(current);

					if (!item.empty())
						result.push_back(item);

					current.clear();
				}
				else
				{
					current += *p;
				}
			}

			std::string item = Trim(current);

			if (!item.empty())
				result.push_back(item);

			return result;
		}

		std::string ItemKey(const std::string& item, const char* suffix)
		{
			std::string key = item;
			key += '.';
			key += suffix;
			return key;
		}

		std::string ReadItemString(const std::string& item, const char* suffix, const char* defaultValue)
		{
			// ReadString without a buffer returns the INI string verbatim, so long
			// values (layout expressions, option lists) are never truncated.
			const std::string key = ItemKey(item, suffix);
			const char* pValue = CCINIClass::INI_UIMD.ReadString(SchemaSection, key.c_str(), defaultValue);
			return pValue ? std::string(pValue) : std::string();
		}

		int ReadItemInt(const std::string& item, const char* suffix, int defaultValue)
		{
			const std::string key = ItemKey(item, suffix);
			return CCINIClass::INI_UIMD.ReadInteger(SchemaSection, key.c_str(), defaultValue);
		}

		ControlType ParseType(const std::string& type)
		{
			if (!_stricmp(type.c_str(), "Slider"))
				return ControlType::Slider;
			if (!_stricmp(type.c_str(), "Header"))
				return ControlType::Header;
			if (!_stricmp(type.c_str(), "Label"))
				return ControlType::Label;
			if (!_stricmp(type.c_str(), "Button"))
				return ControlType::Button;
			if (!_stricmp(type.c_str(), "ComboBox") || !_stricmp(type.c_str(), "Dropdown"))
				return ControlType::ComboBox;
			if (!_stricmp(type.c_str(), "ListBox") || !_stricmp(type.c_str(), "List"))
				return ControlType::ListBox;
			if (!_stricmp(type.c_str(), "Edit"))
				return ControlType::Edit;
			if (!_stricmp(type.c_str(), "HotKey") || !_stricmp(type.c_str(), "Hotkey"))
				return ControlType::HotKey;
			// Type=Resolution is the 0.5 spelling. It is a ComboBox with
			// Persist=Resolution; see LoadItemBlock.
			if (!_stricmp(type.c_str(), "Resolution") || !_stricmp(type.c_str(), "ResolutionList"))
				return ControlType::ComboBox;
			if (!_stricmp(type.c_str(), "ScrollPanel"))
				return ControlType::ScrollPanel;
			if (!_stricmp(type.c_str(), "Divider") || !_stricmp(type.c_str(), "Separator"))
				return ControlType::Divider;

			Debug::Log("UserSettings: unknown Type \"%s\" in [%s], using Checkbox.\n",
				type.c_str(), SchemaSection);

			return ControlType::Checkbox;
		}

		ButtonAction ParseAction(const std::string& action)
		{
			if (!_stricmp(action.c_str(), "ResetDefaults") || !_stricmp(action.c_str(), "Reset"))
				return ButtonAction::ResetDefaults;
			if (!_stricmp(action.c_str(), "Close") || !_stricmp(action.c_str(), "ClosePage"))
				return ButtonAction::ClosePage;

			return ButtonAction::None;
		}

		// "Off,On,Auto" -> 0,1,2. An entry may pin its own value with
		// "value|label"; the following entries continue from that value, so
		// "0|Off,On" and "Off,On" describe the same list.
		void ParseOptions(const std::string& raw, std::vector<std::pair<int, std::wstring>>& options)
		{
			options.clear();

			int nextValue = 0;

			for (const std::string& entry : SplitList(raw.c_str()))
			{
				const size_t separator = entry.find('|');

				if (separator == std::string::npos)
				{
					options.emplace_back(nextValue, Widen(entry));
					++nextValue;
					continue;
				}

				const int value = std::atoi(entry.substr(0, separator).c_str());
				std::string labelKey;
				std::wstring labelFallback;
				ParseText(entry.substr(separator + 1), labelKey, labelFallback);
				options.emplace_back(value, ResolveText(labelKey, labelFallback));
				nextValue = value + 1;
			}

			if (options.empty())
			{
				options.emplace_back(0, L"Off");
				options.emplace_back(1, L"On");
			}
		}

		// Options are (int value, label) pairs. A resolution entry packs width and
		// height into that value purely as a list key; it is never written to the
		// INI file, where Persist=Resolution stores the two numbers separately.
		int EncodeResolution(int width, int height)
		{
			return ((width & 0xFFFF) << 16) | (height & 0xFFFF);
		}

		void AddResolutionOption(std::vector<std::pair<int, std::wstring>>& options, int width, int height)
		{
			if (width <= 0 || height <= 0)
				return;

			const int value = EncodeResolution(width, height);

			for (const auto& option : options)
			{
				if (option.first == value)
					return;
			}

			wchar_t label[32] = {};
			swprintf(label, 32, L"%dx%d", width, height);
			options.emplace_back(value, label);
		}

		// "1024x768, 1280x720, ..." -> resolution list. An explicit list wins;
		// otherwise the modes reported by the display driver are used, which is the
		// same source the game's own display settings are built from.
		void ParseResolutionOptions(const std::string& raw, std::vector<std::pair<int, std::wstring>>& options)
		{
			options.clear();

			for (const std::string& entry : SplitList(raw.c_str()))
			{
				const size_t separator = entry.find_first_of("xX");

				if (separator == std::string::npos)
					continue;

				const int width = std::atoi(entry.substr(0, separator).c_str());
				const int height = std::atoi(entry.substr(separator + 1).c_str());
				AddResolutionOption(options, width, height);
			}

			if (!options.empty())
				return;

			DEVMODEW mode = {};
			mode.dmSize = sizeof(mode);

			for (DWORD index = 0; ::EnumDisplaySettingsW(nullptr, index, &mode); ++index)
			{
				const int width = static_cast<int>(mode.dmPelsWidth);
				const int height = static_cast<int>(mode.dmPelsHeight);

				// Smaller sizes are not usable by the game's UI.
				if (width < 640 || height < 480)
					continue;

				AddResolutionOption(options, width, height);
			}

			if (options.empty())
			{
				static const int FallbackModes[][2] = { { 640, 480 }, { 800, 600 }, { 1024, 768 } };

				for (const auto& fallback : FallbackModes)
					AddResolutionOption(options, fallback[0], fallback[1]);
			}

			// Driver enumeration is not ordered; sort by width then height.
			std::sort(options.begin(), options.end(),
				[](const std::pair<int, std::wstring>& left, const std::pair<int, std::wstring>& right)
			{
				const int leftWidth = (left.first >> 16) & 0xFFFF;
				const int rightWidth = (right.first >> 16) & 0xFFFF;

				if (leftWidth != rightWidth)
					return leftWidth < rightWidth;

				return (left.first & 0xFFFF) < (right.first & 0xFFFF);
			});
		}

		// Description of one uimd.ini [UserSettings] control entry.
		struct ControlDefinition
		{
			std::string Name;
			ControlType Type = ControlType::Checkbox;
			int X = 12;
			int Y = 52;
			int W = 128;
			int H = 12;

			// Raw X/Y/W/H text. When it contains $tokens$ it is evaluated at dialog
			// creation time (see ResolveLayout), so layouts can follow the dialog size
			// and the position of controls defined earlier in Items.
			std::string XText;
			std::string YText;
			std::string WText;
			std::string HText;
			std::string Text;
			std::string Csf;
			std::string Section;
			std::string Key;
			std::string Default;
			int Min = 0;
			int Max = 100;
			ButtonAction Action = ButtonAction::None;
			std::string Parent;
			std::string Options;
			ChoicePersist Persist = ChoicePersist::Value;
			std::string Tooltip;
			std::string TooltipCsf;
			std::string VisibleIf;
			std::string EnableIf;
			int Step = 0;
			std::string Format;
			std::string Suffix;
			int Indent = 0;

			// Numeric mapping. The Has* flags tell whether the key was present, so
			// an explicit Scale=1 can still override a binding default.
			bool HasScale = false;
			int Scale = 1;
			bool HasOffset = false;
			int Offset = 0;
			bool HasAsFloat = false;
			bool AsFloat = false;
			int Invert = -1;
		};

		std::string ReadPageString(const char* key, const char* defaultValue)
		{
			const char* pValue = CCINIClass::INI_UIMD.ReadString(SchemaSection, key, defaultValue);
			return pValue ? std::string(pValue) : std::string();
		}

		// The whole page is opt-in. Without [UserSettings] Enabled=yes the dialog
		// behaves exactly like the vanilla one.
		bool IsPageEnabled()
		{
			return CCINIClass::INI_UIMD.ReadBool(SchemaSection, "Enabled", false);
		}

		// A CSF key takes priority; the plain text is the fallback shown when the
		// key is missing. Text may still use the legacy "CSF|fallback" form when
		// no Csf key is given.
		void AssignText(const std::string& text, const std::string& csfKey,
			std::string& key, std::wstring& fallback)
		{
			key.clear();
			fallback.clear();

			if (!csfKey.empty())
			{
				key = csfKey;
				fallback = Widen(text);
				return;
			}

			if (text.empty())
				return;

			ParseText(text, key, fallback);
		}

		// Turns the two character sequence "\n" into a real line break, so a
		// multi line tooltip can be written on a single INI line.
		void ExpandNewlines(std::wstring& text)
		{
			if (text.find(L'\\') == std::wstring::npos)
				return;

			std::wstring expanded;
			expanded.reserve(text.size());

			for (size_t i = 0; i < text.size(); ++i)
			{
				if (text[i] == L'\\' && i + 1 < text.size() && text[i + 1] == L'n')
				{
					expanded.push_back(L'\n');
					++i;
					continue;
				}

				expanded.push_back(text[i]);
			}

			text.swap(expanded);
		}

		const char* ControlTypeName(ControlType type)
		{
			switch (type)
			{
			case ControlType::Checkbox:    return "Checkbox";
			case ControlType::Slider:      return "Slider";
			case ControlType::Header:      return "Header";
			case ControlType::Label:       return "Label";
			case ControlType::Button:      return "Button";
			case ControlType::ComboBox:    return "ComboBox";
			case ControlType::ListBox:     return "ListBox";
			case ControlType::Edit:        return "Edit";
			case ControlType::HotKey:      return "HotKey";
			case ControlType::ScrollPanel: return "ScrollPanel";
			case ControlType::Divider:     return "Divider";
			default:                       return "Unknown";
			}
		}

		// "ToolTipDescriptions" -> "Tool Tip Descriptions". Used as the caption of
		// an item that declares neither Text nor Csf, so a schema written without
		// any captions still shows readable labels instead of blank controls.
		std::wstring HumanizeName(const std::string& name)
		{
			std::wstring result;

			for (size_t i = 0; i < name.size(); ++i)
			{
				const char c = name[i];

				if (c == '_' || c == '.')
				{
					if (!result.empty() && result.back() != L' ')
						result.push_back(L' ');

					continue;
				}

				if (i > 0 && c >= 'A' && c <= 'Z')
				{
					const char previous = name[i - 1];

					if ((previous >= 'a' && previous <= 'z') || (previous >= '0' && previous <= '9'))
						result.push_back(L' ');
				}

				result.push_back(static_cast<wchar_t>(c));
			}

			return result;
		}

		// Controls that display a caption. Headers and labels are excluded because
		// they exist only to show text the author wrote.
		bool HasCaption(ControlType type)
		{
			switch (type)
			{
			case ControlType::Checkbox:
			case ControlType::Slider:
			case ControlType::Button:
			case ControlType::ComboBox:
			case ControlType::ListBox:
			case ControlType::Edit:
			case ControlType::HotKey:
				return true;

			default:
				return false;
			}
		}

		void AddControl(const ControlDefinition& definition)
		{
			if (definition.Name.empty())
			{
				Debug::Log("UserSettings: an item without a name in [%s] was ignored.\n", SchemaSection);
				return;
			}

			if (Controls.size() >= static_cast<size_t>(MaxControls))
			{
				// Reported only when it actually happens: a truncated Items list is
				// otherwise indistinguishable from a typo in a name.
				Debug::Log("UserSettings: [%s] lists more than MaxControls=%d items. \"%s\" and "
					"everything after it are ignored; raise MaxControls to use them.\n",
					SchemaSection, MaxControls, definition.Name.c_str());
				return;
			}

			for (const Control& existing : Controls)
			{
				if (!_stricmp(existing.Name.c_str(), definition.Name.c_str()))
				{
					Debug::Log("UserSettings: duplicate item name \"%s\" in [%s]; the second "
						"definition is ignored.\n", definition.Name.c_str(), SchemaSection);
					return;
				}
			}

			Control control;
			control.Name = definition.Name;
			control.Type = definition.Type;

			control.X = definition.X;
			control.Y = definition.Y;
			control.W = std::max(1, definition.W);
			control.H = std::max(1, definition.H);
			control.XText = definition.XText;
			control.YText = definition.YText;
			control.WText = definition.WText;
			control.HText = definition.HText;

			AssignText(definition.Text, definition.Csf, control.TextKey, control.TextFallback);

			if (control.TextKey.empty() && control.TextFallback.empty()
				&& !definition.Name.empty() && HasCaption(control.Type))
			{
				control.TextFallback = HumanizeName(definition.Name);
			}

			control.Section = definition.Section;
			control.Key = definition.Key;
			control.DefaultValue = definition.Default;
			control.Min = std::min(definition.Min, definition.Max);
			control.Max = std::max(definition.Min, definition.Max);
			control.Action = definition.Action;
			control.Parent = definition.Parent;
			control.VisibleIf = definition.VisibleIf;
			control.EnableIf = definition.EnableIf;
			control.Step = std::max(0, definition.Step);
			control.ValueFormat = Widen(definition.Format);
			control.Suffix = Widen(definition.Suffix);
			control.Indent = std::max(0, definition.Indent);
			control.Persist = definition.Persist;

			control.HasScale = definition.HasScale;
			control.Scale = definition.Scale > 0 ? definition.Scale : 1;
			control.HasOffset = definition.HasOffset;
			control.Offset = definition.Offset;
			control.HasAsFloat = definition.HasAsFloat;
			control.AsFloat = definition.AsFloat;
			control.Invert = definition.Invert;

			// Invert mirrors the control value around Min + Max. It only makes sense
			// for the two types whose range is declared by the item.
			if (control.Invert >= 0 && control.Type != ControlType::Checkbox
				&& control.Type != ControlType::Slider)
			{
				Debug::Log("UserSettings: item \"%s\" declares Invert but Type=%s cannot "
					"be inverted. The key is ignored.\n",
					control.Name.c_str(), ControlTypeName(control.Type));

				control.Invert = -1;
			}

			AssignText(definition.Tooltip, definition.TooltipCsf,
				control.TooltipKey, control.TooltipFallback);
			ExpandNewlines(control.TooltipFallback);

			// A malformed expression is reported and dropped here rather than
			// silently producing a control that can never be shown.
			if (!definition.VisibleIf.empty()
				&& !ParseConditionText(definition.VisibleIf, control.VisibleCondition))
			{
				Debug::Log("UserSettings: item \"%s\" has VisibleIf=\"%s\", which is not a "
					"valid condition. The condition is ignored.\n",
					control.Name.c_str(), definition.VisibleIf.c_str());
			}

			if (!definition.EnableIf.empty()
				&& !ParseConditionText(definition.EnableIf, control.EnableCondition))
			{
				Debug::Log("UserSettings: item \"%s\" has EnableIf=\"%s\", which is not a "
					"valid condition. The condition is ignored.\n",
					control.Name.c_str(), definition.EnableIf.c_str());
			}

			if (!control.Key.empty() && control.Section.empty())
				control.Section = "Phobos";

			if (control.Persist == ChoicePersist::Resolution)
				ParseResolutionOptions(definition.Options, control.Options);
			else if (control.Type == ControlType::ComboBox || control.Type == ControlType::ListBox)
				ParseOptions(definition.Options, control.Options);

			// A scroll panel can never be a child of another panel.
			if (control.Type == ControlType::ScrollPanel)
				control.Parent.clear();

			Controls.push_back(control);
		}

		int FindControlIndex(const std::string& name)
		{
			for (size_t i = 0; i < Controls.size(); ++i)
			{
				if (!_stricmp(name.c_str(), Controls[i].Name.c_str()))
					return static_cast<int>(i);
			}

			return -1;
		}

		void ResolveParentLinks()
		{
			for (size_t i = 0; i < Controls.size(); ++i)
			{
				Control& control = Controls[i];
				control.ParentIndex = -1;

				if (control.Parent.empty())
					continue;

				const int parentIndex = FindControlIndex(control.Parent);

				if (parentIndex < 0 || parentIndex == static_cast<int>(i)
					|| Controls[parentIndex].Type != ControlType::ScrollPanel)
				{
					// Invalid parent references are treated as root controls, but the
					// typo is reported so it can be fixed instead of silently ignored.
					Debug::Log("UserSettings: item \"%s\" has Parent=\"%s\", which is not a "
						"ScrollPanel defined before it. Treating it as a root control.\n",
						control.Name.c_str(), control.Parent.c_str());

					control.Parent.clear();
					continue;
				}

				control.ParentIndex = parentIndex;
			}
		}

		// Controls that expose a readable value and can therefore act as the
		// source of a condition. Headers, labels, dividers, buttons and panels
		// cannot.
		bool IsValueSource(const Control& control)
		{
			switch (control.Type)
			{
			case ControlType::Checkbox:
			case ControlType::Slider:
			case ControlType::ComboBox:
			case ControlType::ListBox:
			case ControlType::Edit:
			case ControlType::HotKey:
				return true;

			default:
				return false;
			}
		}

		// Resolves the item names of one condition. A missing name, a forward
		// reference or a control without a value drops the whole condition and is
		// reported, so a typo can never hide a control forever.
		void ResolveOneCondition(Condition& condition, size_t ownerIndex, const Control& owner,
			const std::string& raw, const char* keyName)
		{
			if (condition.Empty())
				return;

			for (ConditionTerm& term : condition.Terms)
			{
				const int index = FindControlIndex(term.Name);

				if (index < 0 || index >= static_cast<int>(ownerIndex) || !IsValueSource(Controls[index]))
				{
					Debug::Log("UserSettings: item \"%s\" has %s=\"%s\" but \"%s\" is not a "
						"value control defined before it. The condition is ignored.\n",
						owner.Name.c_str(), keyName, raw.c_str(), term.Name.c_str());

					condition.Clear();
					return;
				}

				term.Index = index;
			}
		}

		void ResolveConditionLinks()
		{
			for (size_t i = 0; i < Controls.size(); ++i)
			{
				Control& control = Controls[i];

				ResolveOneCondition(control.VisibleCondition, i, control, control.VisibleIf, "VisibleIf");
				ResolveOneCondition(control.EnableCondition, i, control, control.EnableIf, "EnableIf");
			}
		}

		// [UserSettings] Verbose=yes turns this on. It answers the usual "is this
		// key really used or silently ignored" question from debug.log instead of
		// from a debugger.
		void LogSchemaSummary()
		{
			if (!VerboseLog)
				return;

			Debug::Log("UserSettings: %u item(s) in [%s], MaxControls=%d.\n",
				static_cast<unsigned>(Controls.size()), SchemaSection, MaxControls);

			for (const Control& control : Controls)
			{
				const bool bound = !control.Key.empty() && !control.Section.empty();

				Debug::Log("UserSettings: item \"%s\" Type=%s%s, %s%s%s%s, range %d..%d, step %d, "
					"scale %d%s%s%s%s%s%s\n",
					control.Name.c_str(),
					ControlTypeName(control.Type),
					control.Persist == ChoicePersist::Resolution ? " (Persist=Resolution)" : "",
					bound ? "Section=" : "no Section/Key",
					bound ? control.Section.c_str() : "",
					bound ? " Key=" : "",
					bound ? control.Key.c_str() : "",
					control.Min, control.Max, control.Step,
					control.HasScale ? control.Scale : 1,
					control.HasOffset ? ", Offset" : "",
					control.HasAsFloat ? (control.AsFloat ? ", AsFloat" : ", AsFloat=no") : "",
					control.Invert >= 0 ? (control.Invert ? ", Invert" : ", Invert=no") : "",
					control.VisibleCondition.Empty() ? "" : ", VisibleIf",
					control.EnableCondition.Empty() ? "" : ", EnableIf");
			}
		}

		void LoadPageSettings()
		{
			MaxControls = std::max(1, std::min(1024,
				CCINIClass::INI_UIMD.ReadInteger(SchemaSection, "MaxControls", DefaultMaxControls)));

			VerboseLog = CCINIClass::INI_UIMD.ReadBool(SchemaSection, "Verbose", false);

			// Layout defaults used when an item omits its coordinates.
			AutoLayout = CCINIClass::INI_UIMD.ReadBool(SchemaSection, "AutoLayout", true);
			PageLeft = std::max(0, CCINIClass::INI_UIMD.ReadInteger(SchemaSection, "PageLeft", 12));
			PageTop = std::max(0, CCINIClass::INI_UIMD.ReadInteger(SchemaSection, "PageTop", 52));
			PageRight = std::max(0, CCINIClass::INI_UIMD.ReadInteger(SchemaSection, "PageRight", 12));
			RowSpacing = std::max(0, std::min(32,
				CCINIClass::INI_UIMD.ReadInteger(SchemaSection, "RowSpacing", 4)));

			AssignText(ReadPageString("Title", "User Settings"),
				ReadPageString("TitleCsf", ""), TitleKey, TitleFallback);

			AssignText(ReadPageString("Hint", "Changes are saved to RA2MD.INI immediately."),
				ReadPageString("HintCsf", ""), HintKey, HintFallback);

			AssignText(ReadPageString("EntryText", "Phobos"),
				ReadPageString("EntryTextCsf", ""), EntryKey, EntryFallback);

			AssignText(ReadPageString("EntryTooltip", ""),
				ReadPageString("EntryTooltipCsf", ""),
				EntryTooltipKey, EntryTooltipFallback);
			ExpandNewlines(EntryTooltipFallback);

			EntryXText = ReadPageString("EntryX", "");
			EntryYText = ReadPageString("EntryY", "");
			EntryWText = ReadPageString("EntryW", "");
			EntryHText = ReadPageString("EntryH", "");
			EntryX = EntryXText.empty() ? -1 : ParseInteger(EntryXText, -1);
			EntryY = EntryYText.empty() ? -1 : ParseInteger(EntryYText, -1);
			EntryW = EntryWText.empty() ? -1 : ParseInteger(EntryWText, -1);
			EntryH = EntryHText.empty() ? -1 : ParseInteger(EntryHText, -1);

			TitleXText = ReadPageString("TitleX", "");
			TitleYText = ReadPageString("TitleY", "");
			TitleWText = ReadPageString("TitleW", "");
			TitleHText = ReadPageString("TitleH", "");
			TitleX = TitleXText.empty() ? 12 : ParseInteger(TitleXText, 12);
			TitleY = TitleYText.empty() ? 16 : ParseInteger(TitleYText, 16);
			TitleW = TitleWText.empty() ? 300 : ParseInteger(TitleWText, 300);
			TitleH = TitleHText.empty() ? 14 : ParseInteger(TitleHText, 14);

			HintXText = ReadPageString("HintX", "");
			HintYText = ReadPageString("HintY", "");
			HintWText = ReadPageString("HintW", "");
			HintHText = ReadPageString("HintH", "");
			HintX = HintXText.empty() ? 12 : ParseInteger(HintXText, 12);
			HintY = HintYText.empty() ? 296 : ParseInteger(HintYText, 296);
			HintW = HintWText.empty() ? 400 : ParseInteger(HintWText, 400);
			HintH = HintHText.empty() ? 12 : ParseInteger(HintHText, 12);
		}

		// Keys that only mean something for a numeric slider. Reporting them for
		// other types keeps a typo from turning into a silently ignored setting,
		// which is the usual reason a configured value "does nothing".
		void WarnInapplicableKeys(const ControlDefinition& definition)
		{
			const ControlType type = definition.Type;

			if (type != ControlType::Slider && type != ControlType::ScrollPanel)
			{
				static const char* const NumericKeys[] =
				{
					"Min", "Max", "Step", "Format", "Suffix", "Scale", "Offset", "AsFloat", "Invert"
				};

				for (const char* key : NumericKeys)
				{
					if (ReadItemString(definition.Name, key, "").empty())
						continue;

					// A checkbox stores the opposite value when Invert=yes, so this
					// one is meaningful for it.
					if (type == ControlType::Checkbox && !_stricmp(key, "Invert"))
						continue;

					Debug::Log("UserSettings: item \"%s\" is a %s, so \"%s\" has no effect and "
						"is ignored.\n", definition.Name.c_str(), ControlTypeName(type), key);
				}
			}

			// A ComboBox with Persist=Resolution always writes the [Video] pair,
			// never a single key.
			if (definition.Persist == ChoicePersist::Resolution && !definition.Key.empty())
			{
				Debug::Log("UserSettings: item \"%s\" uses Persist=Resolution, which always "
					"writes [Video] ScreenWidth/ScreenHeight. Section and Key are ignored.\n",
					definition.Name.c_str());
			}
		}

		// Loads one <Name>.* block. Kept separate so Items= and the numbered
		// Item1..ItemN form share exactly the same parsing rules.
		void LoadItemBlock(const std::string& item)
		{
			ControlDefinition definition;
			definition.Name = item;

			// Empty default, so "X not declared" can be told apart from "X=12" and
			// auto layout only fills in the coordinates the author left out.
			definition.XText = ReadItemString(item, "X", "");
			definition.YText = ReadItemString(item, "Y", "");
			definition.WText = ReadItemString(item, "W", "");
			definition.HText = ReadItemString(item, "H", "");
			definition.X = ParseInteger(definition.XText, 12);
			definition.Y = ParseInteger(definition.YText, 52);
			definition.W = ParseInteger(definition.WText, 128);
			definition.H = ParseInteger(definition.HText, 12);

			definition.Text = ReadItemString(item, "Text", "");
			definition.Csf = ReadItemString(item, "Csf", "");

			// TextCsf mirrors the TitleCsf / HintCsf naming used at page level.
			if (definition.Csf.empty())
				definition.Csf = ReadItemString(item, "TextCsf", "");

			definition.Section = ReadItemString(item, "Section", "");
			definition.Key = ReadItemString(item, "Key", "");

			// Short form: Bind=Key (Phobos section) or Bind=Section.Key. Saves the
			// pair of lines a plain Phobos setting needs.
			if (definition.Key.empty())
			{
				const std::string bind = ReadItemString(item, "Bind", "");

				if (!bind.empty())
				{
					const size_t dot = bind.find('.');

					if (dot == std::string::npos)
					{
						definition.Key = bind;
					}
					else
					{
						definition.Section = Trim(bind.substr(0, dot));
						definition.Key = Trim(bind.substr(dot + 1));
					}
				}
			}

			const std::string typeText = ReadItemString(item, "Type", "");
			definition.Type = typeText.empty() ? ControlType::Checkbox : ParseType(typeText);

			// A Resolution is not a control type but a storage mode: a ComboBox
			// whose selection is written as the [Video] ScreenWidth / ScreenHeight
			// pair. Type=Resolution still works and means ComboBox + Persist.
			const std::string persistText = ReadItemString(item, "Persist", "");

			if (!persistText.empty())
			{
				if (!_stricmp(persistText.c_str(), "Resolution"))
					definition.Persist = ChoicePersist::Resolution;
				else if (!_stricmp(persistText.c_str(), "Value"))
					definition.Persist = ChoicePersist::Value;
				else
					Debug::Log("UserSettings: item \"%s\" has unknown Persist=\"%s\", using "
						"Value.\n", item.c_str(), persistText.c_str());
			}
			else if (!_stricmp(typeText.c_str(), "Resolution")
				|| !_stricmp(typeText.c_str(), "ResolutionList"))
			{
				definition.Persist = ChoicePersist::Resolution;

				if (VerboseLog)
					Debug::Log("UserSettings: item \"%s\" uses Type=Resolution. The type is "
						"deprecated; use Type=ComboBox + Persist=Resolution.\n", item.c_str());
			}

			if (definition.Persist != ChoicePersist::Value
				&& definition.Type != ControlType::ComboBox)
			{
				Debug::Log("UserSettings: item \"%s\" sets Persist=Resolution, which only "
					"applies to ComboBox. Ignored.\n", item.c_str());
				definition.Persist = ChoicePersist::Value;
			}

			// A control that binds nothing uses a [Phobos] key named after the
			// item, so "Items=Foo" alone already produces a working checkbox.
			// NoBind=yes keeps an item display only, for example a checkbox that
			// only drives a VisibleIf condition.
			if (definition.Key.empty()
				&& !ParseBoolDefault(ReadItemString(item, "NoBind", ""))
				&& definition.Persist == ChoicePersist::Value
				&& (definition.Type == ControlType::Checkbox
					|| definition.Type == ControlType::Slider
					|| definition.Type == ControlType::ComboBox
					|| definition.Type == ControlType::ListBox
					|| definition.Type == ControlType::Edit
					|| definition.Type == ControlType::HotKey))
			{
				definition.Key = item;
			}

			definition.Default = ReadItemString(item, "Default", "");
			definition.Min = ReadItemInt(item, "Min", 0);
			definition.Max = ReadItemInt(item, "Max", 100);
			definition.Action = ParseAction(ReadItemString(item, "Action", ""));
			definition.Parent = ReadItemString(item, "Parent", "");
			definition.Options = ReadItemString(item, "Options", "");
			definition.Tooltip = ReadItemString(item, "Tooltip", "");
			definition.TooltipCsf = ReadItemString(item, "TooltipCsf", "");
			definition.VisibleIf = ReadItemString(item, "VisibleIf", "");
			definition.EnableIf = ReadItemString(item, "EnableIf", "");
			definition.Step = ReadItemInt(item, "Step", 0);
			definition.Format = ReadItemString(item, "Format", "");
			definition.Suffix = ReadItemString(item, "Suffix", "");
			definition.Indent = ReadItemInt(item, "Indent", 0);

			// The Has* flags are only set when the key exists, so an item can
			// override a native binding default without having to know it.
			const std::string scaleText = ReadItemString(item, "Scale", "");
			const std::string offsetText = ReadItemString(item, "Offset", "");
			const std::string floatText = ReadItemString(item, "AsFloat", "");
			const std::string invertText = ReadItemString(item, "Invert", "");

			definition.HasScale = !scaleText.empty();
			definition.Scale = definition.HasScale ? ParseInteger(scaleText, 1) : 1;
			definition.HasOffset = !offsetText.empty();
			definition.Offset = definition.HasOffset ? ParseInteger(offsetText, 0) : 0;
			definition.HasAsFloat = !floatText.empty();
			definition.AsFloat = definition.HasAsFloat && ParseBoolDefault(floatText);
			definition.Invert = invertText.empty()
				? -1 : (ParseBoolDefault(invertText) ? 1 : 0);

			WarnInapplicableKeys(definition);

			AddControl(definition);
		}

		void LoadDefinitions()
		{
			LoadPageSettings();
			Controls.clear();
			Controls.reserve(static_cast<size_t>(MaxControls));

			const char* pItems = CCINIClass::INI_UIMD.ReadString(SchemaSection, "Items", "");
			std::vector<std::string> items = SplitList(pItems);

			// Alternative form: Item1=Name1, Item2=Name2, ... so a list does not
			// have to be repeated and extended on a single line. ItemCount limits
			// how far the scan goes when there are holes.
			if (items.empty())
			{
				const int declared = std::max(0, CCINIClass::INI_UIMD.ReadInteger(
					SchemaSection, "ItemCount", 0));
				const int limit = declared > 0 ? std::min(declared, MaxControls) : MaxControls;

				for (int i = 1; i <= limit; ++i)
				{
					char key[32] = {};
					_snprintf_s(key, _countof(key), _TRUNCATE, "Item%d", i);

					const char* pValue = CCINIClass::INI_UIMD.ReadString(SchemaSection, key, "");

					if (!pValue || !pValue[0])
					{
						// Without an explicit count a hole ends the list, otherwise
						// the scan continues to ItemCount.
						if (declared <= 0)
							break;

						continue;
					}

					const std::string name = Trim(pValue);

					if (!name.empty())
						items.push_back(name);
				}
			}

			for (const std::string& item : items)
				LoadItemBlock(item);

			ResolveParentLinks();
			ResolveConditionLinks();
			LogSchemaSummary();
		}
	}
}

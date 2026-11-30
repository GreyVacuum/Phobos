#pragma once
#include <Windows.h>

#include <string>
#include <utility>
#include <vector>

// Shared declarations for the [UserSettings] page implementation. The feature is
// split into four translation units:
//
//   UserSettingsDialog.Schema.cpp    parses uimd.ini and owns the shared state
//   UserSettingsDialog.Layout.cpp    evaluates $token$ layout expressions
//   UserSettingsDialog.Bindings.cpp  maps keys onto live engine variables
//   UserSettingsDialog.cpp           creates controls and runs the dialog
//
// Everything below lives in namespace Detail so it never shows up next to the
// two public entry points declared in UserSettingsDialog.h.
namespace UserSettingsDialog
{
	namespace Detail
	{
		constexpr const char* SchemaSection = "UserSettings";

		// Control IDs. The dialog units match the vanilla 533x369 Game Controls dialog.
		constexpr int ID_EntryButton = 1900;
		constexpr int ID_Title = 1901;
		constexpr int ID_Hint = 1902;
		constexpr int ID_ControlBase = 1910;
		constexpr int IdsPerControl = 3;
		constexpr int DefaultMaxControls = 128;
		constexpr UINT_PTR Timer_SettingsSave = 0x4D53;
		constexpr UINT SettingsSaveDelayMs = 250;

		constexpr DWORD StyleStatic = 0x50000200;
		constexpr DWORD StyleCheckbox = 0x50008003;
		constexpr DWORD StyleOwnerdrawButton = 0x5000000B;
		constexpr DWORD StyleTrackbar = 0x50000018;
		constexpr DWORD StyleEdit = 0x50000000 | 0x10000 | 0x80;   // child/visible/tabstop/autohscroll
		constexpr DWORD StyleHotKey = 0x50000000 | 0x10000;        // child/visible/tabstop
		constexpr DWORD StyleVerticalScroll = 0x50000000 | 0x1;    // child/visible/sbs_vert

		// How a choice control stores its selection. Value writes the option's
		// numeric value to a single key; Resolution writes the [Video]
		// ScreenWidth / ScreenHeight pair, which is why it is a storage mode on a
		// ComboBox rather than a control type of its own.
		enum class ChoicePersist
		{
			Value,
			Resolution
		};

		enum class ControlType
		{
			Checkbox,
			Slider,
			Header,
			Label,
			Button,
			ComboBox,
			ListBox,
			Edit,
			HotKey,
			ScrollPanel,
			Divider
		};

		enum class ButtonAction
		{
			None,
			ResetDefaults,
			ClosePage
		};

		// One "Name", "!Name" or "Name=Value" term of a VisibleIf / EnableIf
		// expression. Index is filled in after every item has been read, so the
		// condition can only reference items that already exist.
		struct ConditionTerm
		{
			std::string Name;
			bool Negate = false;
			bool HasValue = false;
			bool BoolValue = false;
			int Value = 0;
			int Index = -1;
		};

		// A condition is a list of terms joined by '&'. All terms must hold.
		struct Condition
		{
			std::vector<ConditionTerm> Terms;

			bool Empty() const { return Terms.empty(); }
			void Clear() { Terms.clear(); }
		};

		struct Control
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

			std::string TextKey;
			std::wstring TextFallback;

			// Optional tooltip shown on hover. Empty when the item declares none.
			std::string TooltipKey;
			std::wstring TooltipFallback;

			std::string Section;
			std::string Key;
			std::string DefaultValue;

			int Min = 0;
			int Max = 100;

			// Slider step. 0 means the trackbar default (one unit per line).
			int Step = 0;

			// Slider value format. "%d" is replaced by the current value; an empty
			// format means plain "%d". A format with more than one %d is rejected.
			std::wstring ValueFormat;

			// Appended to the formatted value, for example "%" or " ms".
			std::wstring Suffix;

			// Extra left inset on top of X, in dialog units. Used to nest items
			// visually without moving them into a ScrollPanel.
			int Indent = 0;

			// Number mapping. The value stored in the INI file relates to the
			// control value as  stored = Offset + ControlValue / Scale, and
			// ControlValue = (stored - Offset) * Scale. Scale 1 and Offset 0 mean
			// the control value is stored verbatim.
			//
			// HasScale / HasOffset / HasAsFloat record whether the item declared the
			// key, so defaults from the native binding table are only used when the
			// item says nothing.
			bool HasScale = false;
			int Scale = 1;
			bool HasOffset = false;
			int Offset = 0;
			bool HasAsFloat = false;
			bool AsFloat = false;

			// Inverts the control value as  ControlValue = Min + Max - storedValue.
			// -1 means "not declared", so the native binding default is used.
			int Invert = -1;

			// Raw VisibleIf / EnableIf text, kept for diagnostics only.
			std::string VisibleIf;
			std::string EnableIf;

			// Visibility is a hard show/hide, enable is a grey-out.
			Condition VisibleCondition;
			Condition EnableCondition;

			ButtonAction Action = ButtonAction::None;

			// ScrollPanel only: name of the panel this control belongs to. ParentIndex is
			// resolved after all definitions have been loaded, so a malformed parent
			// never leaves a control permanently hidden.
			std::string Parent;
			int ParentIndex = -1;

			// ComboBox only: INI value paired with the label shown to the player.
			std::vector<std::pair<int, std::wstring>> Options;

			// ComboBox only: what the selected option is written to. Value is the
			// normal single-key case; Resolution splits the option into the
			// [Video] ScreenWidth / ScreenHeight pair.
			ChoicePersist Persist = ChoicePersist::Value;

			// ComboBox only: true while Options ends with an entry added at runtime
			// for a stored value the schema does not list. It is removed before the
			// next refresh so repeated visits cannot pile up duplicates.
			bool HasSyntheticOption = false;

			// Layout of the sub elements, relative to the control origin (DLU).
			RECT LabelRect{};
			RECT InputRect{};
			RECT ValueRect{};
			RECT ScrollRect{};

			// Runtime state.
			int Id = 0;
			HWND Label = nullptr;
			HWND Input = nullptr;
			HWND Value = nullptr;
			HWND Scroll = nullptr;

			// ScrollPanel viewport in client pixels and its content height in DLU.
			RECT Viewport{};
			int ContentHeight = 0;
			int ScrollOffset = 0;

			// The skinning code stores the pointer it receives, so this buffer has to
			// stay alive for as long as the dialog exists. It is also used for choice
			// labels, which are not limited to the length of a numeric slider value.
			wchar_t ValueText[512]{};

			// Resolved tooltip text. The tooltip window keeps the pointer, so the
			// string has to outlive the TTM_ADDTOOL call.
			wchar_t TooltipText[512]{};
		};

		struct WindowToRestore
		{
			HWND Handle = nullptr;
			bool Visible = false;
		};

		// ------------------------------------------------------------------
		// Shared state, defined in UserSettingsDialog.Schema.cpp.
		// ------------------------------------------------------------------

		extern std::vector<Control> Controls;
		extern std::vector<HWND> OurWindows;
		extern std::vector<WindowToRestore> VanillaWindowsToRestore;
		extern HBRUSH InputBackgroundBrush;

		extern HWND EntryButton;
		extern HWND PageTitle;
		extern HWND HintLabel;
		extern HWND CurrentDialog;
		extern HWND ToolTipWindow;

		extern std::string TitleKey;
		extern std::wstring TitleFallback;
		extern std::string HintKey;
		extern std::wstring HintFallback;
		extern std::string EntryKey;
		extern std::wstring EntryFallback;

		// Tooltip of the sidebar entry button. Optional; resolved once and kept
		// alive for the lifetime of the dialog like the per item tooltips.
		extern std::string EntryTooltipKey;
		extern std::wstring EntryTooltipFallback;
		extern wchar_t EntryTooltipText[512];

		// Page title and hint geometry, in dialog units.
		extern int TitleX;
		extern int TitleY;
		extern int TitleW;
		extern int TitleH;
		extern std::string TitleXText;
		extern std::string TitleYText;
		extern std::string TitleWText;
		extern std::string TitleHText;

		extern int HintX;
		extern int HintY;
		extern int HintW;
		extern int HintH;
		extern std::string HintXText;
		extern std::string HintYText;
		extern std::string HintWText;
		extern std::string HintHText;

		// [UserSettings] Verbose: log a per item summary after loading the schema.
		extern bool VerboseLog;

		// Author friendly defaults. When AutoLayout is on (the default) an item
		// that omits X, Y or W is stacked below the previous item instead of
		// landing on the same fixed coordinate as every other item.
		extern bool AutoLayout;
		extern int PageLeft;
		extern int PageTop;
		extern int PageRight;
		extern int RowSpacing;

		extern int EntryX;
		extern int EntryY;
		extern int EntryW;
		extern int EntryH;

		extern std::string EntryXText;
		extern std::string EntryYText;
		extern std::string EntryWText;
		extern std::string EntryHText;

		// Dialog client size in dialog units, used by $DlgW$ / $DlgH$ tokens.
		extern int PageDlgW;
		extern int PageDlgH;

		extern double ScaleX;
		extern double ScaleY;

		extern bool PageActive;
		extern bool SuppressNotifications;

		// Maximum number of items, from [UserSettings] MaxControls.
		extern int MaxControls;

		// A ComboBox whose selection is the [Video] ScreenWidth / ScreenHeight pair.
		// Kept as a helper so the four places that special-case it read the same.
		inline bool IsResolutionChoice(const Control& control)
		{
			return control.Type == ControlType::ComboBox
				&& control.Persist == ChoicePersist::Resolution;
		}

		inline int DluX(int value) { return static_cast<int>(value * ScaleX + 0.5); }
		inline int DluY(int value) { return static_cast<int>(value * ScaleY + 0.5); }
		inline int DluW(int x, int w) { return DluX(x + w) - DluX(x); }
		inline int DluH(int y, int h) { return DluY(y + h) - DluY(y); }

		// ------------------------------------------------------------------
		// String helpers, defined in UserSettingsDialog.Schema.cpp.
		// ------------------------------------------------------------------

		std::wstring Widen(const std::string& text);
		std::string Narrow(const wchar_t* text);
		std::string Trim(const std::string& value);
		bool ParseBoolDefault(const std::string& value);
		bool LooksLikeCsfKey(const std::string& text);
		void ParseText(const std::string& raw, std::string& key, std::wstring& fallback);
		const wchar_t* ResolveText(const std::string& key, const std::wstring& fallback);
		int ParseInteger(const std::string& text, int defaultValue);
		std::vector<std::string> SplitList(const char* value);
		std::string ItemKey(const std::string& item, const char* suffix);
		std::string ReadItemString(const std::string& item, const char* suffix, const char* defaultValue);
		int ReadItemInt(const std::string& item, const char* suffix, int defaultValue);

		int EncodeResolution(int width, int height);
		void AddResolutionOption(std::vector<std::pair<int, std::wstring>>& options, int width, int height);

		// ------------------------------------------------------------------
		// Schema loading, defined in UserSettingsDialog.Schema.cpp.
		// ------------------------------------------------------------------

		void LoadDefinitions();
		bool IsPageEnabled();

		// ------------------------------------------------------------------
		// Layout, defined in UserSettingsDialog.Layout.cpp.
		// ------------------------------------------------------------------

		bool EvaluateLayout(const std::string& text, int& value);
		void ResolveLayout(Control& control);
		int ControlOriginX(const Control& control);
		int ControlOriginY(const Control& control);

		// ------------------------------------------------------------------
		// INI access and live bindings, defined in UserSettingsDialog.Bindings.cpp.
		// ------------------------------------------------------------------

		bool ReadBoolKey(const Control& control);
		int ReadIntKey(const Control& control);
		std::string ReadStringKey(const Control& control);

		// Resolves a choice item's Default, which may be the player visible label
		// ("Auto") or the stored number. Returns false when neither matches.
		bool ResolveChoiceDefault(const Control& control, int& value);
		void WriteIntKey(const Control& control, int value);
		void ApplyLiveBool(const Control& control, bool value);
		void ApplyLiveInt(const Control& control, int value);

		// True when Section/Key addresses a numeric value that is held in memory
		// while the game runs, so an Edit field may be applied to it directly.
		bool HasLiveNumericKey(const std::string& section, const std::string& key);

		void SaveToINI();
		void ScheduleSettingsSave();
	}
}

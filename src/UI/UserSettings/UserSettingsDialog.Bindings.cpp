// Maps schema keys onto the live engine and Phobos config variables, and
// persists changes back to RA2MD.INI.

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

		// Live variables behind the [Phobos] keys, so changes apply without waiting
		// for the next OptionsClass::LoadSettings call (0x5FA620). The last field is
		// the value type (bool/int), not a default value: defaults always come from
		// the engine/Phobos config layer itself.
		struct PhobosBinding
		{
			const char* Key;
			void* Value;
			bool IsBool;
			bool InvertSix = false;
		};

		const PhobosBinding PhobosBindings[] =
		{
			{ "ToolTipDescriptions", &Phobos::Config::ToolTipDescriptions, true },
			{ "ToolTipBlur", &Phobos::Config::ToolTipBlur, true },
			{ "PrioritySelectionFiltering", &Phobos::Config::PrioritySelectionFiltering, true },
			{ "PriorityDeployFiltering", &Phobos::Config::PriorityDeployFiltering, true },
			{ "TypeSelectUseIFVMode", &Phobos::Config::TypeSelectUseIFVMode, true },
			{ "ShowPlacementPreview", &Phobos::Config::ShowPlacementPreview, true },
			{ "EnableSelectBox", &Phobos::Config::EnableSelectBox, true },
			{ "DigitalDisplay.Enable", &Phobos::Config::DigitalDisplay_Enable, true },
			{ "MessageApplyHoverState", &Phobos::Config::MessageApplyHoverState, true },
			{ "MessageDisplayInCenter", &Phobos::Config::MessageDisplayInCenter, true },
			{ "RealTimeTimers", &Phobos::Config::RealTimeTimers, true },
			{ "RealTimeTimers.Adaptive", &Phobos::Config::RealTimeTimers_Adaptive, true },
			{ "SaveGameOnScenarioStart", &Phobos::Config::SaveGameOnScenarioStart, true },
			{ "ShowBriefing", &Phobos::Config::ShowBriefing, true },
			{ "ShowPowerDelta", &Phobos::Config::ShowPowerDelta, true },
			{ "ShowHarvesterCounter", &Phobos::Config::ShowHarvesterCounter, true },
			{ "ShowWeedsCounter", &Phobos::Config::ShowWeedsCounter, true },
			{ "HideLightFlashEffects", &Phobos::Config::HideLightFlashEffects, true },
			{ "HideLaserTrailEffects", &Phobos::Config::HideLaserTrailEffects, true },
			{ "HideShakeEffects", &Phobos::Config::HideShakeEffects, true },
			{ "PreserveCSFWhitespace", &Phobos::Config::PreserveCSFWhitespace, true },
			{ "ShowFlashOnSelecting", &Phobos::Config::ShowFlashOnSelecting, true },
			{ "ShowDesignatorRange", &Phobos::Config::ShowDesignatorRange, true },
			{ "ShowPowerPlantEnhancerRange", &Phobos::Config::ShowPowerPlantEnhancerRange, true },
			{ "ShowGameTime", &Phobos::Config::ShowGameTime, true },

			{ "ShowGameTime.BoardOpacity", &Phobos::Config::ShowGameTime_BoardOpacity, false },
			{ "MessageDisplayInCenter.BoardOpacity", &Phobos::Config::MessageDisplayInCenter_BoardOpacity, false },
			{ "MessageDisplayInCenter.LabelsCount", &Phobos::Config::MessageDisplayInCenter_LabelsCount, false },
			{ "MessageDisplayInCenter.RecordsCount", &Phobos::Config::MessageDisplayInCenter_RecordsCount, false },
			{ "SuperWeaponSidebar.RequiredSignificance", &Phobos::Config::SuperWeaponSidebar_RequiredSignificance, false },
			{ "CampaignDefaultGameSpeed", &Phobos::Config::CampaignDefaultGameSpeed, false, true },
		};

		// Vanilla and yrpp-spawner settings exposed through the same schema. Live
		// fields are updated immediately where the engine supports runtime changes;
		// values consumed only during initialization still persist to RA2MD.INI.
		// Entries replicated from yrpp-spawner's Main.Config.cpp also keep working
		// when the page is used with that launcher.
		enum class LiveKind
		{
			Bool,
			Int,
			Short,
			Float
		};

		struct VanillaBinding
		{
			const char* Section;
			const char* Key;
			LiveKind Kind;
			void* Value;
			int Scale = 1;
		};

		const VanillaBinding VanillaBindings[] =
		{
			{ "Options", "GameSpeed", LiveKind::Int, &GameOptionsClass::Instance.GameSpeed },
			{ "Options", "Difficulty", LiveKind::Int, &GameOptionsClass::Instance.Difficulty },
			{ "Options", "CampDifficulty", LiveKind::Int, &GameOptionsClass::Instance.CampDifficulty },
			{ "Options", "ScrollMethod", LiveKind::Int, &GameOptionsClass::Instance.ScrollMethod },
			{ "Options", "ScrollRate", LiveKind::Int, &GameOptionsClass::Instance.ScrollRate },
			{ "Options", "AutoScroll", LiveKind::Bool, &GameOptionsClass::Instance.AutoScroll },
			{ "Options", "DetailLevel", LiveKind::Int, &GameOptionsClass::Instance.DetailLevel },
			{ "Options", "SidebarCameoText", LiveKind::Bool, &GameOptionsClass::Instance.SidebarCameoText },
			{ "Options", "UnitActionLines", LiveKind::Bool, &GameOptionsClass::Instance.UnitActionLines },
			{ "Options", "ShowHidden", LiveKind::Bool, &GameOptionsClass::Instance.ShowHidden },
			{ "Options", "ToolTips", LiveKind::Bool, &GameOptionsClass::Instance.Tooltips },
			{ "Video", "ScreenWidth", LiveKind::Int, &GameOptionsClass::Instance.ScreenWidth },
			{ "Video", "ScreenHeight", LiveKind::Int, &GameOptionsClass::Instance.ScreenHeight },
			{ "Video", "StretchMovies", LiveKind::Bool, &GameOptionsClass::Instance.StretchMovies },
			{ "Video", "AllowHiResModes", LiveKind::Bool, &GameOptionsClass::Instance.AllowHiResModes },
			{ "Video", "AllowVRAMSidebar", LiveKind::Bool, &GameOptionsClass::Instance.AllowVRAMSidebar },
			// Audio volume sliders use a 0..10 control range for normalized 0.0..1.0 values.
			{ "Audio", "SoundVolume", LiveKind::Float, &GameOptionsClass::Instance.SoundVolume, 10 },
			{ "Audio", "VoiceVolume", LiveKind::Float, &GameOptionsClass::Instance.VoiceVolume, 10 },
			{ "Audio", "ScoreVolume", LiveKind::Float, &GameOptionsClass::Instance.MovieVolume, 10 },
			{ "Audio", "IsScoreRepeat", LiveKind::Bool, &GameOptionsClass::Instance.IsScoreRepeat },
			{ "Audio", "IsScoreShuffle", LiveKind::Bool, &GameOptionsClass::Instance.IsScoreShuffle },
			{ "Audio", "InGameMusic", LiveKind::Bool, &GameOptionsClass::Instance.InGameMusic },
			{ "Audio", "SoundLatency", LiveKind::Short, &GameOptionsClass::Instance.SoundLatency },

			// yrpp-spawner [Video] / [Options] / [Debug] keys.
			{ "Video", "Video.Windowed", LiveKind::Bool, &GameOptionsClass::WindowedMode },
			{ "Options", "AllowTaunts", LiveKind::Bool, &SessionClass::Instance.LANTaunts },
			{ "Options", "MPDEBUG", LiveKind::Bool, &Game::EnableMPDebug },
			{ "Options", "MPDEBUG", LiveKind::Bool, &Game::EnableMPSyncDebug },
			{ "Debug", "MPDebug", LiveKind::Bool, &Game::EnableMPDebug },
			{ "Debug", "MPDebug", LiveKind::Bool, &Game::EnableMPSyncDebug },
			{ "Debug", "MPDebug.Show", LiveKind::Bool, &Game::DrawMPDebugStats },
		};

		// The vanilla dialog copies a few control states into the OptionsClass
		// instance when it closes (0x4E1DE0) and then writes everything back to
		// RA2MD.INI (0x5FAD10), which would undo changes made on this page. Keeping
		// those controls in sync avoids the rollback.
		enum class SyncKind
		{
			Checkbox,
			Trackbar,
			TrackbarInverted
		};

		struct VanillaSync
		{
			const char* Section;
			const char* Key;
			int ControlId;
			SyncKind Kind;
		};

		const VanillaSync VanillaSyncs[] =
		{
			{ "Options", "GameSpeed", 1321, SyncKind::TrackbarInverted },
			{ "Options", "ScrollRate", 1322, SyncKind::TrackbarInverted },
			{ "Options", "Difficulty", 1323, SyncKind::Trackbar },
			{ "Options", "CampDifficulty", 1295, SyncKind::Trackbar },
			{ "Options", "UnitActionLines", 1537, SyncKind::Checkbox },
			{ "Options", "ShowHidden", 1540, SyncKind::Checkbox },
			{ "Options", "ToolTips", 1538, SyncKind::Checkbox },
		};

		void SyncVanillaControl(const std::string& section, const std::string& key, int value)
		{
			if (!CurrentDialog)
				return;

			for (const VanillaSync& sync : VanillaSyncs)
			{
				if (_stricmp(section.c_str(), sync.Section) || _stricmp(key.c_str(), sync.Key))
					continue;

				HWND hControl = ::GetDlgItem(CurrentDialog, sync.ControlId);

				if (!hControl)
					return;

				switch (sync.Kind)
				{
				case SyncKind::Checkbox:
					::SendMessageW(hControl, BM_SETCHECK, value ? BST_CHECKED : BST_UNCHECKED, 0);
					break;

				case SyncKind::Trackbar:
					::SendMessageW(hControl, TBM_SETPOS, TRUE, value);
					break;

				case SyncKind::TrackbarInverted:
					::SendMessageW(hControl, TBM_SETPOS, TRUE, 6 - value);
					break;
				}

				return;
			}
		}

		const VanillaBinding* FindVanillaBinding(const std::string& section, const std::string& key)
		{
			for (const VanillaBinding& binding : VanillaBindings)
			{
				if (!_stricmp(section.c_str(), binding.Section) && !_stricmp(key.c_str(), binding.Key))
					return &binding;
			}

			return nullptr;
		}

		// Mapping between the value shown by the control and the value stored in
		// the INI file:
		//
		//   stored        = Offset + ControlValue / Scale
		//   ControlValue  = (stored - Offset) * Scale
		//
		// An item only overrides the defaults it actually declares, so a native
		// binding keeps working exactly as before when nothing is declared.
		struct NumberMapping
		{
			bool AsFloat = false;
			int Scale = 1;
			int Offset = 0;
			bool Invert = false;
			// Value the inverted control value is subtracted from, that is
			// Min + Max for an item level Invert and 6 for the native six step
			// options that store the opposite of what the player sees.
			int InvertBase = 0;
		};

		NumberMapping GetNumberMapping(const Control& control)
		{
			const VanillaBinding* pBinding = FindVanillaBinding(control.Section, control.Key);
			const bool bindingFloat = pBinding && pBinding->Kind == LiveKind::Float;

			// Phobos stores a few keys reversed: CampaignDefaultGameSpeed is read as
			// 6 - value, so the page has to write the same reversed form.
			bool bindingInvertSix = false;

			if (!_stricmp(control.Section.c_str(), "Phobos"))
			{
				for (const PhobosBinding& phobosBinding : PhobosBindings)
				{
					if (!phobosBinding.IsBool && !_stricmp(control.Key.c_str(), phobosBinding.Key))
					{
						bindingInvertSix = phobosBinding.InvertSix;
						break;
					}
				}
			}

			NumberMapping mapping;
			mapping.AsFloat = control.HasAsFloat ? control.AsFloat : bindingFloat;
			mapping.Scale = control.HasScale ? control.Scale
				: (bindingFloat && pBinding->Scale > 0 ? pBinding->Scale : 1);
			mapping.Offset = control.Offset;

			if (mapping.Scale <= 0)
				mapping.Scale = 1;

			if (control.Invert >= 0)
			{
				mapping.Invert = control.Invert != 0;
				mapping.InvertBase = control.Min + control.Max;
			}
			else if (bindingInvertSix)
			{
				mapping.Invert = true;
				mapping.InvertBase = 6;
			}

			return mapping;
		}

		int RoundToInt(double value)
		{
			return static_cast<int>(value >= 0.0 ? value + 0.5 : value - 0.5);
		}

		// Reverses the control value. The value is clamped to the invert base first:
		// a reversed key such as CampaignDefaultGameSpeed has a fixed base of 6, so
		// a slider that was not declared as 0..6 must not produce a negative value.
		int ReverseControlValue(int value, const NumberMapping& mapping)
		{
			const int bounded = std::max(0, std::min(value, mapping.InvertBase));
			return mapping.InvertBase - bounded;
		}

		int StoredToControl(double stored, const NumberMapping& mapping)
		{
			const double scaled = (stored - mapping.Offset) * mapping.Scale;
			return RoundToInt(scaled);
		}

		double ControlToStored(int controlValue, const NumberMapping& mapping)
		{
			return mapping.Offset + static_cast<double>(controlValue) / mapping.Scale;
		}

		void ApplyLiveFloat(const VanillaBinding& binding, double normalizedValue)
		{
			if (!(normalizedValue >= 0.0))
				normalizedValue = 0.0;
			else if (normalizedValue > 1.0)
				normalizedValue = 1.0;

			const float volume = static_cast<float>(normalizedValue);
			GameOptionsClass* pOptions = &GameOptionsClass::Instance;

			// These are the same handlers used by the vanilla Audio options sliders.
			if (!_stricmp(binding.Key, "SoundVolume"))
			{
				using ApplyVolumeFn = void(__thiscall*)(GameOptionsClass*, float, char);
				reinterpret_cast<ApplyVolumeFn>(0x5FA510)(pOptions, volume, 1);
			}
			else if (!_stricmp(binding.Key, "VoiceVolume"))
			{
				using ApplyVolumeFn = void(__thiscall*)(GameOptionsClass*, float, char);
				reinterpret_cast<ApplyVolumeFn>(0x5FA590)(pOptions, volume, 1);
			}
			else if (!_stricmp(binding.Key, "ScoreVolume"))
			{
				using ApplyVolumeFn = void(__thiscall*)(GameOptionsClass*, float, int);
				reinterpret_cast<ApplyVolumeFn>(0x5FA4A0)(pOptions, volume, 1);
			}
		}

		void ApplyLiveBool(const Control& control, bool value)
		{
			if (!_stricmp(control.Section.c_str(), "Phobos"))
			{
				for (const PhobosBinding& binding : PhobosBindings)
				{
					if (binding.IsBool && !_stricmp(control.Key.c_str(), binding.Key))
					{
						*static_cast<bool*>(binding.Value) = value;
						return;
					}
				}

				return;
			}

			for (const VanillaBinding& binding : VanillaBindings)
			{
				if (binding.Kind != LiveKind::Bool)
					continue;

				if (_stricmp(control.Section.c_str(), binding.Section)
					|| _stricmp(control.Key.c_str(), binding.Key))
					continue;

				*static_cast<bool*>(binding.Value) = value;
			}

			if (!_stricmp(control.Section.c_str(), "Audio"))
			{
				if (!_stricmp(control.Key.c_str(), "IsScoreRepeat"))
					ThemeClass::Instance.IsScoreRepeat = value;
				else if (!_stricmp(control.Key.c_str(), "IsScoreShuffle"))
					ThemeClass::Instance.IsScoreShuffle = value;
			}

			SyncVanillaControl(control.Section, control.Key, value ? 1 : 0);
		}

		void ApplyLiveInt(const Control& control, int value)
		{
			// The screen size only takes effect when the display surfaces are rebuilt,
			// which this page does not do (there is no verified engine entry point for
			// it). Writing it into the live options object would make the engine lay
			// out for the new size while still drawing at the old one, so the value is
			// persisted only. Use a ComboBox with Persist=Resolution instead, which
			// writes the pair on purpose.
			if (!_stricmp(control.Section.c_str(), "Video")
				&& (!_stricmp(control.Key.c_str(), "ScreenWidth")
					|| !_stricmp(control.Key.c_str(), "ScreenHeight")))
			{
				Debug::Log("UserSettings: \"%s\" is bound to [Video] %s. The value is saved but "
					"not applied while the game is running; use Persist=Resolution for a "
					"resolution picker.\n", control.Name.c_str(), control.Key.c_str());
				return;
			}

			const NumberMapping mapping = GetNumberMapping(control);
			// The vanilla dialog sync below expects the value the player sees, not
			// the stored one, so it is taken before the mapping is applied.
			const int controlValue = value;
			const int storedValue = mapping.Invert ? ReverseControlValue(controlValue, mapping) : controlValue;
			const double stored = ControlToStored(storedValue, mapping);

			if (!_stricmp(control.Section.c_str(), "Phobos"))
			{
				for (const PhobosBinding& binding : PhobosBindings)
				{
					if (binding.IsBool || _stricmp(control.Key.c_str(), binding.Key))
						continue;

					*static_cast<int*>(binding.Value) = RoundToInt(stored);
					return;
				}

				return;
			}

			for (const VanillaBinding& binding : VanillaBindings)
			{
				if (binding.Kind == LiveKind::Bool
					|| _stricmp(control.Section.c_str(), binding.Section)
					|| _stricmp(control.Key.c_str(), binding.Key))
					continue;

				switch (binding.Kind)
				{
				case LiveKind::Int:
					*static_cast<int*>(binding.Value) = RoundToInt(stored);
					break;

				case LiveKind::Short:
					*static_cast<short*>(binding.Value) = static_cast<short>(
						std::max<int>(SHRT_MIN, std::min<int>(RoundToInt(stored), SHRT_MAX)));
					break;

				case LiveKind::Float:
					ApplyLiveFloat(binding, stored);
					break;

				default:
					break;
				}
			}

			SyncVanillaControl(control.Section, control.Key, controlValue);
		}

		// Only Phobos integer keys are reported here. Vanilla numeric keys carry
		// their own conventions (normalized volume floats, 16 bit flags), which a
		// free text field cannot express, so they are left to the typed controls.
		bool HasLiveNumericKey(const std::string& section, const std::string& key)
		{
			if (_stricmp(section.c_str(), "Phobos"))
				return false;

			for (const PhobosBinding& binding : PhobosBindings)
			{
				if (!binding.IsBool && !_stricmp(key.c_str(), binding.Key))
					return true;
			}

			return false;
		}

		void SaveToINI()
		{
			if (CurrentDialog && ::IsWindow(CurrentDialog))
				::KillTimer(CurrentDialog, Timer_SettingsSave);

			// The game itself writes RA2MD.INI this way (0x5FAD10): construct a
			// CCFileClass for the file name and let the live INI instance write it.
			CCFileClass file { GameStrings::RA2MD_INI };
			CCINIClass::INI_RA2MD.WriteCCFile(&file);
		}

		void ScheduleSettingsSave()
		{
			if (!CurrentDialog || !::IsWindow(CurrentDialog)
				|| !::SetTimer(CurrentDialog, Timer_SettingsSave, SettingsSaveDelayMs, nullptr))
				SaveToINI();
		}

		// Looks up the value the engine currently uses for a bound key. This is used
		// as the fallback when the INI entry is absent, so the control reflects the
		// real default of the config layer instead of a duplicate default declared
		// here.
		bool FindLiveBool(const std::string& section, const std::string& key, bool& value)
		{
			if (!_stricmp(section.c_str(), "Phobos"))
			{
				for (const PhobosBinding& binding : PhobosBindings)
				{
					if (binding.IsBool && !_stricmp(key.c_str(), binding.Key))
					{
						value = *static_cast<bool*>(binding.Value);
						return true;
					}
				}

				return false;
			}

			for (const VanillaBinding& binding : VanillaBindings)
			{
				if (binding.Kind == LiveKind::Bool
					&& !_stricmp(section.c_str(), binding.Section)
					&& !_stricmp(key.c_str(), binding.Key))
				{
					value = *static_cast<bool*>(binding.Value);
					return true;
				}
			}

			return false;
		}

		// Looks up the raw value the engine currently holds for a bound key. This
		// is the fallback when the INI entry is absent, so the control reflects the
		// real default of the config layer instead of a duplicate default declared
		// here. The value is the one that would be stored in the INI file, not the
		// value shown by the control; the item mapping is applied by the caller.
		bool FindLiveStored(const std::string& section, const std::string& key, double& value)
		{
			if (!_stricmp(section.c_str(), "Phobos"))
			{
				for (const PhobosBinding& binding : PhobosBindings)
				{
					if (!binding.IsBool && !_stricmp(key.c_str(), binding.Key))
					{
						value = static_cast<double>(*static_cast<int*>(binding.Value));
						return true;
					}
				}

				return false;
			}

			for (const VanillaBinding& binding : VanillaBindings)
			{
				if (_stricmp(section.c_str(), binding.Section) || _stricmp(key.c_str(), binding.Key))
					continue;

				switch (binding.Kind)
				{
				case LiveKind::Int:
					value = *static_cast<int*>(binding.Value);
					return true;

				case LiveKind::Short:
					value = *static_cast<short*>(binding.Value);
					return true;

				case LiveKind::Float:
					value = *static_cast<float*>(binding.Value);
					return true;

				default:
					continue;
				}
			}

			return false;
		}

		bool ReadBoolKey(const Control& control)
		{
			// Default and the live value describe what is stored in the INI file,
			// not what the player sees, so Invert is applied once at the end.
			bool fallback = ParseBoolDefault(control.DefaultValue);
			bool live = false;

			if (FindLiveBool(control.Section, control.Key, live))
				fallback = live;

			bool value = CCINIClass::INI_RA2MD.ReadBool(
				control.Section.c_str(), control.Key.c_str(), fallback);

			if (control.Invert > 0)
				value = !value;

			return value;
		}

		bool ResolveChoiceDefault(const Control& control, int& value)
		{
			const std::string& text = control.DefaultValue;

			if (text.empty())
				return false;

			const std::wstring wide = Widen(text);

			for (const std::pair<int, std::wstring>& option : control.Options)
			{
				if (!_wcsicmp(option.second.c_str(), wide.c_str()))
				{
					value = option.first;
					return true;
				}
			}

			// Fall back to a plain number, but only when the whole text is one.
			const char* pBegin = text.c_str();
			char* pEnd = nullptr;
			const long parsed = std::strtol(pBegin, &pEnd, 10);

			if (pEnd != pBegin)
			{
				while (*pEnd == ' ' || *pEnd == '\t')
					++pEnd;

				if (*pEnd == '\0')
				{
					value = static_cast<int>(parsed);
					return true;
				}
			}

			return false;
		}

		int ReadIntKey(const Control& control)
		{
			const NumberMapping mapping = GetNumberMapping(control);

			// Default in control units, either declared by the item or taken from
			// the live engine value.
			int defaultControl = std::atoi(control.DefaultValue.c_str());

			if (control.Type == ControlType::ComboBox || control.Type == ControlType::ListBox)
			{
				int declared = 0;

				if (ResolveChoiceDefault(control, declared))
					defaultControl = declared;
			}

			double live = 0.0;

			if (FindLiveStored(control.Section, control.Key, live))
				defaultControl = StoredToControl(live, mapping);

			const double storedDefault = ControlToStored(defaultControl, mapping);

			double stored;

			if (mapping.AsFloat)
			{
				stored = CCINIClass::INI_RA2MD.ReadDouble(control.Section.c_str(),
					control.Key.c_str(), storedDefault);
			}
			else
			{
				stored = CCINIClass::INI_RA2MD.ReadInteger(control.Section.c_str(),
					control.Key.c_str(), RoundToInt(storedDefault));
			}

			int value = StoredToControl(stored, mapping);

			if (mapping.Invert)
				value = mapping.InvertBase - value;

			return value;
		}

		void WriteIntKey(const Control& control, int value)
		{
			// A resolution choice is a pair of keys, never a single integer. Reaching
			// this path would write the packed (width << 16 | height) value into one
			// key, so refuse loudly instead of corrupting [Video] ScreenWidth.
			if (IsResolutionChoice(control))
			{
				Debug::Log("UserSettings: internal error, resolution choice \"%s\" reached "
					"WriteIntKey and was discarded.\n", control.Name.c_str());
				return;
			}

			const NumberMapping mapping = GetNumberMapping(control);
			const int storedValue = mapping.Invert ? ReverseControlValue(value, mapping) : value;
			const double stored = ControlToStored(storedValue, mapping);

			if (mapping.AsFloat)
			{
				CCINIClass::INI_RA2MD.WriteDouble(control.Section.c_str(),
					control.Key.c_str(), stored);
				return;
			}

			int integer = RoundToInt(stored);

			const VanillaBinding* pBinding = FindVanillaBinding(control.Section, control.Key);

			if (pBinding && pBinding->Kind == LiveKind::Short)
				integer = std::max<int>(SHRT_MIN, std::min<int>(integer, SHRT_MAX));

			CCINIClass::INI_RA2MD.WriteInteger(control.Section.c_str(),
				control.Key.c_str(), integer, false);
		}

		std::string ReadStringKey(const Control& control)
		{
			// The unbuffered overload returns the INI file's own storage, so the
			// 512-character limit of ReadString(section, key, default, buffer, size)
			// does not silently cut a long value.
			const char* pValue = CCINIClass::INI_RA2MD.ReadString(
				control.Section.c_str(), control.Key.c_str(), control.DefaultValue.c_str());

			return pValue ? std::string(pValue) : std::string();
		}
	}
}

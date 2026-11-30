// Hooks that attach the [UserSettings] page to the vanilla Game Controls dialog
// and teach the skinning code about the buttons created by this page.
#include <Utilities/Macro.h>

#include <UI/UserSettings/UserSettingsDialog.h>

DEFINE_HOOK(0x4E1D34, GameOptions_UseUserSettingsDialogProc, 0x5)
{
	R->EDX(reinterpret_cast<DWORD>(&UserSettingsDialog::DialogProc));
	return 0x4E1D39;
}

// sub_60A330 selects the ownerdraw button rendering mode. Both whitelist paths
// must accept our "parent dialog + control ID" pair for the native artwork to
// be used instead of the generic surface.
DEFINE_HOOK(0x60A420, UserSettingsDialog_ButtonUsesStandardArt, 0x5)
{
	enum { UseStandardArt = 0x60A471, AfterWhitelistCheck = 0x60A425 };

	GET(HWND, hButton, EDX);
	GET(HWND, hParent, ECX);

	if (UserSettingsDialog::ShouldUseStandardButtonArt(hParent, hButton))
		return UseStandardArt;

	using WhitelistFn = char(__fastcall*)(int, HWND);
	const char allowed = reinterpret_cast<WhitelistFn>(0x608CD0)(
		reinterpret_cast<int>(hParent), hButton);
	R->EAX(static_cast<DWORD>(static_cast<unsigned char>(allowed)));
	return AfterWhitelistCheck;
}

// Buttons that are part of the dialog template (for example the "Back" button,
// ID 1670) are classified by sub_609730 instead of sub_608CD0. Without this the
// hook above is skipped for controls whose skin record already has the
// "ownerdraw" flag and our button falls back to the generic gray surface.
DEFINE_HOOK(0x60A468, UserSettingsDialog_ButtonUsesDialogWhitelist, 0x5)
{
	enum { UseStandardArt = 0x60A471, AfterCall = 0x60A46D };

	GET(HWND, hButton, EDX);
	GET(HWND, hParent, ECX);

	if (UserSettingsDialog::ShouldUseStandardButtonArt(hParent, hButton))
		return UseStandardArt;

	// Re-run the stolen call with the saved arguments; registers were clobbered
	// by the check above, so replaying the stolen bytes would be unsafe.
	using WhitelistFn = char(__fastcall*)(int, HWND);
	const char allowed = reinterpret_cast<WhitelistFn>(0x609730)(
		reinterpret_cast<int>(hParent), hButton);
	R->EAX(static_cast<DWORD>(static_cast<unsigned char>(allowed)));
	return AfterCall;
}

// The second ownerdraw branch repeats the same whitelist checks after resolving
// an existing skin record. Keep the unmodified dialog behavior for other buttons.
DEFINE_HOOK(0x60A4DA, UserSettingsDialog_ButtonUsesStandardArt_SecondBranch, 0x5)
{
	enum { UseStandardArt = 0x60A576, AfterWhitelistCheck = 0x60A4DF };

	GET(HWND, hButton, EDX);
	GET(HWND, hParent, ECX);

	if (UserSettingsDialog::ShouldUseStandardButtonArt(hParent, hButton))
		return UseStandardArt;

	using WhitelistFn = char(__fastcall*)(int, HWND);
	const char allowed = reinterpret_cast<WhitelistFn>(0x608CD0)(
		reinterpret_cast<int>(hParent), hButton);
	R->EAX(static_cast<DWORD>(static_cast<unsigned char>(allowed)));
	return AfterWhitelistCheck;
}

DEFINE_HOOK(0x60A56D, UserSettingsDialog_ButtonUsesDialogWhitelist_SecondBranch, 0x5)
{
	enum { UseStandardArt = 0x60A576, AfterCall = 0x60A572 };

	GET(HWND, hButton, EDX);
	GET(HWND, hParent, ECX);

	if (UserSettingsDialog::ShouldUseStandardButtonArt(hParent, hButton))
		return UseStandardArt;

	using WhitelistFn = char(__fastcall*)(int, HWND);
	const char allowed = reinterpret_cast<WhitelistFn>(0x609730)(
		reinterpret_cast<int>(hParent), hButton);
	R->EAX(static_cast<DWORD>(static_cast<unsigned char>(allowed)));
	return AfterCall;
}

// sub_60A5B0 initializes the per control skin record and asks sub_602490 whether
// the control belongs to the dialog's artwork set. Whitelisting our buttons here
// marks the record as skinnable so text changes are laid out with the button art.
DEFINE_HOOK(0x60A61A, UserSettingsDialog_ButtonSkinRecord, 0x5)
{
	enum { AfterWhitelistCheck = 0x60A61F };

	GET(HWND, hButton, EDX);
	GET(HWND, hParent, ECX);

	if (UserSettingsDialog::ShouldUseStandardButtonArt(hParent, hButton))
	{
		R->EAX(1);
		return AfterWhitelistCheck;
	}

	using WhitelistFn = char(__fastcall*)(int, HWND);
	const char allowed = reinterpret_cast<WhitelistFn>(0x602490)(
		reinterpret_cast<int>(hParent), hButton);
	R->EAX(static_cast<DWORD>(static_cast<unsigned char>(allowed)));
	return AfterWhitelistCheck;
}

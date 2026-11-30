#pragma once
#include <Windows.h>

// Data driven "User Settings" page for the in-game Game Controls dialog
// (resources 0xF5 / 0xBBB, dialog proc 0x4E1FE0). The page is described by the
// [UserSettings] section of uimd.ini; see docs/User-Interface.md.
namespace UserSettingsDialog
{
	// Wraps the vanilla Game Controls dialog proc. Every message that this page
	// does not handle is forwarded to the original proc at 0x4E1FE0.
	INT_PTR CALLBACK DialogProc(HWND hDlg, UINT uMsg, WPARAM wParam, LPARAM lParam);

	// The game picks between the standard dialog button artwork and a generic
	// gray surface with per dialog "dialog ID + control ID" whitelists. Controls
	// created by this page are not part of those lists, so the skinning hooks ask
	// this function before falling back to the whitelist lookup.
	bool ShouldUseStandardButtonArt(HWND hParent, HWND hButton);
}

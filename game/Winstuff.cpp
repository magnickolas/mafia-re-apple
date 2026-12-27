// The startup's Windows helpers, the file at 0x5661f0-0x566f3c (docs/game-files.md); the name is a guess, PS2's
// Winstuff.cpp, which has no functions left. Written so far: the message box (MsgBox), which the sound table calls,
// what InitSystem calls (LoadResString, SetWindowIcon, FindGameFile) and the CD check (WaitForCD, FileExists,
// CheckCD), all names ours, and the caches' AddDir and the string's growth that follow, through stand-ins.

#include "Winstuff.h"
#include "I3D_cache.h"

#include <stdio.h>

#include "IGraph/IGraph.h"
#include "res/resource.h"
#include "files.h"

// The cases' bodies in the jump tables' order. MSGBOX_OK's own body gives the first table its entry, which points at
// the default's: VC6 merges the two after building the table
// FUNCTION: GAME 0x5661f0
int MsgBox(const char *text, const char *caption, int type)
{
    uint style;
    switch (type)
    {
    case MSGBOX_YESNO:
        style = MB_YESNO;
        break;
    case MSGBOX_YESNOCANCEL:
        style = MB_YESNOCANCEL;
        break;
    case MSGBOX_RETRYCANCEL:
        style = MB_RETRYCANCEL;
        break;
    case MSGBOX_OKCANCEL:
        style = MB_OKCANCEL;
        break;
    case MSGBOX_OK:
        style = MB_OK;
        break;
    default:
        style = MB_OK;
    }
    switch (MessageBox(igraph ? (HWND)igraph->GetMainHWND() : NULL, text, caption, style))
    {
    case IDRETRY:
    case IDYES:
        return MSGBOX_RETURN_YES;
    case IDNO:
        return MSGBOX_RETURN_NO;
    case IDCANCEL:
        return MSGBOX_RETURN_CANCEL;
    }
    return -1;
}

// FUNCTION: GAME 0x5662a0
int LoadResString(HINSTANCE, uint id, char *buffer, int size)
{
    return snprintf(buffer, size, "%s", id == IDS_APP_TITLE ? "Mafia" : "");
}

void SetWindowIcon(HINSTANCE, HWND) {}

bool FileExists(const char *name)
{
    return GetFileAttributesA(name) != INVALID_FILE_ATTRIBUTES;
}

bool FindGameFile(const char *name, char *path)
{
    if (!FileExists(name) || strlen(name) >= MAX_PATH)
        return false;
    strcpy(path, name);
    return true;
}

bool CheckCD()
{
    return FileExists("a1.dta");
}

bool WaitForCD()
{
    if (CheckCD())
        return true;
    MessageBox(NULL, "Missing a1.dta in the game folder", "Mafia", MB_ICONERROR);
    return false;
}

template<class T>
void StringStandIn(const T *text)
{
    std::basic_string<T> s(text);
}

// The caches' AddDir (I3D_cache.h) lie at this file's end, after the CD check, with the C_str helpers they are the first
// to need, though InitSystem is their only caller: something here called them, which the linker dropped. This stand-in,
// which the linker drops too, has VC6 compile them here (it ignores explicit instantiations of member functions).
void AddCacheDirs(const char *dir)
{
    model_cache.AddDir(dir);
    sound_cache.AddDir(dir);
    anim_cache.AddDir(dir);
    StringStandIn(dir);
}

// The file's initializers by their compiler names, which reccmp pairs only by name: the original's
// .CRT$XCU entries and what they call, in the table's order (tools/enames.py keeps the names current)
// SYNTHETIC: GAME 0x566f10
// $E20

// SYNTHETIC: GAME 0x566f30
// $E19

#ifndef __UI_FILE_DIALOG_H__
#define __UI_FILE_DIALOG_H__

#include "Core.h"
#include "UnCore.h"
#include "imgui.h"

namespace UIFileDialog
{
	// Opens native OS folder picker on Windows (IFileOpenDialog with FOS_PICKFOLDERS), returns true if selected
	bool BrowseForFolder(const char* title, FString& outPath);

	// Opens native OS file picker on Windows, returns true if selected
	bool BrowseForFile(const char* title, const char* filter, FString& outPath);

	// Helper widget that draws an editable text box and a [...] browse button on the same line
	bool DrawFolderPicker(const char* label, FString& path, const char* dialogTitle = "Select Folder");
	bool DrawFilePicker(const char* label, FString& path, const char* filter = "All Files (*.*)\0*.*\0", const char* dialogTitle = "Select File");
}

#endif // __UI_FILE_DIALOG_H__

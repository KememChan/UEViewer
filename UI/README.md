Dear ImGui Native UI Architecture
=================================

Summary
-------
UEViewer's user interface subsystem is built entirely on native Dear ImGui rendered over SDL2 and OpenGL.
All legacy Win32 GDI/USER32 controls, dialogs, and native window menus have been completely replaced with a
unified, high-performance, GPU-accelerated UI that runs identically across platforms.

Module Architecture
-------------------
The UI subsystem is organized into modular components located in `UI/`:

- **UITheme (`UITheme.h`, `UITheme.cpp`)**:
  Design system with dark slate/charcoal styling, custom styled controls (badges, status pills, search bars, section headers, styled buttons), and a non-intrusive toast notification manager.

- **UIManager (`UIManager.h`, `UIManager.cpp`)**:
  Central UI lifecycle manager integrating SDL2 event forwarding, ImGui frame orchestration, viewport overlay rendering, and modal window dispatch.

- **UIMenuBar (`UIMenuBar.h`, `UIMenuBar.cpp`)**:
  Integrated ImGui main menu bar replacing the native Win32 window menu. Provides File, View, Tools, and Help menus with keyboard accelerators.

- **UIFileDialog (`UIFileDialog.h`, `UIFileDialog.cpp`)**:
  Native OS folder and file pickers (using COM `IFileOpenDialog` on Windows with breadcrumb text editing fallback) integrated with inline ImGui browsing controls.

- **UIProgress (`UIProgress.h`, `UIProgress.cpp`)**:
  Non-blocking Dear ImGui progress dialog implementing `IProgressCallback`. Features animated progress bars, real-time memory usage stats, current file indicators, and a responsive Cancel button with active event polling.

- **UIModals (`UIModals.h`, `UIModals.cpp`)**:
  Standardized modal dialogs including About (with clickable links and build metadata), Fatal Error (with callstack inspection and clipboard copy), UE4 Unversioned Package Selector, UE4 AES Encryption Key entry with multi-key parsing, and Package Scanner report table.

- **UISettings (`UISettings.h`, `UISettings.cpp`)**:
  Tabbed options dialog ("Export Options", "Save Packages", "Preferences") configuring 3D mesh formats (ActorX, md5, glTF), texture formats (TGA, PNG, DDS), LODs, and directory destinations.

- **UIStartup (`UIStartup.h`, `UIStartup.cpp`)**:
  Game launcher dashboard for path selection, game engine/title override tags, asset class filter toggles, platform selection, and UE3 compression options.

- **UIPackageBrowser (`UIPackageBrowser.h`, `UIPackageBrowser.cpp`)**:
  High-performance dual-pane package browser with directory tree navigation, real-time keyword search, flat/hierarchical view toggling, sortable multi-column package statistics table using `ImGuiListClipper` virtualization, multi-selection, and context action popup menus.

- **callback.h**:
  Type-safe C++11 delegate library (`Callback<Signature>`) supporting member function and lambda binding without STL overhead.

License
-------
Licensed under the [BSD license](LICENSE.txt).

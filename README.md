# Explorer Folder Sizes

See folder sizes in the **Size** column of Windows 11 File Explorer. Click the column header to bring the largest folders to the top. Click again to reverse the order.

[Download the latest x64 release](https://github.com/JayceeB1/ExplorerFolderSizes/releases/latest) · [MIT license](LICENSE)

## Quick start

1. Extract the release ZIP to a folder you want to keep. Run **ExplorerFolderSizes.exe**.
2. Open a local folder in File Explorer. Choose **View → Details** and make sure the **Size** column is visible.
3. Give the app a moment to fill in the sizes. Select **Size** to sort, or **Name** to return to alphabetical order.

The app runs as a regular user. It uses a single portable executable and requires no separate runtime or service. The tray menu uses French on French-language systems and English elsewhere.

## Tray controls

Click the folder icon in the notification area, or launch the executable a second time to open its menu.

| Command | Effect |
| --- | --- |
| Pause / Resume | Stop or restart size calculations. |
| Recalculate sizes | Clear the in-memory results and recalculate when you return to Explorer. |
| Start at sign-in | Start automatically for the current Windows user. Off by default. |
| Exit | Stop the app. Press F5 in Explorer to clear any values still displayed. |

To uninstall, turn off **Start at sign-in**, exit the app and delete its folder. If you move the executable, disable startup first and enable it again at the new location. The startup option uses the `ExplorerFolderSizes` value under `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`.

## How sorting works

The app writes each folder's logical byte count to the [Explorer view cache](https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nf-shobjidl_core-ifolderview2-setviewproperty). The original folders and Explorer binaries stay unchanged.

On the tested Windows build, Explorer ignores cached folder sizes when **Size** is the only sort key. Adding **Name** as a secondary key makes Explorer compare the cached values. The native header still controls direction. Windows may remember the extra sort key for that folder. Files and folders remain separate.

In ordinary browsing, one background worker prioritizes visible rows. Sorting by size also queues off-screen folders in the current view. Ranking updates as results arrive, so large trees can take time and generate disk activity. Switching to another sort stops off-screen work. The app watches the current tree for changes and suspends scans when Explorer loses focus, apart from a brief initial pass at launch.

## Compatibility and limits

- Tested on Windows 11 26H2 x64, build 26300.10248. Microsoft marks the view-cache API as deprecated. Future Explorer updates may change this behavior.
- Designed for **Details** view on fixed local drives. Network shares, removable media, libraries and search results are outside the supported scope.
- Totals represent logical file sizes and include subfolders. Hard links count once per name. Reparse points, including junctions, symbolic links and some cloud placeholders, are skipped. Inaccessible trees may show a blank cell.
- The program keeps its cache in memory and has no telemetry. The release executable is unsigned.

## Build and test

Install Visual Studio 2022 Build Tools with the MSVC x64 C++ tools and a Windows 11 SDK. From the repository root, run the following in PowerShell.

```powershell
.\build.cmd
.\build\ExplorerFolderSizes.exe
```

The build uses C++20, a statically linked runtime and warnings as errors.

For the integration test, exit the app first. Run `.\test.ps1` in PowerShell 7 from an interactive Windows session with a local NTFS temporary directory. Leave the test Explorer window in Details view with **Size** visible for about 30 seconds.

The test checks recursive totals, cancellation, junction exclusion, file creation and removal, both sort directions, off-screen results, a folder changing rank, and the return to name sorting. It prints the temporary test directory and leaves it available for inspection.

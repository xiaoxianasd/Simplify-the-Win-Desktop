#pragma once

#include <windows.h>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace deskdrawer {

struct IconBitmap {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> pixels; // 32bpp premultiplied ARGB
};

struct ShortcutItem {
    std::string id; // lowercase normalized fullPath
    std::wstring name;
    std::wstring subtitle;
    std::wstring fullPath;
    std::wstring extension;
    std::string categoryId;
    int usagePercent = -1; // 0..100 for drives, -1 otherwise
    bool isDirectory = false;
    bool isCustomAdded = false;
    bool isVirtualItem = false;
    IconBitmap icon;
};

struct Category {
    std::string id;
    std::wstring name;
    bool isVirtualAll = false;
    bool isSystem = false;
    bool isSpecialView = false;
};

enum class HideMode {
    EdgeAutoHide = 0,
    FloatingBall = 1
};

enum class DockSide {
    Left = 0,
    Right = 1
};

struct AppSettings {
    HideMode hideMode = HideMode::EdgeAutoHide;
    DockSide dockSide = DockSide::Right;
    int ballYPercent = 50;

    std::wstring backgroundImagePath;
    int windowOpacity = 70; // 0 = Win11 native Acrylic glass, 20..100 = window opacity over desktop (%)

    int drawerWidthDip = 700;   // 460..1600 (96-DPI DIPs)
    int drawerHeightDip = 460;  // 320..1100 (96-DPI DIPs)
    bool useCustomPosition = false;
    int customX = 0;
    int customY = 0;
};

class DesktopStore {
public:
    DesktopStore();
    ~DesktopStore();

    DesktopStore(const DesktopStore&) = delete;
    DesktopStore& operator=(const DesktopStore&) = delete;

    bool LoadConfig();
    bool SaveConfig() const;

    void ScanDesktop(int iconSize = 48);
    void ScanDrives(int iconSize = 48);
    void ScanRecentFolders(int iconSize = 48);
    void RecordFolderVisit(const std::wstring& folderPath, int iconSize = 48);

    const AppSettings& Settings() const { return settings_; }
    AppSettings& MutableSettings() { return settings_; }

    const std::vector<Category>& Categories() const { return categories_; }
    const std::vector<ShortcutItem>& Items() const { return items_; }
    const std::vector<ShortcutItem>& DriveItems() const { return driveItems_; }
    const std::vector<ShortcutItem>& RecentFolderItems() const { return recentFolderItems_; }

    std::vector<const ShortcutItem*> QueryItems(
        const std::string& categoryId,
        const std::wstring& searchQuery) const;
    int CountItemsInCategory(const std::string& categoryId) const;
    const Category* FindCategory(const std::string& categoryId) const;
    const ShortcutItem* FindItem(const std::string& itemId) const;

    bool LaunchItem(const ShortcutItem& item, bool asAdmin) const;
    bool OpenItemLocation(const ShortcutItem& item) const;

    bool AddExternalFile(const std::wstring& path, const std::string& categoryId, int iconSize = 48);
    bool RemoveCustomItem(const std::string& itemId);

    std::string AddCategory(const std::wstring& name);
    bool RenameCategory(const std::string& categoryId, const std::wstring& newName);
    bool DeleteCategory(const std::string& categoryId);
    bool MoveItemToCategory(const std::string& itemId, const std::string& categoryId);

    void StartWatcher(HWND notifyHwnd, UINT desktopMsg, UINT recentMsg);
    void StopWatcher();

    static IconBitmap LoadBackgroundImagePARGB(
        const std::wstring& path,
        int targetW,
        int targetH,
        int opacityPercent);

private:
    struct CustomItemEntry {
        std::wstring path;
        std::string categoryId;
    };

    struct FolderVisitStat {
        int count = 0;
        int64_t lastVisitUnix = 0;
    };

    struct WatcherContext {
        std::wstring userDesktop;
        std::wstring publicDesktop;
        std::wstring recentDir;
        HWND notifyHwnd = nullptr;
        UINT desktopMsg = 0;
        UINT recentMsg = 0;
        HANDLE stopEvent = nullptr;
    };

    static DWORD WINAPI WatcherThreadProc(LPVOID param);

    void EnsureDefaultCategories();
    std::string ResolveDefaultCategory(const std::wstring& ext, bool isDirectory) const;
    bool CategoryExists(const std::string& categoryId) const;
    std::wstring StripDisplayExtension(const std::wstring& filename, bool isDir, std::wstring* outExt) const;
    static IconBitmap ExtractIconPARGB(const std::wstring& path, int targetSize);

    std::wstring configFilePath_;
    std::wstring userDesktopPath_;
    std::wstring publicDesktopPath_;
    std::wstring recentFolderPath_;

    AppSettings settings_;
    std::vector<Category> categories_;
    std::vector<ShortcutItem> items_;
    std::vector<ShortcutItem> driveItems_;
    std::vector<ShortcutItem> recentFolderItems_;
    std::unordered_map<std::string, std::string> itemCategoryOverrides_;
    std::unordered_map<std::string, FolderVisitStat> folderVisits_;
    std::vector<CustomItemEntry> customEntries_;

    HANDLE watcherStopEvent_ = nullptr;
    HANDLE watcherThread_ = nullptr;
    WatcherContext* watcherCtx_ = nullptr;
};

} // namespace deskdrawer

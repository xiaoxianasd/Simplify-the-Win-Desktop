#include "desktop_store.h"

#include "win_compat.h"

#include <windows.h>
#include <objidl.h>
#include <shlobj.h>
#include <commoncontrols.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <gdiplus.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <map>
#include <unordered_set>

namespace deskdrawer {

namespace {

// MinGW 8.1.0 libuuid.a omits IID_IImageList, so define it locally.
static const GUID kIID_IImageList = {
    0x46eb5926, 0x582e, 0x4017, {0x9f, 0xdf, 0xe8, 0x99, 0x8d, 0xaa, 0x09, 0x50}
};

std::wstring GetKnownFolderString(REFKNOWNFOLDERID id) {
    PWSTR raw = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &raw)) && raw) {
        out = raw;
        CoTaskMemFree(raw);
    }
    return out;
}

std::wstring JoinPath(const std::wstring& dir, const std::wstring& leaf) {
    if (dir.empty()) {
        return leaf;
    }
    if (dir.back() == L'\\' || dir.back() == L'/') {
        return dir + leaf;
    }
    return dir + L"\\" + leaf;
}

void EnsureDirectoryTree(const std::wstring& dirPath) {
    if (dirPath.empty()) {
        return;
    }
    size_t pos = 0;
    if (dirPath.size() >= 2 && dirPath[1] == L':') {
        pos = 3;
    }
    while (pos <= dirPath.size()) {
        size_t slash = dirPath.find_first_of(L"\\/", pos);
        std::wstring sub = (slash == std::wstring::npos) ? dirPath : dirPath.substr(0, slash);
        if (!sub.empty()) {
            CreateDirectoryW(sub.c_str(), nullptr);
        }
        if (slash == std::wstring::npos) {
            break;
        }
        pos = slash + 1;
    }
}

bool FileOrDirExists(const std::wstring& path, bool* outIsDir = nullptr) {
    DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        return false;
    }
    if (outIsDir) {
        *outIsDir = (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
    }
    return true;
}

std::string MakeItemId(const std::wstring& path) {
    return WideToUtf8(ToLowerWide(path));
}

std::wstring NormalizeFolderPath(std::wstring path) {
    while (path.size() > 3 && (path.back() == L'\\' || path.back() == L'/')) {
        path.pop_back();
    }
    return path;
}

int64_t FileTimeToUnixSeconds(const FILETIME& ft) {
    ULARGE_INTEGER ui{};
    ui.LowPart = ft.dwLowDateTime;
    ui.HighPart = ft.dwHighDateTime;
    constexpr uint64_t kEpochDiff = 116444736000000000ULL;
    if (ui.QuadPart < kEpochDiff) {
        return 0;
    }
    return static_cast<int64_t>((ui.QuadPart - kEpochDiff) / 10000000ULL);
}

int64_t CurrentUnixSeconds() {
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    return FileTimeToUnixSeconds(ft);
}

std::wstring FormatCapacityCompact(uint64_t bytes) {
    double gb = static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0);
    wchar_t buf[32];
    if (gb >= 1000.0) {
        std::swprintf(buf, 32, L"%.1fT", gb / 1024.0);
    } else if (gb >= 100.0) {
        std::swprintf(buf, 32, L"%.0fG", gb);
    } else {
        std::swprintf(buf, 32, L"%.1fG", gb);
    }
    return buf;
}

bool IsUsableLocalFolder(const std::wstring& path, const std::wstring& userDesktop, const std::wstring& publicDesktop) {
    if (path.size() <= 3 || path[1] != L':' || (path[2] != L'\\' && path[2] != L'/')) {
        return false; // Skip network UNC paths and drive roots
    }
    DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || !(attrs & FILE_ATTRIBUTE_DIRECTORY)) {
        return false;
    }
    if ((attrs & FILE_ATTRIBUTE_HIDDEN) || (attrs & FILE_ATTRIBUTE_SYSTEM)) {
        return false;
    }
    std::wstring lower = ToLowerWide(path);
    if (!userDesktop.empty() && lower == ToLowerWide(NormalizeFolderPath(userDesktop))) {
        return false;
    }
    if (!publicDesktop.empty() && lower == ToLowerWide(NormalizeFolderPath(publicDesktop))) {
        return false;
    }
    const wchar_t* kNoise[] = {
        L"\\appdata\\",
        L"\\windows\\",
        L"\\programdata\\",
        L"\\$recycle.bin",
        L"\\inetcache\\",
        L"\\local\\temp"
    };
    for (const wchar_t* token : kNoise) {
        if (lower.find(token) != std::wstring::npos) {
            return false;
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
// Minimal zero-dependency UTF-8 JSON value parser & serializer
// ---------------------------------------------------------------------------
struct JsonValue {
    enum class Type { Null, Bool, Number, String, Array, Object };
    Type type = Type::Null;
    bool boolVal = false;
    double numVal = 0.0;
    std::string strVal;
    std::vector<JsonValue> arrVal;
    std::map<std::string, JsonValue> objVal;

    const JsonValue* Find(const std::string& key) const {
        if (type != Type::Object) {
            return nullptr;
        }
        auto it = objVal.find(key);
        return (it != objVal.end()) ? &it->second : nullptr;
    }
};

class JsonParser {
public:
    explicit JsonParser(const std::string& src) : src_(src), pos_(0) {}

    bool Parse(JsonValue& out) {
        SkipWs();
        if (!ParseValue(out)) {
            return false;
        }
        SkipWs();
        return pos_ == src_.size();
    }

private:
    const std::string& src_;
    size_t pos_;

    void SkipWs() {
        while (pos_ < src_.size()) {
            unsigned char c = static_cast<unsigned char>(src_[pos_]);
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    bool Match(const char* lit) {
        size_t len = std::strlen(lit);
        if (pos_ + len <= src_.size() && src_.compare(pos_, len, lit) == 0) {
            pos_ += len;
            return true;
        }
        return false;
    }

    static void AppendUtf8Codepoint(std::string& dst, uint32_t cp) {
        if (cp <= 0x7F) {
            dst.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FF) {
            dst.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
            dst.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp <= 0xFFFF) {
            dst.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
            dst.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            dst.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            dst.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
            dst.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            dst.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            dst.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }

    bool ParseHex4(uint32_t& out) {
        if (pos_ + 4 > src_.size()) {
            return false;
        }
        uint32_t val = 0;
        for (int i = 0; i < 4; ++i) {
            char c = src_[pos_++];
            val <<= 4;
            if (c >= '0' && c <= '9') {
                val |= static_cast<uint32_t>(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                val |= static_cast<uint32_t>(c - 'a' + 10);
            } else if (c >= 'A' && c <= 'F') {
                val |= static_cast<uint32_t>(c - 'A' + 10);
            } else {
                return false;
            }
        }
        out = val;
        return true;
    }

    bool ParseString(std::string& out) {
        if (pos_ >= src_.size() || src_[pos_] != '"') {
            return false;
        }
        ++pos_;
        out.clear();
        while (pos_ < src_.size()) {
            char c = src_[pos_++];
            if (c == '"') {
                return true;
            }
            if (c == '\\') {
                if (pos_ >= src_.size()) {
                    return false;
                }
                char esc = src_[pos_++];
                switch (esc) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    uint32_t cp = 0;
                    if (!ParseHex4(cp)) {
                        return false;
                    }
                    if (cp >= 0xD800 && cp <= 0xDBFF && pos_ + 2 <= src_.size() &&
                        src_[pos_] == '\\' && src_[pos_ + 1] == 'u') {
                        pos_ += 2;
                        uint32_t low = 0;
                        if (!ParseHex4(low)) {
                            return false;
                        }
                        if (low >= 0xDC00 && low <= 0xDFFF) {
                            cp = 0x10000 + (((cp - 0xD800) << 10) | (low - 0xDC00));
                        }
                    }
                    AppendUtf8Codepoint(out, cp);
                    break;
                }
                default:
                    return false;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool ParseNumber(double& out) {
        size_t start = pos_;
        if (pos_ < src_.size() && src_[pos_] == '-') {
            ++pos_;
        }
        if (pos_ >= src_.size() || !std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
            return false;
        }
        while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
            ++pos_;
        }
        if (pos_ < src_.size() && src_[pos_] == '.') {
            ++pos_;
            if (pos_ >= src_.size() || !std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
                return false;
            }
            while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
                ++pos_;
            }
        }
        if (pos_ < src_.size() && (src_[pos_] == 'e' || src_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < src_.size() && (src_[pos_] == '+' || src_[pos_] == '-')) {
                ++pos_;
            }
            if (pos_ >= src_.size() || !std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
                return false;
            }
            while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) {
                ++pos_;
            }
        }
        std::string token = src_.substr(start, pos_ - start);
        out = std::strtod(token.c_str(), nullptr);
        return true;
    }

    bool ParseValue(JsonValue& out) {
        SkipWs();
        if (pos_ >= src_.size()) {
            return false;
        }
        char c = src_[pos_];
        if (c == '"') {
            out = JsonValue{};
            out.type = JsonValue::Type::String;
            return ParseString(out.strVal);
        }
        if (c == '{') {
            out = JsonValue{};
            out.type = JsonValue::Type::Object;
            ++pos_;
            SkipWs();
            if (pos_ < src_.size() && src_[pos_] == '}') {
                ++pos_;
                return true;
            }
            while (true) {
                SkipWs();
                std::string key;
                if (!ParseString(key)) {
                    return false;
                }
                SkipWs();
                if (pos_ >= src_.size() || src_[pos_] != ':') {
                    return false;
                }
                ++pos_;
                JsonValue val;
                if (!ParseValue(val)) {
                    return false;
                }
                out.objVal[std::move(key)] = std::move(val);
                SkipWs();
                if (pos_ >= src_.size()) {
                    return false;
                }
                if (src_[pos_] == '}') {
                    ++pos_;
                    return true;
                }
                if (src_[pos_] != ',') {
                    return false;
                }
                ++pos_;
            }
        }
        if (c == '[') {
            out = JsonValue{};
            out.type = JsonValue::Type::Array;
            ++pos_;
            SkipWs();
            if (pos_ < src_.size() && src_[pos_] == ']') {
                ++pos_;
                return true;
            }
            while (true) {
                JsonValue elem;
                if (!ParseValue(elem)) {
                    return false;
                }
                out.arrVal.push_back(std::move(elem));
                SkipWs();
                if (pos_ >= src_.size()) {
                    return false;
                }
                if (src_[pos_] == ']') {
                    ++pos_;
                    return true;
                }
                if (src_[pos_] != ',') {
                    return false;
                }
                ++pos_;
            }
        }
        if (c == 't') {
            if (!Match("true")) {
                return false;
            }
            out = JsonValue{};
            out.type = JsonValue::Type::Bool;
            out.boolVal = true;
            return true;
        }
        if (c == 'f') {
            if (!Match("false")) {
                return false;
            }
            out = JsonValue{};
            out.type = JsonValue::Type::Bool;
            out.boolVal = false;
            return true;
        }
        if (c == 'n') {
            if (!Match("null")) {
                return false;
            }
            out = JsonValue{};
            out.type = JsonValue::Type::Null;
            return true;
        }
        out = JsonValue{};
        out.type = JsonValue::Type::Number;
        return ParseNumber(out.numVal);
    }
};

std::string EscapeJsonString(const std::string& s) {
    std::string out = "\"";
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                out += buf;
            } else {
                out.push_back(static_cast<char>(c));
            }
            break;
        }
    }
    out.push_back('"');
    return out;
}

bool ReadFileUtf8(const std::wstring& path, std::string& out) {
    HANDLE file = CreateFileW(
        path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(file, &sz) || sz.QuadPart <= 0 || sz.QuadPart > 8 * 1024 * 1024) {
        CloseHandle(file);
        return false;
    }
    out.resize(static_cast<size_t>(sz.QuadPart));
    DWORD readBytes = 0;
    BOOL ok = ReadFile(file, &out[0], static_cast<DWORD>(out.size()), &readBytes, nullptr);
    CloseHandle(file);
    if (!ok) {
        out.clear();
        return false;
    }
    out.resize(readBytes);
    return true;
}

bool WriteFileUtf8(const std::wstring& path, const std::string& data) {
    size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        EnsureDirectoryTree(path.substr(0, slash));
    }
    HANDLE file = CreateFileW(
        path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }
    DWORD written = 0;
    BOOL ok = WriteFile(file, data.data(), static_cast<DWORD>(data.size()), &written, nullptr);
    CloseHandle(file);
    return ok && written == data.size();
}

} // namespace

DesktopStore::DesktopStore() {
    userDesktopPath_ = GetKnownFolderString(FOLDERID_Desktop);
    publicDesktopPath_ = GetKnownFolderString(FOLDERID_PublicDesktop);
    recentFolderPath_ = GetKnownFolderString(FOLDERID_Recent);

    std::wstring localAppData = GetKnownFolderString(FOLDERID_LocalAppData);
    if (!localAppData.empty()) {
        configFilePath_ = JoinPath(JoinPath(localAppData, L"DeskDrawer"), L"config.json");
    } else {
        configFilePath_ = L"config.json";
    }

    EnsureDefaultCategories();
}

DesktopStore::~DesktopStore() {
    StopWatcher();
}

void DesktopStore::EnsureDefaultCategories() {
    if (categories_.empty()) {
        categories_.push_back({"all", L"全部", true, true, true});
        categories_.push_back({"drives", L"本地磁盘", false, true, true});
        categories_.push_back({"recent_folders", L"近期常访", false, true, true});
        categories_.push_back({"apps", L"应用", false, true, false});
        categories_.push_back({"games_web", L"快捷/网址", false, true, false});
        categories_.push_back({"files", L"文件与目录", false, true, false});
        return;
    }

    for (auto& c : categories_) {
        if (c.id == "all" || c.id == "drives" || c.id == "recent_folders") {
            c.isSystem = true;
            c.isSpecialView = true;
        }
        if (c.id == "all") {
            c.isVirtualAll = true;
        }
    }

    auto findIndex = [&](const std::string& id) -> int {
        for (size_t i = 0; i < categories_.size(); ++i) {
            if (categories_[i].id == id) {
                return static_cast<int>(i);
            }
        }
        return -1;
    };

    if (findIndex("all") < 0) {
        categories_.insert(categories_.begin(), {"all", L"全部", true, true, true});
    }
    if (findIndex("drives") < 0) {
        int allIdx = findIndex("all");
        categories_.insert(
            categories_.begin() + (allIdx >= 0 ? allIdx + 1 : 0),
            {"drives", L"本地磁盘", false, true, true});
    }
    if (findIndex("recent_folders") < 0) {
        int drivesIdx = findIndex("drives");
        categories_.insert(
            categories_.begin() + (drivesIdx >= 0 ? drivesIdx + 1 : 1),
            {"recent_folders", L"近期常访", false, true, true});
    }
}

bool DesktopStore::CategoryExists(const std::string& categoryId) const {
    for (const auto& c : categories_) {
        if (c.id == categoryId) {
            return true;
        }
    }
    return false;
}

bool DesktopStore::LoadConfig() {
    std::string raw;
    if (!ReadFileUtf8(configFilePath_, raw)) {
        EnsureDefaultCategories();
        return false;
    }
    JsonValue root;
    JsonParser parser(raw);
    if (!parser.Parse(root) || root.type != JsonValue::Type::Object) {
        EnsureDefaultCategories();
        return false;
    }

    if (const JsonValue* s = root.Find("settings")) {
        if (const JsonValue* hm = s->Find("hideMode")) {
            settings_.hideMode = (hm->strVal == "ball") ? HideMode::FloatingBall : HideMode::EdgeAutoHide;
        }
        if (const JsonValue* ds = s->Find("dockSide")) {
            settings_.dockSide = (ds->strVal == "left") ? DockSide::Left : DockSide::Right;
        }
        if (const JsonValue* by = s->Find("ballYPercent")) {
            int pct = static_cast<int>(by->numVal);
            settings_.ballYPercent = (std::max)(5, (std::min)(95, pct));
        }
        if (const JsonValue* bgPath = s->Find("backgroundImagePath")) {
            if (bgPath->type == JsonValue::Type::String) {
                settings_.backgroundImagePath = Utf8ToWide(bgPath->strVal);
            }
        }
        if (const JsonValue* wo = s->Find("windowOpacity")) {
            if (wo->type == JsonValue::Type::Number) {
                int op = static_cast<int>(wo->numVal);
                settings_.windowOpacity = (op <= 0) ? 0 : (std::max)(20, (std::min)(100, op));
            }
        }
        if (const JsonValue* dw = s->Find("drawerWidthDip")) {
            if (dw->type == JsonValue::Type::Number) {
                int w = static_cast<int>(dw->numVal);
                settings_.drawerWidthDip = (std::max)(460, (std::min)(1600, w));
            }
        }
        if (const JsonValue* dh = s->Find("drawerHeightDip")) {
            if (dh->type == JsonValue::Type::Number) {
                int h = static_cast<int>(dh->numVal);
                settings_.drawerHeightDip = (std::max)(320, (std::min)(1100, h));
            }
        }
        if (const JsonValue* ucp = s->Find("useCustomPosition")) {
            if (ucp->type == JsonValue::Type::Bool) {
                settings_.useCustomPosition = ucp->boolVal;
            }
        }
        if (const JsonValue* cx = s->Find("customX")) {
            if (cx->type == JsonValue::Type::Number) {
                settings_.customX = static_cast<int>(cx->numVal);
            }
        }
        if (const JsonValue* cy = s->Find("customY")) {
            if (cy->type == JsonValue::Type::Number) {
                settings_.customY = static_cast<int>(cy->numVal);
            }
        }
    }

    if (const JsonValue* cats = root.Find("categories")) {
        if (cats->type == JsonValue::Type::Array && !cats->arrVal.empty()) {
            categories_.clear();
            for (const auto& entry : cats->arrVal) {
                const JsonValue* idV = entry.Find("id");
                const JsonValue* nameV = entry.Find("name");
                if (!idV || !nameV || idV->strVal.empty() || nameV->strVal.empty()) {
                    continue;
                }
                Category cat;
                cat.id = idV->strVal;
                cat.name = Utf8ToWide(nameV->strVal);
                if (const JsonValue* va = entry.Find("isVirtualAll")) {
                    cat.isVirtualAll = va->boolVal;
                }
                if (const JsonValue* sys = entry.Find("isSystem")) {
                    cat.isSystem = sys->boolVal;
                }
                categories_.push_back(std::move(cat));
            }
        }
    }
    EnsureDefaultCategories();

    itemCategoryOverrides_.clear();
    if (const JsonValue* mapV = root.Find("itemCategories")) {
        if (mapV->type == JsonValue::Type::Object) {
            for (const auto& kv : mapV->objVal) {
                if (!kv.second.strVal.empty()) {
                    itemCategoryOverrides_[kv.first] = kv.second.strVal;
                }
            }
        }
    }

    customEntries_.clear();
    if (const JsonValue* custV = root.Find("customItems")) {
        if (custV->type == JsonValue::Type::Array) {
            for (const auto& entry : custV->arrVal) {
                const JsonValue* pathV = entry.Find("path");
                const JsonValue* catV = entry.Find("categoryId");
                if (!pathV || pathV->strVal.empty()) {
                    continue;
                }
                CustomItemEntry ce;
                ce.path = Utf8ToWide(pathV->strVal);
                ce.categoryId = (catV && !catV->strVal.empty()) ? catV->strVal : "apps";
                customEntries_.push_back(std::move(ce));
            }
        }
    }

    folderVisits_.clear();
    if (const JsonValue* fvV = root.Find("folderVisits")) {
        if (fvV->type == JsonValue::Type::Object) {
            for (const auto& kv : fvV->objVal) {
                if (kv.second.type != JsonValue::Type::Object) {
                    continue;
                }
                FolderVisitStat st;
                if (const JsonValue* cnt = kv.second.Find("count")) {
                    st.count = (std::max)(0, static_cast<int>(cnt->numVal));
                }
                if (const JsonValue* ts = kv.second.Find("lastVisit")) {
                    st.lastVisitUnix = static_cast<int64_t>(ts->numVal);
                }
                if (st.count > 0) {
                    folderVisits_[kv.first] = st;
                }
            }
        }
    }
    return true;
}

bool DesktopStore::SaveConfig() const {
    std::string out;
    out.reserve(4096);
    out += "{\n";
    out += "  \"settings\": {\n";
    out += std::string("    \"hideMode\": \"") +
           (settings_.hideMode == HideMode::FloatingBall ? "ball" : "edge") + "\",\n";
    out += std::string("    \"dockSide\": \"") +
           (settings_.dockSide == DockSide::Left ? "left" : "right") + "\",\n";
    out += "    \"ballYPercent\": " + std::to_string(settings_.ballYPercent) + ",\n";
    out += "    \"backgroundImagePath\": " + EscapeJsonString(WideToUtf8(settings_.backgroundImagePath)) + ",\n";
    out += "    \"windowOpacity\": " + std::to_string(settings_.windowOpacity) + ",\n";
    out += "    \"drawerWidthDip\": " + std::to_string(settings_.drawerWidthDip) + ",\n";
    out += "    \"drawerHeightDip\": " + std::to_string(settings_.drawerHeightDip) + ",\n";
    out += std::string("    \"useCustomPosition\": ") + (settings_.useCustomPosition ? "true" : "false") + ",\n";
    out += "    \"customX\": " + std::to_string(settings_.customX) + ",\n";
    out += "    \"customY\": " + std::to_string(settings_.customY) + "\n";
    out += "  },\n";

    out += "  \"categories\": [\n";
    for (size_t i = 0; i < categories_.size(); ++i) {
        const auto& c = categories_[i];
        out += "    { \"id\": " + EscapeJsonString(c.id) +
               ", \"name\": " + EscapeJsonString(WideToUtf8(c.name)) +
               ", \"isVirtualAll\": " + (c.isVirtualAll ? "true" : "false") +
               ", \"isSystem\": " + (c.isSystem ? "true" : "false") + " }";
        if (i + 1 < categories_.size()) {
            out += ",";
        }
        out += "\n";
    }
    out += "  ],\n";

    out += "  \"itemCategories\": {\n";
    size_t idx = 0;
    for (const auto& kv : itemCategoryOverrides_) {
        out += "    " + EscapeJsonString(kv.first) + ": " + EscapeJsonString(kv.second);
        if (++idx < itemCategoryOverrides_.size()) {
            out += ",";
        }
        out += "\n";
    }
    out += "  },\n";

    out += "  \"customItems\": [\n";
    for (size_t i = 0; i < customEntries_.size(); ++i) {
        out += "    { \"path\": " + EscapeJsonString(WideToUtf8(customEntries_[i].path)) +
               ", \"categoryId\": " + EscapeJsonString(customEntries_[i].categoryId) + " }";
        if (i + 1 < customEntries_.size()) {
            out += ",";
        }
        out += "\n";
    }
    out += "  ],\n";

    out += "  \"folderVisits\": {\n";
    size_t fvIdx = 0;
    for (const auto& kv : folderVisits_) {
        out += "    " + EscapeJsonString(kv.first) +
               ": { \"count\": " + std::to_string(kv.second.count) +
               ", \"lastVisit\": " + std::to_string(kv.second.lastVisitUnix) + " }";
        if (++fvIdx < folderVisits_.size()) {
            out += ",";
        }
        out += "\n";
    }
    out += "  }\n";
    out += "}\n";

    return WriteFileUtf8(configFilePath_, out);
}

std::wstring DesktopStore::StripDisplayExtension(
    const std::wstring& filename, bool isDir, std::wstring* outExt) const {
    if (isDir) {
        if (outExt) {
            outExt->clear();
        }
        return filename;
    }
    size_t dot = filename.find_last_of(L'.');
    if (dot == std::wstring::npos || dot == 0) {
        if (outExt) {
            outExt->clear();
        }
        return filename;
    }
    std::wstring ext = ToLowerWide(filename.substr(dot));
    if (outExt) {
        *outExt = ext;
    }
    if (ext == L".lnk" || ext == L".url" || ext == L".exe") {
        return filename.substr(0, dot);
    }
    return filename;
}

std::string DesktopStore::ResolveDefaultCategory(const std::wstring& ext, bool isDirectory) const {
    if (!isDirectory) {
        if (ext == L".lnk" || ext == L".exe" || ext == L".msi" || ext == L".bat" || ext == L".cmd") {
            return CategoryExists("apps") ? "apps" : categories_.front().id;
        }
        if (ext == L".url" || ext == L".website") {
            return CategoryExists("games_web") ? "games_web" : "apps";
        }
    }
    return CategoryExists("files") ? "files" : categories_.front().id;
}

IconBitmap DesktopStore::ExtractIconPARGB(const std::wstring& path, int targetSize) {
    IconBitmap result;
    if (targetSize <= 0) {
        targetSize = 48;
    }

    HICON hIcon = nullptr;
    SHFILEINFOW sfi{};
    if (SHGetFileInfoW(path.c_str(), 0, &sfi, sizeof(sfi), SHGFI_SYSICONINDEX)) {
        IImageList* imgList = nullptr;
        if (SUCCEEDED(SHGetImageList(SHIL_EXTRALARGE, kIID_IImageList, reinterpret_cast<void**>(&imgList))) &&
            imgList) {
            imgList->GetIcon(sfi.iIcon, ILD_TRANSPARENT, &hIcon);
            imgList->Release();
        }
    }
    if (!hIcon) {
        SHFILEINFOW sfiFallback{};
        if (SHGetFileInfoW(path.c_str(), 0, &sfiFallback, sizeof(sfiFallback), SHGFI_ICON | SHGFI_LARGEICON)) {
            hIcon = sfiFallback.hIcon;
        }
    }
    if (!hIcon) {
        return result;
    }

    ICONINFO ii{};
    if (!GetIconInfo(hIcon, &ii)) {
        DestroyIcon(hIcon);
        return result;
    }

    int srcW = 0;
    int srcH = 0;
    std::vector<uint8_t> srcPixels;

    HDC screenDc = GetDC(nullptr);
    if (ii.hbmColor) {
        BITMAP bm{};
        if (GetObjectW(ii.hbmColor, sizeof(bm), &bm) && bm.bmWidth > 0 && bm.bmHeight > 0) {
            srcW = bm.bmWidth;
            srcH = bm.bmHeight;
            srcPixels.assign(static_cast<size_t>(srcW) * srcH * 4, 0);

            BITMAPINFO bmi{};
            bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth = srcW;
            bmi.bmiHeader.biHeight = -srcH; // top-down
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = BI_RGB;

            if (GetDIBits(screenDc, ii.hbmColor, 0, srcH, srcPixels.data(), &bmi, DIB_RGB_COLORS)) {
                bool hasAlpha = false;
                size_t total = static_cast<size_t>(srcW) * srcH;
                for (size_t i = 0; i < total; ++i) {
                    if (srcPixels[i * 4 + 3] != 0) {
                        hasAlpha = true;
                        break;
                    }
                }
                if (hasAlpha) {
                    for (size_t i = 0; i < total; ++i) {
                        uint8_t* px = &srcPixels[i * 4];
                        uint32_t a = px[3];
                        px[0] = static_cast<uint8_t>((px[0] * a + 127) / 255);
                        px[1] = static_cast<uint8_t>((px[1] * a + 127) / 255);
                        px[2] = static_cast<uint8_t>((px[2] * a + 127) / 255);
                    }
                } else if (ii.hbmMask) {
                    std::vector<uint8_t> maskPixels(total * 4, 0);
                    if (GetDIBits(screenDc, ii.hbmMask, 0, srcH, maskPixels.data(), &bmi, DIB_RGB_COLORS)) {
                        for (size_t i = 0; i < total; ++i) {
                            bool transparent = (maskPixels[i * 4] != 0);
                            if (transparent) {
                                srcPixels[i * 4 + 0] = 0;
                                srcPixels[i * 4 + 1] = 0;
                                srcPixels[i * 4 + 2] = 0;
                                srcPixels[i * 4 + 3] = 0;
                            } else {
                                srcPixels[i * 4 + 3] = 255;
                            }
                        }
                    }
                }
            }
        }
    } else if (ii.hbmMask) {
        BITMAP bm{};
        if (GetObjectW(ii.hbmMask, sizeof(bm), &bm) && bm.bmWidth > 0 && bm.bmHeight >= 2) {
            srcW = bm.bmWidth;
            srcH = bm.bmHeight / 2;
            size_t fullH = static_cast<size_t>(bm.bmHeight);
            std::vector<uint8_t> maskData(static_cast<size_t>(srcW) * fullH * 4, 0);

            BITMAPINFO bmi{};
            bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth = srcW;
            bmi.bmiHeader.biHeight = -static_cast<LONG>(fullH);
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = BI_RGB;

            if (GetDIBits(screenDc, ii.hbmMask, 0, static_cast<UINT>(fullH), maskData.data(), &bmi, DIB_RGB_COLORS)) {
                size_t total = static_cast<size_t>(srcW) * srcH;
                srcPixels.assign(total * 4, 0);
                for (size_t i = 0; i < total; ++i) {
                    uint8_t andVal = maskData[i * 4];
                    uint8_t xorVal = maskData[(total + i) * 4];
                    if (andVal == 0) {
                        uint8_t c = xorVal ? 255 : 0;
                        srcPixels[i * 4 + 0] = c;
                        srcPixels[i * 4 + 1] = c;
                        srcPixels[i * 4 + 2] = c;
                        srcPixels[i * 4 + 3] = 255;
                    }
                }
            }
        }
    }
    if (screenDc) {
        ReleaseDC(nullptr, screenDc);
    }
    if (ii.hbmColor) {
        DeleteObject(ii.hbmColor);
    }
    if (ii.hbmMask) {
        DeleteObject(ii.hbmMask);
    }
    DestroyIcon(hIcon);

    if (srcW <= 0 || srcH <= 0 || srcPixels.empty()) {
        return result;
    }

    if (srcW == targetSize && srcH == targetSize) {
        result.width = srcW;
        result.height = srcH;
        result.pixels = std::move(srcPixels);
        return result;
    }

    result.width = targetSize;
    result.height = targetSize;
    result.pixels.assign(static_cast<size_t>(targetSize) * targetSize * 4, 0);

    Gdiplus::Bitmap srcBmp(srcW, srcH, srcW * 4, PixelFormat32bppPARGB, srcPixels.data());
    Gdiplus::Bitmap dstBmp(targetSize, targetSize, targetSize * 4, PixelFormat32bppPARGB, result.pixels.data());
    Gdiplus::Graphics g(&dstBmp);
    g.SetCompositingMode(Gdiplus::CompositingModeSourceCopy);
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
    g.DrawImage(&srcBmp, 0, 0, targetSize, targetSize);
    return result;
}

IconBitmap DesktopStore::LoadBackgroundImagePARGB(
    const std::wstring& path,
    int targetW,
    int targetH,
    int opacityPercent) {
    IconBitmap result;
    if (path.empty() || targetW <= 0 || targetH <= 0) {
        return result;
    }

    int clampedOpacity = (std::max)(15, (std::min)(100, opacityPercent));
    {
        Gdiplus::Image img(path.c_str());
        if (img.GetLastStatus() != Gdiplus::Ok) {
            return result;
        }
        int srcW = static_cast<int>(img.GetWidth());
        int srcH = static_cast<int>(img.GetHeight());
        if (srcW <= 0 || srcH <= 0) {
            return result;
        }

        double srcAspect = static_cast<double>(srcW) / static_cast<double>(srcH);
        double dstAspect = static_cast<double>(targetW) / static_cast<double>(targetH);
        Gdiplus::REAL cropX = 0.0f;
        Gdiplus::REAL cropY = 0.0f;
        Gdiplus::REAL cropW = static_cast<Gdiplus::REAL>(srcW);
        Gdiplus::REAL cropH = static_cast<Gdiplus::REAL>(srcH);
        if (srcAspect > dstAspect) {
            cropW = static_cast<Gdiplus::REAL>(srcH * dstAspect);
            cropX = (static_cast<Gdiplus::REAL>(srcW) - cropW) * 0.5f;
        } else if (srcAspect < dstAspect) {
            cropH = static_cast<Gdiplus::REAL>(srcW / dstAspect);
            cropY = (static_cast<Gdiplus::REAL>(srcH) - cropH) * 0.5f;
        }

        result.width = targetW;
        result.height = targetH;
        result.pixels.assign(static_cast<size_t>(targetW) * targetH * 4, 0);

        Gdiplus::Bitmap dstBmp(
            targetW, targetH, targetW * 4, PixelFormat32bppPARGB, result.pixels.data());
        Gdiplus::Graphics g(&dstBmp);
        g.SetCompositingMode(Gdiplus::CompositingModeSourceCopy);
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
        g.DrawImage(
            &img,
            Gdiplus::RectF(0.0f, 0.0f, static_cast<Gdiplus::REAL>(targetW), static_cast<Gdiplus::REAL>(targetH)),
            cropX, cropY, cropW, cropH,
            Gdiplus::UnitPixel);
    }

    if (clampedOpacity < 100) {
        uint32_t alphaScale = static_cast<uint32_t>((clampedOpacity * 255 + 50) / 100);
        size_t totalPixels = static_cast<size_t>(targetW) * targetH;
        for (size_t i = 0; i < totalPixels; ++i) {
            uint8_t* px = &result.pixels[i * 4];
            px[0] = static_cast<uint8_t>((px[0] * alphaScale + 127) / 255);
            px[1] = static_cast<uint8_t>((px[1] * alphaScale + 127) / 255);
            px[2] = static_cast<uint8_t>((px[2] * alphaScale + 127) / 255);
            px[3] = static_cast<uint8_t>((px[3] * alphaScale + 127) / 255);
        }
    }
    return result;
}

void DesktopStore::ScanDesktop(int iconSize) {
    // Reuse cached icons across rescans so watcher updates don't re-decode everything.
    std::unordered_map<std::string, IconBitmap> iconCache;
    for (auto& old : items_) {
        if (!old.icon.pixels.empty()) {
            iconCache[old.id] = std::move(old.icon);
        }
    }
    items_.clear();

    std::unordered_set<std::string> seenIds;

    auto addItemFromPath = [&](const std::wstring& fullPath,
                               const std::wstring& filename,
                               bool isDir,
                               bool isCustom,
                               const std::string& explicitCat) {
        std::string id = MakeItemId(fullPath);
        if (seenIds.count(id)) {
            return;
        }
        seenIds.insert(id);

        ShortcutItem item;
        item.id = id;
        item.fullPath = fullPath;
        item.isDirectory = isDir;
        item.isCustomAdded = isCustom;
        item.name = StripDisplayExtension(filename, isDir, &item.extension);

        auto ovIt = itemCategoryOverrides_.find(id);
        const Category* ovCat = (ovIt != itemCategoryOverrides_.end()) ? FindCategory(ovIt->second) : nullptr;
        const Category* expCat = !explicitCat.empty() ? FindCategory(explicitCat) : nullptr;
        if (ovCat && !ovCat->isSpecialView) {
            item.categoryId = ovIt->second;
        } else if (expCat && !expCat->isSpecialView) {
            item.categoryId = explicitCat;
        } else {
            item.categoryId = ResolveDefaultCategory(item.extension, item.isDirectory);
        }

        auto cacheIt = iconCache.find(id);
        if (cacheIt != iconCache.end() && cacheIt->second.width == iconSize) {
            item.icon = std::move(cacheIt->second);
        } else {
            item.icon = ExtractIconPARGB(fullPath, iconSize);
        }
        items_.push_back(std::move(item));
    };

    auto scanDir = [&](const std::wstring& dir) {
        if (dir.empty()) {
            return;
        }
        std::wstring pattern = JoinPath(dir, L"*");
        WIN32_FIND_DATAW fd{};
        HANDLE hFind = FindFirstFileW(pattern.c_str(), &fd);
        if (hFind == INVALID_HANDLE_VALUE) {
            return;
        }
        do {
            std::wstring fname = fd.cFileName;
            if (fname == L"." || fname == L"..") {
                continue;
            }
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) ||
                (fd.dwFileAttributes & FILE_ATTRIBUTE_SYSTEM)) {
                continue;
            }
            if (_wcsicmp(fname.c_str(), L"desktop.ini") == 0) {
                continue;
            }
            bool isDir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            addItemFromPath(JoinPath(dir, fname), fname, isDir, false, "");
        } while (FindNextFileW(hFind, &fd));
        FindClose(hFind);
    };

    scanDir(userDesktopPath_);
    if (_wcsicmp(userDesktopPath_.c_str(), publicDesktopPath_.c_str()) != 0) {
        scanDir(publicDesktopPath_);
    }

    for (const auto& ce : customEntries_) {
        bool isDir = false;
        if (!FileOrDirExists(ce.path, &isDir)) {
            continue;
        }
        size_t slash = ce.path.find_last_of(L"\\/");
        std::wstring fname = (slash == std::wstring::npos) ? ce.path : ce.path.substr(slash + 1);
        addItemFromPath(ce.path, fname, isDir, true, ce.categoryId);
    }

    std::sort(items_.begin(), items_.end(), [](const ShortcutItem& a, const ShortcutItem& b) {
        if (a.isDirectory != b.isDirectory) {
            return a.isDirectory < b.isDirectory; // Apps/shortcuts first, directories after
        }
        return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
    });
}

void DesktopStore::ScanDrives(int iconSize) {
    std::unordered_map<std::string, IconBitmap> iconCache;
    for (auto& old : driveItems_) {
        if (!old.icon.pixels.empty()) {
            iconCache[old.id] = std::move(old.icon);
        }
    }
    driveItems_.clear();

    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if (!(mask & (1u << i))) {
            continue;
        }
        wchar_t driveRoot[4] = {static_cast<wchar_t>(L'A' + i), L':', L'\\', L'\0'};
        UINT dtype = GetDriveTypeW(driveRoot);
        if (dtype != DRIVE_FIXED && dtype != DRIVE_REMOVABLE && dtype != DRIVE_REMOTE) {
            continue;
        }

        ULARGE_INTEGER freeAvail{};
        ULARGE_INTEGER totalBytes{};
        ULARGE_INTEGER totalFree{};
        if (!GetDiskFreeSpaceExW(driveRoot, &freeAvail, &totalBytes, &totalFree) ||
            totalBytes.QuadPart == 0) {
            continue;
        }

        wchar_t volName[MAX_PATH]{};
        GetVolumeInformationW(driveRoot, volName, MAX_PATH, nullptr, nullptr, nullptr, nullptr, 0);
        std::wstring label = volName[0] != L'\0'
                                 ? std::wstring(volName)
                                 : (dtype == DRIVE_REMOVABLE ? L"可移动磁盘" : L"本地磁盘");

        ShortcutItem item;
        item.id = MakeItemId(driveRoot);
        item.fullPath = driveRoot;
        item.name = std::wstring(1, static_cast<wchar_t>(L'A' + i)) + L": " + label;
        item.subtitle = L"剩 " + FormatCapacityCompact(freeAvail.QuadPart) +
                        L" / " + FormatCapacityCompact(totalBytes.QuadPart);
        uint64_t used = (totalBytes.QuadPart > freeAvail.QuadPart)
                            ? (totalBytes.QuadPart - freeAvail.QuadPart)
                            : 0;
        int pct = static_cast<int>((used * 100ULL) / totalBytes.QuadPart);
        item.usagePercent = (std::max)(0, (std::min)(100, pct));
        item.categoryId = "drives";
        item.isDirectory = true;
        item.isVirtualItem = true;

        auto cacheIt = iconCache.find(item.id);
        if (cacheIt != iconCache.end() && cacheIt->second.width == iconSize) {
            item.icon = std::move(cacheIt->second);
        } else {
            item.icon = ExtractIconPARGB(driveRoot, iconSize);
        }
        driveItems_.push_back(std::move(item));
    }
}

void DesktopStore::ScanRecentFolders(int iconSize) {
    std::unordered_map<std::string, IconBitmap> iconCache;
    for (auto& old : recentFolderItems_) {
        if (!old.icon.pixels.empty()) {
            iconCache[old.id] = std::move(old.icon);
        }
    }
    recentFolderItems_.clear();

    struct FolderCandidate {
        std::wstring path;
        double freqScore = 0.0;
        int64_t lastUnix = 0;
    };
    std::unordered_map<std::string, FolderCandidate> candidates;

    auto upsertCandidate = [&](const std::wstring& rawPath, double addScore, int64_t unixTime) {
        std::wstring norm = NormalizeFolderPath(rawPath);
        if (!IsUsableLocalFolder(norm, userDesktopPath_, publicDesktopPath_)) {
            return;
        }
        std::string id = MakeItemId(norm);
        auto& cand = candidates[id];
        if (cand.path.empty()) {
            cand.path = norm;
        }
        cand.freqScore += addScore;
        if (unixTime > cand.lastUnix) {
            cand.lastUnix = unixTime;
        }
    };

    // 1. Scan newest 120 .lnk items from Windows Recent without calling IShellLink::Resolve.
    if (!recentFolderPath_.empty()) {
        struct RecentLnkFile {
            std::wstring path;
            int64_t mtimeUnix = 0;
        };
        std::vector<RecentLnkFile> lnkFiles;
        std::wstring pattern = JoinPath(recentFolderPath_, L"*.lnk");
        WIN32_FIND_DATAW fd{};
        HANDLE hFind = FindFirstFileW(pattern.c_str(), &fd);
        if (hFind != INVALID_HANDLE_VALUE) {
            do {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                    continue;
                }
                lnkFiles.push_back({
                    JoinPath(recentFolderPath_, fd.cFileName),
                    FileTimeToUnixSeconds(fd.ftLastWriteTime)
                });
            } while (FindNextFileW(hFind, &fd));
            FindClose(hFind);
        }

        std::sort(lnkFiles.begin(), lnkFiles.end(), [](const RecentLnkFile& a, const RecentLnkFile& b) {
            return a.mtimeUnix > b.mtimeUnix;
        });
        if (lnkFiles.size() > 120) {
            lnkFiles.resize(120);
        }

        IShellLinkW* psl = nullptr;
        if (SUCCEEDED(CoCreateInstance(
                CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                IID_IShellLinkW, reinterpret_cast<void**>(&psl))) && psl) {
            IPersistFile* ppf = nullptr;
            if (SUCCEEDED(psl->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&ppf))) && ppf) {
                for (const auto& entry : lnkFiles) {
                    if (FAILED(ppf->Load(entry.path.c_str(), STGM_READ))) {
                        continue;
                    }
                    wchar_t target[MAX_PATH]{};
                    if (FAILED(psl->GetPath(target, MAX_PATH, nullptr, 0)) || target[0] == L'\0') {
                        continue;
                    }
                    std::wstring targetStr(target);
                    DWORD attrs = GetFileAttributesW(targetStr.c_str());
                    if (attrs == INVALID_FILE_ATTRIBUTES) {
                        continue;
                    }
                    if (attrs & FILE_ATTRIBUTE_DIRECTORY) {
                        upsertCandidate(targetStr, 3.0, entry.mtimeUnix);
                    } else {
                        size_t slash = targetStr.find_last_of(L"\\/");
                        if (slash != std::wstring::npos) {
                            upsertCandidate(targetStr.substr(0, slash), 1.0, entry.mtimeUnix);
                        }
                    }
                }
                ppf->Release();
            }
            psl->Release();
        }
    }

    // 2. Merge DeskDrawer's own recorded folder visit frequencies.
    for (const auto& kv : folderVisits_) {
        if (kv.second.count <= 0) {
            continue;
        }
        std::wstring path = Utf8ToWide(kv.first);
        upsertCandidate(path, static_cast<double>(kv.second.count) * 4.0, kv.second.lastVisitUnix);
    }

    // 3. Rank by combined frequency + recency and keep top 24 folders.
    int64_t nowUnix = CurrentUnixSeconds();
    struct RankedFolder {
        std::string id;
        std::wstring path;
        double score = 0.0;
    };
    std::vector<RankedFolder> ranked;
    ranked.reserve(candidates.size());
    for (const auto& kv : candidates) {
        double ageHours = (nowUnix > kv.second.lastUnix)
                              ? static_cast<double>(nowUnix - kv.second.lastUnix) / 3600.0
                              : 0.0;
        double recencyBoost = 20.0 / (1.0 + ageHours / 12.0);
        ranked.push_back({kv.first, kv.second.path, kv.second.freqScore + recencyBoost});
    }
    std::sort(ranked.begin(), ranked.end(), [](const RankedFolder& a, const RankedFolder& b) {
        if (a.score != b.score) {
            return a.score > b.score;
        }
        return _wcsicmp(a.path.c_str(), b.path.c_str()) < 0;
    });
    if (ranked.size() > 24) {
        ranked.resize(24);
    }

    for (const auto& rf : ranked) {
        ShortcutItem item;
        item.id = rf.id;
        item.fullPath = rf.path;
        size_t slash = rf.path.find_last_of(L"\\/");
        if (slash != std::wstring::npos && slash + 1 < rf.path.size()) {
            item.name = rf.path.substr(slash + 1);
            item.subtitle = (slash == 2 && rf.path[1] == L':')
                                ? rf.path.substr(0, 3)
                                : rf.path.substr(0, slash);
        } else {
            item.name = rf.path;
        }
        item.categoryId = "recent_folders";
        item.isDirectory = true;
        item.isVirtualItem = true;

        auto cacheIt = iconCache.find(item.id);
        if (cacheIt != iconCache.end() && cacheIt->second.width == iconSize) {
            item.icon = std::move(cacheIt->second);
        } else {
            item.icon = ExtractIconPARGB(rf.path, iconSize);
        }
        recentFolderItems_.push_back(std::move(item));
    }
}

void DesktopStore::RecordFolderVisit(const std::wstring& folderPath, int iconSize) {
    std::wstring norm = NormalizeFolderPath(folderPath);
    if (norm.size() <= 3) {
        return; // Drive roots belong to Drives view, not Recent Folders
    }
    DWORD attrs = GetFileAttributesW(norm.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || !(attrs & FILE_ATTRIBUTE_DIRECTORY)) {
        return;
    }
    std::string id = MakeItemId(norm);
    auto& st = folderVisits_[id];
    ++st.count;
    st.lastVisitUnix = CurrentUnixSeconds();
    SaveConfig();
    ScanRecentFolders(iconSize);
}

std::vector<const ShortcutItem*> DesktopStore::QueryItems(
    const std::string& categoryId,
    const std::wstring& searchQuery) const {
    std::vector<const ShortcutItem*> out;
    std::wstring qLower = ToLowerWide(searchQuery);

    if (categoryId == "drives") {
        for (const auto& item : driveItems_) {
            if (!qLower.empty()) {
                std::wstring nLower = ToLowerWide(item.name);
                std::wstring sLower = ToLowerWide(item.subtitle);
                if (nLower.find(qLower) == std::wstring::npos &&
                    sLower.find(qLower) == std::wstring::npos) {
                    continue;
                }
            }
            out.push_back(&item);
        }
        return out;
    }

    if (categoryId == "recent_folders") {
        for (const auto& item : recentFolderItems_) {
            if (!qLower.empty()) {
                std::wstring nLower = ToLowerWide(item.name);
                std::wstring sLower = ToLowerWide(item.subtitle);
                if (nLower.find(qLower) == std::wstring::npos &&
                    sLower.find(qLower) == std::wstring::npos) {
                    continue;
                }
            }
            out.push_back(&item);
        }
        return out;
    }

    bool showAll = categoryId.empty() || categoryId == "all" || !CategoryExists(categoryId);

    for (const auto& item : items_) {
        if (!showAll && item.categoryId != categoryId) {
            continue;
        }
        if (!qLower.empty()) {
            std::wstring nameLower = ToLowerWide(item.name);
            if (nameLower.find(qLower) == std::wstring::npos) {
                continue;
            }
        }
        out.push_back(&item);
    }
    return out;
}

int DesktopStore::CountItemsInCategory(const std::string& categoryId) const {
    if (categoryId == "all") {
        return static_cast<int>(items_.size());
    }
    if (categoryId == "drives") {
        return static_cast<int>(driveItems_.size());
    }
    if (categoryId == "recent_folders") {
        return static_cast<int>(recentFolderItems_.size());
    }
    int count = 0;
    for (const auto& item : items_) {
        if (item.categoryId == categoryId) {
            ++count;
        }
    }
    return count;
}

const Category* DesktopStore::FindCategory(const std::string& categoryId) const {
    for (const auto& c : categories_) {
        if (c.id == categoryId) {
            return &c;
        }
    }
    return nullptr;
}

const ShortcutItem* DesktopStore::FindItem(const std::string& itemId) const {
    for (const auto& item : items_) {
        if (item.id == itemId) {
            return &item;
        }
    }
    return nullptr;
}

bool DesktopStore::LaunchItem(const ShortcutItem& item, bool asAdmin) const {
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_FLAG_NO_UI;
    sei.lpVerb = asAdmin ? L"runas" : L"open";
    sei.lpFile = item.fullPath.c_str();
    sei.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&sei) != FALSE;
}

bool DesktopStore::OpenItemLocation(const ShortcutItem& item) const {
    std::wstring args = L"/select,\"" + item.fullPath + L"\"";
    HINSTANCE res = ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<INT_PTR>(res) > 32;
}

bool DesktopStore::AddExternalFile(const std::wstring& path, const std::string& categoryId, int iconSize) {
    bool isDir = false;
    if (!FileOrDirExists(path, &isDir)) {
        return false;
    }

    std::string targetCat = categoryId;
    const Category* cat = FindCategory(targetCat);
    if (!cat || cat->isSpecialView) {
        size_t dot = path.find_last_of(L'.');
        std::wstring ext = (dot != std::wstring::npos && !isDir) ? ToLowerWide(path.substr(dot)) : L"";
        targetCat = ResolveDefaultCategory(ext, isDir);
    }

    std::string id = MakeItemId(path);
    for (auto& existing : items_) {
        if (existing.id == id) {
            existing.categoryId = targetCat;
            itemCategoryOverrides_[id] = targetCat;
            SaveConfig();
            return true;
        }
    }

    customEntries_.push_back({path, targetCat});
    itemCategoryOverrides_[id] = targetCat;
    SaveConfig();
    ScanDesktop(iconSize);
    return true;
}

bool DesktopStore::RemoveCustomItem(const std::string& itemId) {
    bool removed = false;
    for (auto it = customEntries_.begin(); it != customEntries_.end();) {
        if (MakeItemId(it->path) == itemId) {
            it = customEntries_.erase(it);
            removed = true;
        } else {
            ++it;
        }
    }
    if (!removed) {
        return false;
    }
    itemCategoryOverrides_.erase(itemId);
    for (auto it = items_.begin(); it != items_.end(); ++it) {
        if (it->id == itemId) {
            items_.erase(it);
            break;
        }
    }
    SaveConfig();
    return true;
}

std::string DesktopStore::AddCategory(const std::wstring& name) {
    if (name.empty()) {
        return {};
    }
    int seq = 1;
    std::string id;
    do {
        id = "cat_" + std::to_string(seq++);
    } while (CategoryExists(id));

    categories_.push_back({id, name, false, false});
    SaveConfig();
    return id;
}

bool DesktopStore::RenameCategory(const std::string& categoryId, const std::wstring& newName) {
    if (newName.empty()) {
        return false;
    }
    for (auto& c : categories_) {
        if (c.id == categoryId && !c.isVirtualAll) {
            c.name = newName;
            SaveConfig();
            return true;
        }
    }
    return false;
}

bool DesktopStore::DeleteCategory(const std::string& categoryId) {
    for (auto it = categories_.begin(); it != categories_.end(); ++it) {
        if (it->id == categoryId) {
            if (it->isVirtualAll || it->isSystem) {
                return false;
            }
            categories_.erase(it);
            for (auto& item : items_) {
                if (item.categoryId == categoryId) {
                    item.categoryId = ResolveDefaultCategory(item.extension, item.isDirectory);
                    itemCategoryOverrides_.erase(item.id);
                }
            }
            for (auto mapIt = itemCategoryOverrides_.begin(); mapIt != itemCategoryOverrides_.end();) {
                if (mapIt->second == categoryId) {
                    mapIt = itemCategoryOverrides_.erase(mapIt);
                } else {
                    ++mapIt;
                }
            }
            SaveConfig();
            return true;
        }
    }
    return false;
}

bool DesktopStore::MoveItemToCategory(const std::string& itemId, const std::string& categoryId) {
    const Category* cat = FindCategory(categoryId);
    if (!cat || cat->isSpecialView) {
        return false;
    }
    for (auto& item : items_) {
        if (item.id == itemId) {
            item.categoryId = categoryId;
            itemCategoryOverrides_[itemId] = categoryId;
            for (auto& ce : customEntries_) {
                if (MakeItemId(ce.path) == itemId) {
                    ce.categoryId = categoryId;
                }
            }
            SaveConfig();
            return true;
        }
    }
    return false;
}

DWORD WINAPI DesktopStore::WatcherThreadProc(LPVOID param) {
    auto* ctx = static_cast<WatcherContext*>(param);
    if (!ctx) {
        return 0;
    }

    std::vector<HANDLE> handles;
    handles.push_back(ctx->stopEvent);

    std::vector<HANDLE> watchHandles;
    std::vector<bool> isRecentWatch;
    auto registerDir = [&](const std::wstring& dir, bool isRecent) {
        if (dir.empty()) {
            return;
        }
        HANDLE h = FindFirstChangeNotificationW(
            dir.c_str(),
            FALSE,
            FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE);
        if (h != INVALID_HANDLE_VALUE && h != nullptr) {
            watchHandles.push_back(h);
            isRecentWatch.push_back(isRecent);
            handles.push_back(h);
        }
    };

    registerDir(ctx->userDesktop, false);
    if (_wcsicmp(ctx->userDesktop.c_str(), ctx->publicDesktop.c_str()) != 0) {
        registerDir(ctx->publicDesktop, false);
    }
    registerDir(ctx->recentDir, true);

    while (!watchHandles.empty()) {
        DWORD waitRes = WaitForMultipleObjects(
            static_cast<DWORD>(handles.size()), handles.data(), FALSE, INFINITE);
        if (waitRes == WAIT_OBJECT_0 || waitRes == WAIT_FAILED) {
            break;
        }
        if (waitRes > WAIT_OBJECT_0 && waitRes < WAIT_OBJECT_0 + handles.size()) {
            size_t triggeredIdx = static_cast<size_t>(waitRes - WAIT_OBJECT_0 - 1);
            bool desktopDirty = !isRecentWatch[triggeredIdx];
            bool recentDirty = isRecentWatch[triggeredIdx];
            FindNextChangeNotification(watchHandles[triggeredIdx]);

            DWORD coalesceMs = desktopDirty ? 450 : 1000;
            if (WaitForSingleObject(ctx->stopEvent, coalesceMs) == WAIT_OBJECT_0) {
                break;
            }
            for (size_t i = 0; i < watchHandles.size(); ++i) {
                while (WaitForSingleObject(watchHandles[i], 0) == WAIT_OBJECT_0) {
                    if (isRecentWatch[i]) {
                        recentDirty = true;
                    } else {
                        desktopDirty = true;
                    }
                    FindNextChangeNotification(watchHandles[i]);
                }
            }
            if (ctx->notifyHwnd && IsWindow(ctx->notifyHwnd)) {
                if (desktopDirty && ctx->desktopMsg != 0) {
                    PostMessageW(ctx->notifyHwnd, ctx->desktopMsg, 0, 0);
                }
                if (recentDirty && ctx->recentMsg != 0) {
                    PostMessageW(ctx->notifyHwnd, ctx->recentMsg, 0, 0);
                }
            }
        }
    }

    for (HANDLE wh : watchHandles) {
        FindCloseChangeNotification(wh);
    }
    return 0;
}

void DesktopStore::StartWatcher(HWND notifyHwnd, UINT desktopMsg, UINT recentMsg) {
    StopWatcher();
    watcherStopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!watcherStopEvent_) {
        return;
    }
    watcherCtx_ = new WatcherContext{
        userDesktopPath_,
        publicDesktopPath_,
        recentFolderPath_,
        notifyHwnd,
        desktopMsg,
        recentMsg,
        watcherStopEvent_
    };
    watcherThread_ = CreateThread(nullptr, 0, WatcherThreadProc, watcherCtx_, 0, nullptr);
    if (!watcherThread_) {
        delete watcherCtx_;
        watcherCtx_ = nullptr;
        CloseHandle(watcherStopEvent_);
        watcherStopEvent_ = nullptr;
    }
}

void DesktopStore::StopWatcher() {
    if (watcherStopEvent_) {
        SetEvent(watcherStopEvent_);
    }
    if (watcherThread_) {
        WaitForSingleObject(watcherThread_, 2500);
        CloseHandle(watcherThread_);
        watcherThread_ = nullptr;
    }
    if (watcherStopEvent_) {
        CloseHandle(watcherStopEvent_);
        watcherStopEvent_ = nullptr;
    }
    delete watcherCtx_;
    watcherCtx_ = nullptr;
}

} // namespace deskdrawer

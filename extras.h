// Games, servers, mods (sky/font/sound), FPS cap, cleanup, repair, sharing, tray, hotkeys, screenshots sooo sigmaaaa this is why its top ten tung tung tung bootstrappers.
#pragma once

void toPage(const std::wstring& script) { PostMessageW(win, WM_APP + 2, 0, (LPARAM) new std::wstring(script)); }
void note(const std::wstring& text) { toPage(L"toast('" + esc(text) + L"')"); }
void sendJson(const wchar_t* fn, const std::string& json) { toPage(std::wstring(fn) + L"('" + esc(wide(json)) + L"')"); }

std::string unb64(const std::wstring& s) {
    DWORD n = 0;
    if (!CryptStringToBinaryW(s.c_str(), 0, CRYPT_STRING_BASE64, 0, &n, 0, 0)) return "";
    std::string b(n, 0);
    if (n) CryptStringToBinaryW(s.c_str(), 0, CRYPT_STRING_BASE64, (BYTE*)&b[0], &n, 0, 0);
    return b;
}
void writeBytes(const fs::path& p, const std::string& bytes) {
    std::error_code e;
    fs::create_directories(p.parent_path(), e);
    std::ofstream(p.c_str(), std::ios::binary).write(bytes.data(), bytes.size());
}
fs::path knownFolder(int csidl) {
    wchar_t p[MAX_PATH]{};
    SHGetFolderPathW(0, csidl, 0, 0, p);
    return p;
}

// ---- games and servers ----
void sendGames() {
    std::thread([] {
        std::error_code e;
        std::string j = "[";
        std::vector<std::wstring> ids;
        for (auto& f : fs::directory_iterator(gamesDir(), e))
            if (digits(f.path().stem().wstring())) ids.push_back(f.path().stem().wstring());
        for (auto& id : ids) fillIn(id);
        std::lock_guard<std::mutex> lock(gamesLock);
        for (auto& f : fs::directory_iterator(gamesDir(), e)) {
            std::wstring id = f.path().stem().wstring();
            if (!digits(id)) continue;
            Game g = loadGame(id);
            if (j.size() > 1) j += ",";
            j += "{\"id\":" + quote(utf8(id)) + ",\"place\":" + quote(g.place) + ",\"name\":" + quote(g.name) + ",\"icon\":" + quote(g.icon) +
                 ",\"profile\":" + quote(g.profile) + ",\"last\":" + std::to_string(g.last) + ",\"secs\":" + std::to_string(g.seconds) +
                 ",\"fav\":" + (g.fav ? "true" : "false") + "}";
        }
        sendJson(L"games", j + "]");
    }).detach();
}
void sendProfiles() {
    std::error_code e;
    std::string j = "[";
    for (auto& f : fs::directory_iterator(fs::path(base) / L"Profiles", e)) {
        if (!f.is_directory(e)) continue;
        if (j.size() > 1) j += ",";
        j += quote(utf8(f.path().filename().wstring()));
    }
    sendJson(L"profiles", j + "]");
}
void addPlace(const std::wstring& place) {
    std::thread([place] {
        std::wstring id = universeOf(place);
        if (id.empty()) return note(L"I couldn't find a game with that ID");
        {
            std::lock_guard<std::mutex> lock(gamesLock);
            Game g = loadGame(id);
            g.place = utf8(place);
            g.fav = true;
            saveGame(g);
        }
        sendGames();
    }).detach();
}
void editGame(const std::wstring& id, const std::function<void(Game&)>& change) {
    if (!digits(id)) return;
    {
        std::lock_guard<std::mutex> lock(gamesLock);
        Game g = loadGame(id);
        change(g);
        saveGame(g);
    }
    sendGames();
}
void forgetGame(const std::wstring& id) {
    if (!digits(id)) return;
    std::error_code e;
    {
        std::lock_guard<std::mutex> lock(gamesLock);
        fs::remove(gamesDir() / (id + L".txt"), e);
    }
    sendGames();
}
void listServers(const std::wstring& place) {
    if (!digits(place)) return note(L"Type the number from the game's web address");
    std::thread([place] {
        std::string j = httpGet(L"https://games.roblox.com/v1/games/" + place + L"/servers/Public?sortOrder=Desc&excludeFullGames=true&limit=100");
        toPage(L"servers('" + place + L"','" + esc(wide(j)) + L"')");
    }).detach();
}
void joinGame(const std::wstring& place, const std::wstring& job) {
    if (!digits(place) || job.find_first_not_of(L"0123456789abcdefABCDEF-") != std::wstring::npos) return;
    if (busy) return note(L"Already launching something");
    link = L"roblox://experiences/start?placeId=" + place + (job.empty() ? L"" : L"&gameInstanceId=" + job);
    toPage(L"busy(true)");
    start();
}

// ---- sky, font and death sound ----
const wchar_t* FACES[] = {L"bk", L"dn", L"ft", L"lf", L"rt", L"up"};
fs::path modsDir() { return fs::path(base) / L"Mods"; }
fs::path skyFile(const std::wstring& face) { return modsDir() / L"PlatformContent\\pc\\textures\\sky" / (L"sky512_" + face + L".tex"); }
void saveAsset(const std::wstring& kind, const std::wstring& data) {
    std::string b = unb64(data);
    auto starts = [&](const char* m, size_t n) { return b.size() > n && !memcmp(b.data(), m, n); };
    if (kind == L"font") {
        if (!starts("\0\1\0\0", 4) && !starts("OTTO", 4) && !starts("true", 4)) return note(L"That doesn't look like a .ttf or .otf font");
        writeBytes(modsDir() / L"content\\fonts\\CustomFont.ttf", b);
        note(L"Font saved. It applies on your next launch");
    } else if (kind == L"sound") {
        if (!starts("OggS", 4)) return note(L"The death sound has to be a real .ogg file");
        writeBytes(modsDir() / L"content\\sounds\\ouch.ogg", b);
        writeBytes(modsDir() / L"content\\sounds\\oof.ogg", b);
        note(L"Death sound saved. It applies on your next launch");
    } else if (kind.size() == 6 && kind.rfind(L"sky_", 0) == 0) {
        for (auto f : FACES)
            if (kind.substr(4) == f && starts("DDS ", 4)) writeBytes(skyFile(f), b);
    }
}
void removeAsset(const std::wstring& kind) {
    std::error_code e;
    if (kind == L"font") {
        fs::remove(modsDir() / L"content\\fonts\\CustomFont.ttf", e);
        std::vector<fs::path> generated;
        for (auto& f : fs::directory_iterator(modsDir() / L"content\\fonts\\families", e))
            if (slurp(f.path().wstring()).find("rbxasset://fonts/CustomFont.ttf") != std::string::npos) generated.push_back(f.path());
        for (auto& p : generated) fs::remove(p, e);
    } else if (kind == L"sound") {
        fs::remove(modsDir() / L"content\\sounds\\ouch.ogg", e);
        fs::remove(modsDir() / L"content\\sounds\\oof.ogg", e);
    } else if (kind == L"sky") {
        for (auto f : FACES) fs::remove(skyFile(f), e);
    } else return;
    note(L"Removed. The Roblox default returns on your next launch");
}
void sendAssetState() {
    std::error_code e;
    toPage(std::wstring(L"assets(") + (fs::exists(modsDir() / L"content\\fonts\\CustomFont.ttf", e) ? L"1," : L"0,") +
           (fs::exists(modsDir() / L"content\\sounds\\ouch.ogg", e) ? L"1," : L"0,") + (fs::exists(skyFile(L"ft"), e) ? L"1)" : L"0)"));
}

// ---- small key/value store for the page (own cursor images, saved cursors) ----
bool safeKey(const std::wstring& k) { return !k.empty() && k.size() < 40 && k.find_first_not_of(L"abcdefghijklmnopqrstuvwxyz0123456789_") == std::wstring::npos; }
fs::path storeDir() { return fs::path(base) / L"Store"; }
void storeSet(const std::wstring& key, const std::wstring& value) {
    if (safeKey(key)) writeBytes(storeDir() / key, utf8(value));
}
void storeDel(const std::wstring& key) {
    std::error_code e;
    if (safeKey(key)) fs::remove(storeDir() / key, e);
}
void sendStore() {
    std::error_code e;
    for (auto& f : fs::directory_iterator(storeDir(), e)) {
        std::wstring k = f.path().filename().wstring();
        if (safeKey(k)) toPage(L"stored('" + k + L"','" + esc(wide(slurp(f.path().wstring()))) + L"')");
    }
}

// ---- FPS cap (Roblox's own settings file) ----
fs::path fpsFile() { return local() / L"Roblox" / L"GlobalBasicSettings_13.xml"; }
const char* FPS_TAG = "<int name=\"FramerateCap\">";
int readFps() {  // -2 when Roblox hasn't written the setting yet
    std::string x = slurp(fpsFile().wstring());
    auto a = x.find(FPS_TAG);
    return a == std::string::npos ? -2 : atoi(x.c_str() + a + strlen(FPS_TAG));
}
bool writeFps(int v) {
    std::string x = slurp(fpsFile().wstring());
    auto a = x.find(FPS_TAG);
    if (a == std::string::npos) return false;
    a += strlen(FPS_TAG);
    auto z = x.find('<', a);
    if (z == std::string::npos) return false;
    x.replace(a, z - a, std::to_string(v));
    std::ofstream f(fpsFile().c_str(), std::ios::binary);
    f << x;
    return (bool)f;
}
void setFps(const std::wstring& v) {
    int n = _wtoi(v.c_str());
    if (n != -1 && (n < 30 || n > 1000)) return;
    put(KEY, L"fps", std::to_wstring(n));
    if (processRunning(L"RobloxPlayerBeta.exe")) return note(L"Saved. It applies the next time you launch");
    note(writeFps(n) ? L"FPS cap saved" : L"Saved. Run Roblox once so it creates its settings file");
}

// ---- disk space and repair ----
unsigned long long folderSize(const fs::path& p) {
    std::error_code e;
    unsigned long long total = 0;
    for (auto& f : fs::recursive_directory_iterator(p, e))
        if (f.is_regular_file(e)) total += f.file_size(e);
    return total;
}
bool robloxOpen() { return processRunning(L"RobloxPlayerBeta.exe") || processRunning(L"RobloxStudioBeta.exe"); }
fs::path newestInstall(const fs::path& root) {
    std::error_code e;
    fs::path best;
    fs::file_time_type t{};
    for (auto& x : fs::directory_iterator(root, e))
        if (fs::exists(x.path() / L".ok", e) && (best.empty() || x.last_write_time(e) > t)) { best = x.path(); t = x.last_write_time(e); }
    return best;
}
// Keeps the newest install of each (and the pinned version); returns bytes freed.
unsigned long long cleanOld() {
    std::error_code e;
    unsigned long long freed = 0;
    std::wstring pin = get(KEY, L"pin");
    for (auto sub : {L"Versions", L"Studio"}) {
        fs::path root = fs::path(base) / sub, keep = newestInstall(root);
        std::vector<fs::path> old;
        for (auto& x : fs::directory_iterator(root, e))
            if (x.is_directory(e) && x.path() != keep && x.path().filename().wstring() != pin) old.push_back(x.path());
        for (auto& p : old) {
            unsigned long long size = folderSize(p);
            fs::remove_all(p, e);
            if (!fs::exists(p, e)) freed += size;
        }
    }
    fs::remove(fs::path(base) / L"pkg.zip", e);
    return freed;
}
// Runs a slow job on its own thread while holding the launch lock, so nothing launches meanwhile.
void maintenance(const std::function<std::wstring()>& job) {
    if (busy.exchange(true)) return note(L"Wait for the current launch to finish");
    if (robloxOpen()) { busy = false; return note(L"Close Roblox and Studio first"); }
    std::thread([job] {
        std::wstring result = job();
        busy = false;
        note(result);
    }).detach();
}
void cleanup() {
    maintenance([] { return L"Freed " + std::to_wstring(cleanOld() >> 20) + L" MB of old versions"; });
}
void repair(bool studioToo) {
    maintenance([studioToo] {
        std::error_code e;
        fs::remove_all(fs::path(base) / L"Versions", e);
        if (studioToo) fs::remove_all(fs::path(base) / L"Studio", e);
        fs::remove(fs::path(base) / L"pkg.zip", e);
        return std::wstring(L"Done. The next launch installs a fresh copy. Your mods and settings are safe");
    });
}
void sendDiskUse() {
    std::thread([] {
        fs::path b = base;
        toPage(L"disk(" + std::to_wstring(folderSize(b / L"Versions") >> 20) + L"," + std::to_wstring(folderSize(b / L"Studio") >> 20) + L")");
    }).detach();
}

// ---- share a setup ----
// Only plain media and data files may travel in a shared setup: nothing that Windows or Roblox would execute.
bool shareable(const fs::path& rel) {
    std::wstring s = rel.generic_wstring(), ext = rel.extension().wstring();
    for (auto& c : ext) c = towlower(c);
    if (s.find(L"..") != std::wstring::npos || s.find(L':') != std::wstring::npos) return false;
    if (s.rfind(L"content/", 0) && s.rfind(L"PlatformContent/", 0) && s.rfind(L"ExtraContent/", 0)) return false;
    if (ext == L".json") return s.rfind(L"content/fonts/families/", 0) == 0;
    for (auto ok : {L".png", L".jpg", L".ogg", L".mp3", L".ttf", L".otf", L".tex"})
        if (ext == ok) return true;
    return false;
}
int copySetup(const fs::path& from, const fs::path& to) {
    std::error_code e;
    int n = 0;
    for (auto& f : fs::recursive_directory_iterator(from / L"Mods", e)) {
        if (!f.is_regular_file(e) || f.is_symlink(e)) continue;
        auto rel = f.path().lexically_relative(from / L"Mods");
        if (shareable(rel)) n += cp(f.path(), to / L"Mods" / rel);
    }
    for (auto& f : fs::directory_iterator(from / L"Store", e))
        if (f.is_regular_file(e) && !f.is_symlink(e) && safeKey(f.path().filename().wstring())) n += cp(f.path(), to / L"Store" / f.path().filename());
    if (fs::is_regular_file(from / L"flags.json", e)) n += cp(from / L"flags.json", to / L"flags.json");
    return n;
}
const wchar_t* SHARED_KEYS[] = {L"tunec", L"tunee", L"accent"};
void exportSetup() {
    std::thread([] {
        std::error_code e;
        fs::path tmp = fs::path(base) / L"share", out = knownFolder(CSIDL_DESKTOPDIRECTORY) / L"Godless setup.zip";
        fs::remove_all(tmp, e);
        fs::create_directories(tmp, e);
        copySetup(base, tmp);
        std::string tunes;
        for (auto k : SHARED_KEYS) tunes += utf8(get(KEY, k)) + "\n";
        writeBytes(tmp / L"tunes.txt", tunes);
        fs::remove(out, e);
        bool ok = run(L"tar.exe --format zip -cf \"" + out.wstring() + L"\" -C \"" + tmp.wstring() + L"\" .", true);
        fs::remove_all(tmp, e);
        note(ok ? L"Saved \"Godless setup.zip\" to your desktop" : L"Couldn't create the file");
    }).detach();
}
bool importArchive(const fs::path& zip) {
    std::error_code e;
    fs::path b = base, tmp = b / L"import";
    fs::remove_all(tmp, e);
    fs::create_directories(tmp, e);
    bool ok = run(L"tar.exe -xf \"" + zip.wstring() + L"\" -C \"" + tmp.wstring() + L"\"", true) && fs::exists(tmp / L"tunes.txt", e);
    if (ok) {
        fs::path back = b / L"Profiles" / L"BeforeImport";  // so you can always go back
        fs::remove_all(back, e);
        fs::create_directories(back, e);
        ok = cptree(b / L"Mods", back / L"Mods");
        if (fs::exists(b / L"flags.json", e)) ok = cp(b / L"flags.json", back / L"flags.json") && ok;
    }
    if (ok) {
        fs::remove_all(b / L"Mods", e);
        copySetup(tmp, b);
        std::istringstream tunes(slurp((tmp / L"tunes.txt").wstring()));
        std::string line;
        for (auto k : SHARED_KEYS)
            if (std::getline(tunes, line) && line.size() < 200 && line.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyz#,") == std::string::npos) put(KEY, k, wide(line));
    }
    fs::remove_all(tmp, e);
    return ok;
}
void importSetup() {
    wchar_t path[MAX_PATH]{};
    OPENFILENAMEW o{};
    o.lStructSize = sizeof o;
    o.hwndOwner = win;
    o.lpstrFilter = L"Godless setup (*.zip)\0*.zip\0";
    o.lpstrFile = path;
    o.nMaxFile = MAX_PATH;
    o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&o)) return;
    std::wstring file = path;
    std::thread([file] {
        if (!importArchive(file)) return note(L"That isn't a Godless setup file");
        PostMessageW(win, WM_APP + 6, 0, 0);  // reload the page; it asks for everything again
    }).detach();
}

// ---- open .rbxl place files with this Studio ----
const wchar_t* PLACE_CLASS = L"GodlessClient.Place";
void associate(bool on) {
    for (std::wstring ext : {L".rbxl", L".rbxlx"}) {
        std::wstring k = L"Software\\Classes\\" + ext, bk = L"old" + ext, cur = get(k.c_str(), 0);
        if (on) {
            if (cur != PLACE_CLASS) put(KEY, bk.c_str(), cur);
            put(k.c_str(), 0, PLACE_CLASS);
        } else if (cur == PLACE_CLASS) {
            put(k.c_str(), 0, get(KEY, bk.c_str()));
        }
    }
    if (on) put((L"Software\\Classes\\" + std::wstring(PLACE_CLASS) + L"\\shell\\open\\command").c_str(), 0, stcmd());
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, 0, 0);
}
bool associated() { return get(L"Software\\Classes\\.rbxl", 0) == PLACE_CLASS; }

// ---- tray icon and music hotkeys ----
NOTIFYICONDATAW tray{};
bool trayOn() { return get(KEY, L"tray") == L"1"; }
void showWindow() {
    ShowWindow(win, SW_SHOW);
    ShowWindow(win, SW_RESTORE);
    SetForegroundWindow(win);
}
void setTray(bool on) {
    if (tray.cbSize) { Shell_NotifyIconW(NIM_DELETE, &tray); tray.cbSize = 0; }
    if (!on) return;
    tray.cbSize = sizeof tray;
    tray.hWnd = win;
    tray.uID = 1;
    tray.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    tray.uCallbackMessage = WM_APP + 5;
    tray.hIcon = LoadIconW(GetModuleHandleW(0), MAKEINTRESOURCEW(_wtoi(get(KEY, L"icon", L"1").c_str())));
    wcscpy(tray.szTip, L"Godless Client");
    Shell_NotifyIconW(NIM_ADD, &tray);
}
bool setHotkeys(bool on) {
    for (int i = 1; i <= 3; i++) UnregisterHotKey(win, i);
    if (!on) return true;
    bool a = RegisterHotKey(win, 1, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'B');
    bool b = RegisterHotKey(win, 2, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'P');
    bool c = RegisterHotKey(win, 3, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'N');
    return a && b && c;
}
void music(int cmd);  // 1 previous, 2 toggle, 3 next
void trayMenu() {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, 10, L"Open Godless");
    AppendMenuW(m, MF_STRING, 11, L"Launch Roblox");
    AppendMenuW(m, MF_SEPARATOR, 0, 0);
    AppendMenuW(m, MF_STRING, 2, L"Play / pause music");
    AppendMenuW(m, MF_STRING, 3, L"Next song");
    AppendMenuW(m, MF_SEPARATOR, 0, 0);
    AppendMenuW(m, MF_STRING, 12, L"Exit");
    POINT at;
    GetCursorPos(&at);
    SetForegroundWindow(win);
    int pick = TrackPopupMenu(m, TPM_RETURNCMD | TPM_NONOTIFY, at.x, at.y, 0, win, 0);
    DestroyMenu(m);
    if (pick == 2 || pick == 3) music(pick);
    if (pick == 10) showWindow();
    if (pick == 11) start();
    if (pick == 12) { if (busy) note(L"Wait for the launch to finish"); else DestroyWindow(win); }
}

// ---- screenshots ----
const IID IID_Web3 = {0xa0d6df20, 0x3b92, 0x416d, {0xaa, 0x0c, 0x43, 0x7a, 0x9c, 0x72, 0x78, 0x57}};
fs::path shotsDir() { return knownFolder(CSIDL_MYPICTURES) / L"Roblox"; }
void sendShots() {
    std::error_code e;
    fs::create_directories(shotsDir(), e);
    ICoreWebView2_3* w3 = nullptr;
    if (web && !web->QueryInterface(IID_Web3, (void**)&w3) && w3) {
        w3->SetVirtualHostNameToFolderMapping(L"shots.godless", shotsDir().c_str(), COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_DENY_CORS);
        w3->Release();
    }
    std::vector<std::pair<fs::file_time_type, fs::path>> v;
    for (auto& f : fs::directory_iterator(shotsDir(), e)) {
        std::wstring x = f.path().extension().wstring();
        if (!_wcsicmp(x.c_str(), L".png") || !_wcsicmp(x.c_str(), L".jpg")) v.push_back({f.last_write_time(e), f.path()});
    }
    std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.first > b.first; });
    std::string j = "[";
    for (size_t i = 0; i < v.size() && i < 60; i++) j += (i ? "," : "") + quote(utf8(v[i].second.filename().wstring()));
    sendJson(L"shots", j + "]");
}
void openShot(const std::wstring& name) {
    if (name.find_first_of(L"\\/:") != std::wstring::npos) return;
    fs::path p = shotsDir() / name;
    std::wstring x = p.extension().wstring();
    std::error_code e;
    if ((!_wcsicmp(x.c_str(), L".png") || !_wcsicmp(x.c_str(), L".jpg")) && fs::is_regular_file(p, e)) ShellExecuteW(0, L"open", p.c_str(), 0, 0, SW_SHOW);
}

// ---- motion blur and frame smoothing (overlay.h) ----
void fgStatus(const wchar_t* text) { toPage(L"fgStatus('" + esc(text) + L"')"); }
void CALLBACK hotkeys(HWND, UINT, UINT_PTR, DWORD);
void sendSmooth() {
    bool on = get(KEY, L"fg") == L"1";
    int blur = _wtoi(get(KEY, L"fgblur", L"75").c_str());
    fg::setStrength(blur);
    int pct = _wtoi(get(KEY, L"fgscale", L"100").c_str());
    InterlockedExchange(&fg::scale, pct);
    toPage(L"$('#fgs').value=" + std::to_wstring(pct));
    bool all = get(KEY, L"fgwhere") == L"1";
    InterlockedExchange(&fg::everywhere, all);
    toPage(L"$('#fgw').value=" + std::to_wstring(all));
    int real = get(KEY, L"rbon") == L"1", deg = _wtoi(get(KEY, L"rbang", L"180").c_str());
    InterlockedExchange(&fg::realBlur, real);
    InterlockedExchange(&fg::angle, deg);
    toPage(L"rbx(" + std::to_wstring(real) + L"," + std::to_wstring(deg) + L")");
    static UINT_PTR keys = SetTimer(nullptr, 0, 60, hotkeys);
    (void)keys;
    int look = _wtoi(get(KEY, L"boost", L"0").c_str());
    InterlockedExchange(&fg::boost, look);
    toPage(L"$('#bo').value=" + std::to_wstring(look) + L";boOut.textContent='" + std::to_wstring(look) + L"%';fill($('#bo'))");
    int mul = _wtoi(get(KEY, L"fgmul", L"2").c_str()), trail = _wtoi(get(KEY, L"fgtrail2", L"0").c_str());
    InterlockedExchange(&fg::multiplier, mul);
    InterlockedExchange(&fg::trails, trail);
    toPage(L"fgx(" + std::to_wstring(mul) + L"," + std::to_wstring(trail) + L")");
    bool nv = get(KEY, L"fgnv", L"1") == L"1";
    InterlockedExchange(&fg::useNvidia, nv);
    toPage(L"$('#fgn').checked=" + std::to_wstring(nv));
    toPage(L"smooth(" + std::to_wstring(on) + L"," + std::to_wstring(blur) + L")");
    if (on) fg::start(fgStatus);
}
void setSmooth(bool on) {
    put(KEY, L"fg", on ? L"1" : L"0");
    // Re-read, so that off and on retries upscaling after the overlay had to give up on it.
    if (on) InterlockedExchange(&fg::scale, _wtoi(get(KEY, L"fgscale", L"100").c_str()));
    if (on) fg::start(fgStatus);
    else fg::stop();
}
void CALLBACK hotkeys(HWND, UINT, UINT_PTR, DWORD) {
    static bool wasF = false, wasB = false;
    bool mods = (GetAsyncKeyState(VK_CONTROL) & 0x8000) && (GetAsyncKeyState(VK_MENU) & 0x8000);
    bool f = mods && (GetAsyncKeyState('F') & 0x8000), b = mods && (GetAsyncKeyState('B') & 0x8000);
    if (f && !wasF) {
        bool on = get(KEY, L"fg") != L"1";
        setSmooth(on);
        toPage(L"$('#fg').checked=" + std::to_wstring(on));
    }
    if (b && !wasB) {
        bool on = get(KEY, L"rbon") != L"1";
        put(KEY, L"rbon", on ? L"1" : L"0");
        InterlockedExchange(&fg::realBlur, on);
        toPage(L"$('#rb').checked=" + std::to_wstring(on));
    }
    wasF = f;
    wasB = b;
}
void setBlur(const std::wstring& v) {
    if (!digits(v)) return;
    fg::setStrength(_wtoi(v.c_str()));
    put(KEY, L"fgblur", std::to_wstring((int)fg::strength));
}

// ---- messages from the page, all prefixed "x:" ----
void extraMsg(const std::wstring& m) {
    auto colon = m.find(L':');
    std::wstring cmd = m.substr(0, colon), arg = colon == std::wstring::npos ? L"" : m.substr(colon + 1);
    auto bar = arg.find(L'|');
    std::wstring a = arg.substr(0, bar), b = bar == std::wstring::npos ? L"" : arg.substr(bar + 1);
    if (cmd == L"ready") {
        sendStore();
        sendAssetState();
        sendSmooth();
        toPage(L"options(" + std::to_wstring(trayOn()) + L"," + std::to_wstring(get(KEY, L"hotkeys") == L"1") + L"," + std::to_wstring(associated()) +
               L"," + std::to_wstring(readFps()) + L",'" + esc(get(KEY, L"fps")) + L"')");
    } else if (cmd == L"games") { sendGames(); sendProfiles(); }
    else if (cmd == L"add") addPlace(a);
    else if (cmd == L"fav") editGame(a, [](Game& g) { g.fav = !g.fav; });
    else if (cmd == L"setprofile") editGame(a, [&](Game& g) { g.profile = utf8(profileName(b)); });
    else if (cmd == L"forget") forgetGame(a);
    else if (cmd == L"servers") listServers(a);
    else if (cmd == L"join") joinGame(a, b);
    else if (cmd == L"file") saveAsset(a, b), sendAssetState();
    else if (cmd == L"rmfile") removeAsset(a), sendAssetState();
    else if (cmd == L"store") storeSet(a, b);
    else if (cmd == L"unstore") storeDel(a);
    else if (cmd == L"fps") setFps(a);
    else if (cmd == L"fg") setSmooth(a == L"1");
    else if (cmd == L"fgblur") setBlur(a);
    else if (cmd == L"boost" && digits(a) && _wtoi(a.c_str()) <= 100) { put(KEY, L"boost", a); InterlockedExchange(&fg::boost, _wtoi(a.c_str())); }
    else if (cmd == L"rbon") { put(KEY, L"rbon", a); InterlockedExchange(&fg::realBlur, a == L"1"); }
    else if (cmd == L"rbang" && digits(a) && _wtoi(a.c_str()) <= 360) { put(KEY, L"rbang", a); InterlockedExchange(&fg::angle, _wtoi(a.c_str())); }
    else if (cmd == L"fgwhere") { put(KEY, L"fgwhere", a); InterlockedExchange(&fg::everywhere, a == L"1"); }
    else if (cmd == L"fgscale" && digits(a) && _wtoi(a.c_str()) >= 50 && _wtoi(a.c_str()) <= 100) { put(KEY, L"fgscale", a); InterlockedExchange(&fg::scale, _wtoi(a.c_str())); }
    else if ((cmd == L"fgmul" || cmd == L"fgtrail") && digits(a)) {
        int v = _wtoi(a.c_str()), top = cmd == L"fgmul" ? 4 : 100;
        InterlockedExchange(cmd == L"fgmul" ? &fg::multiplier : &fg::trails, v > top ? top : v);
        put(KEY, cmd == L"fgmul" ? L"fgmul" : L"fgtrail2", a);
    }
    else if (cmd == L"fgnv") { put(KEY, L"fgnv", a); InterlockedExchange(&fg::useNvidia, a == L"1"); }
    else if (cmd == L"disk") sendDiskUse();
    else if (cmd == L"clean") cleanup();
    else if (cmd == L"repair") repair(a == L"1");
    else if (cmd == L"export") exportSetup();
    else if (cmd == L"import") PostMessageW(win, WM_APP + 7, 0, 0);
    else if (cmd == L"rbxl") associate(a == L"1");
    else if (cmd == L"tray") { put(KEY, L"tray", a); setTray(a == L"1"); }
    else if (cmd == L"hotkeys") { put(KEY, L"hotkeys", a); if (!setHotkeys(a == L"1")) note(L"Another app already uses one of those shortcuts"); }
    else if (cmd == L"seek" && digits(a)) { mediaSeek = _wtoi64(a.c_str()) * 10000000LL; mediaCmd = 4; }
    else if (cmd == L"shots") sendShots();
    else if (cmd == L"shot") openShot(arg);
    else if (cmd == L"shotfolder") ShellExecuteW(0, L"open", shotsDir().c_str(), 0, 0, SW_SHOW);
}

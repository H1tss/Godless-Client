// Small shared helpers: text encoding, downloads with progress, game history, process checks.
#pragma once

std::wstring wide(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), s.size(), 0, 0);
    std::wstring w(n, 0);
    if (n) MultiByteToWideChar(CP_UTF8, 0, s.data(), s.size(), &w[0], n);
    return w;
}
std::string utf8(const std::wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), w.size(), 0, 0, 0, 0);
    std::string s(n, 0);
    if (n) WideCharToMultiByte(CP_UTF8, 0, w.data(), w.size(), &s[0], n, 0, 0);
    return s;
}
bool digits(const std::wstring& s) { return !s.empty() && s.size() < 20 && s.find_first_not_of(L"0123456789") == std::wstring::npos; }

// HTTPS GET that hands each chunk to `sink`; true only for a complete 200 reply.
bool fetch(const std::wstring& url, const std::function<bool(const char*, DWORD)>& sink) {
    HINTERNET net = InternetOpenW(L"GodlessClient", INTERNET_OPEN_TYPE_PRECONFIG, 0, 0, 0);
    if (!net) return false;
    bool ok = false;
    HINTERNET req = InternetOpenUrlW(net, url.c_str(), 0, 0, INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_SECURE, 0);
    if (req) {
        DWORD status = 0, len = sizeof status;
        HttpQueryInfoW(req, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &status, &len, 0);
        static thread_local char buf[65536];
        DWORD got = 0;
        ok = status == 200;
        while (ok) {
            if (!InternetReadFile(req, buf, sizeof buf, &got)) ok = false;
            else if (!got) break;
            else ok = sink(buf, got);
        }
        InternetCloseHandle(req);
    }
    InternetCloseHandle(net);
    return ok;
}
std::string httpGet(const std::wstring& url) {
    std::string out;
    bool ok = fetch(url, [&](const char* p, DWORD n) { out.append(p, n); return out.size() < 8u << 20; });
    return ok ? out : "";
}
bool download(const std::wstring& url, const std::wstring& to, const std::function<void(DWORD)>& onBytes) {
    std::ofstream f(to.c_str(), std::ios::binary);
    return f && fetch(url, [&](const char* p, DWORD n) { f.write(p, n); onBytes(n); return (bool)f; });
}

// JSON string literal for values that end up in the page.
std::string quote(const std::string& s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') { o += '\\'; o += c; }
        else if (c >= 32) o += c;
    }
    return o + "\"";
}
// Undo the escaping in a JSON string value that jstr() cut out.
std::string unjson(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] != '\\' || i + 1 >= s.size()) { o += s[i]; continue; }
        char c = s[++i];
        if (c == 'u' && i + 4 < s.size()) {
            unsigned v = strtoul(s.substr(i + 1, 4).c_str(), 0, 16);
            i += 4;
            if (v >= 0xD800 && v < 0xDC00 && i + 6 < s.size() && s[i + 1] == '\\' && s[i + 2] == 'u') {
                unsigned lo = strtoul(s.substr(i + 3, 4).c_str(), 0, 16);
                v = 0x10000 + ((v - 0xD800) << 10) + (lo - 0xDC00);
                i += 6;
            }
            if (v < 0x80) o += (char)v;
            else if (v < 0x800) { o += (char)(0xC0 | v >> 6); o += (char)(0x80 | (v & 63)); }
            else if (v < 0x10000) { o += (char)(0xE0 | v >> 12); o += (char)(0x80 | (v >> 6 & 63)); o += (char)(0x80 | (v & 63)); }
            else { o += (char)(0xF0 | v >> 18); o += (char)(0x80 | (v >> 12 & 63)); o += (char)(0x80 | (v >> 6 & 63)); o += (char)(0x80 | (v & 63)); }
        } else o += c == 'n' || c == 't' || c == 'r' ? ' ' : c;
    }
    return o;
}

bool processRunning(const wchar_t* exe) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W e{};
    e.dwSize = sizeof e;
    bool found = false;
    for (BOOL more = Process32FirstW(snap, &e); more && !found; more = Process32NextW(snap, &e)) found = !_wcsicmp(e.szExeFile, exe);
    CloseHandle(snap);
    return found;
}

// ---- game history: one small file per game (universe) ----
struct Game {
    std::wstring id;
    std::string place, name, icon, profile;
    long long last = 0, seconds = 0;
    bool fav = false;
};
std::mutex gamesLock;
fs::path gamesDir() { return fs::path(base) / L"Games"; }
Game loadGame(const std::wstring& id) {
    Game g;
    g.id = id;
    std::ifstream f((gamesDir() / (id + L".txt")).c_str(), std::ios::binary);
    std::string last, secs, fav;
    std::getline(f, g.place);
    std::getline(f, last);
    std::getline(f, secs);
    std::getline(f, fav);
    std::getline(f, g.profile);
    std::getline(f, g.name);
    std::getline(f, g.icon);
    g.last = atoll(last.c_str());
    g.seconds = atoll(secs.c_str());
    g.fav = fav == "1";
    return g;
}
void saveGame(const Game& g) {
    std::error_code e;
    fs::create_directories(gamesDir(), e);
    std::ofstream((gamesDir() / (g.id + L".txt")).c_str(), std::ios::binary)
        << g.place << '\n' << g.last << '\n' << g.seconds << '\n' << g.fav << '\n' << g.profile << '\n' << g.name << '\n' << g.icon << '\n';
}
std::string jstr(const std::string&, const std::string&);
void describeGame(Game& g) {  // fills in the name and icon once
    std::string id = utf8(g.id);
    if (g.name.empty()) g.name = unjson(jstr(httpGet(L"https://games.roblox.com/v1/games?universeIds=" + g.id), "name"));
    if (g.icon.empty()) g.icon = jstr(httpGet(L"https://thumbnails.roblox.com/v1/games/icons?universeIds=" + g.id + L"&size=150x150&format=Png"), "imageUrl");
}
// Looks up a missing name and icon once per run, without holding the lock during the request.
void fillIn(const std::wstring& id) {
    static std::set<std::wstring> tried;
    Game g;
    {
        std::lock_guard<std::mutex> lock(gamesLock);
        g = loadGame(id);
        if (!g.name.empty() || !tried.insert(id).second) return;
    }
    describeGame(g);
    std::lock_guard<std::mutex> lock(gamesLock);
    Game now = loadGame(id);
    now.name = g.name;
    now.icon = g.icon;
    saveGame(now);
}
std::wstring universeOf(const std::wstring& place) {
    if (!digits(place)) return L"";
    std::string j = httpGet(L"https://apis.roblox.com/universes/v1/places/" + place + L"/universe");
    auto a = j.find("\"universeId\":");
    if (a == std::string::npos) return L"";
    std::wstring id;
    for (a += 13; a < j.size() && isdigit((unsigned char)j[a]); a++) id += (wchar_t)j[a];
    return id;
}
// The place a launch link points at, in any of the forms Roblox uses.
std::wstring placeInLink(const std::wstring& link) {
    for (size_t a = link.find(L"laceId"); a != std::wstring::npos; a = link.find(L"laceId", a + 6)) {
        size_t i = a + 6;
        if (i < link.size() && link[i] == L'=') i++;
        else if (link.compare(i, 3, L"%3D") == 0 || link.compare(i, 3, L"%3d") == 0) i += 3;
        else continue;
        std::wstring id;
        while (i < link.size() && iswdigit(link[i])) id += link[i++];
        if (!id.empty()) return id;
    }
    return L"";
}
std::wstring profileName(const std::wstring& raw) {
    std::wstring n;
    for (wchar_t c : raw) if (iswalnum(c)) n += c;
    return n;
}

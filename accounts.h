// Account manager: saved Roblox accounts, sign-in window, cookie import, launching as an account.
// Cookies are encrypted with DPAPI (readable only by the Windows user), kept in %LOCALAPPDATA%\GodlessClient\Accounts,
// and never sent to the page. Keep that folder out of Mods and Store: those are what "Export my setup" shares.
// ik u gnna use this for dahood stand lil dahoodian dahoodish dahoodify type shit lol. -- Part 2.
#pragma once
#include <dpapi.h>
#include <chrono>
#include <random>
#include "accounts_core.h"

std::mutex accountFiles;  // held briefly around reading and writing account files
std::mutex accountNet;    // held across a whole Roblox conversation, so a rotated cookie can't be overwritten
std::mutex launchAsLock;
std::wstring launchAs;    // account for the next launch only

// ---- network ----
std::string headerText(HINTERNET req, const wchar_t* name) {
    wchar_t b[4096]{};
    wcscpy(b, name);
    DWORD len = sizeof b, index = 0;
    return HttpQueryInfoW(req, HTTP_QUERY_CUSTOM, b, &len, &index) ? utf8(std::wstring(b, len / sizeof(wchar_t))) : "";
}
// Like fetch() in util.h, but with our own headers, no WinINet cookie jar and no redirects.
rbxacc::Response winSend(const rbxacc::Request& q) {
    rbxacc::Response r;
    std::wstring url = wide(q.url);
    size_t slash = url.find(L'/', 8);
    if (url.rfind(L"https://", 0) != 0 || slash == std::wstring::npos) return r;
    std::wstring host = url.substr(8, slash - 8), path = url.substr(slash), head = wide(q.headers), verb = wide(q.method);
    std::string body = q.body;
    HINTERNET net = InternetOpenW(L"Mozilla/5.0 (Windows NT 10.0; Win64; x64)", INTERNET_OPEN_TYPE_PRECONFIG, 0, 0, 0);
    if (!net) return r;
    DWORD wait = 15000;
    InternetSetOptionW(net, INTERNET_OPTION_CONNECT_TIMEOUT, &wait, sizeof wait);
    InternetSetOptionW(net, INTERNET_OPTION_RECEIVE_TIMEOUT, &wait, sizeof wait);
    HINTERNET con = InternetConnectW(net, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0, 0, INTERNET_SERVICE_HTTP, 0, 0);
    DWORD flags = INTERNET_FLAG_SECURE | INTERNET_FLAG_NO_COOKIES | INTERNET_FLAG_NO_AUTH | INTERNET_FLAG_NO_AUTO_REDIRECT |
                  INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_RELOAD | INTERNET_FLAG_PRAGMA_NOCACHE;
    HINTERNET req = con ? HttpOpenRequestW(con, verb.c_str(), path.c_str(), 0, 0, 0, flags, 0) : 0;
    if (req && HttpSendRequestW(req, head.c_str(), (DWORD)head.size(), body.empty() ? 0 : (void*)&body[0], (DWORD)body.size())) {
        DWORD status = 0, len = sizeof status;
        if (HttpQueryInfoW(req, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &status, &len, 0)) r.status = (int)status;
        r.csrf = headerText(req, L"x-csrf-token");
        r.ticket = headerText(req, L"rbx-authentication-ticket");
        r.challenge = headerText(req, L"rblx-challenge-id");
        std::vector<wchar_t> b(16384);
        for (DWORD index = 0, i = 0; i < 32; i++) {
            DWORD size = (DWORD)(b.size() * sizeof(wchar_t));
            if (!HttpQueryInfoW(req, HTTP_QUERY_SET_COOKIE, b.data(), &size, &index)) break;
            r.setCookies.push_back(utf8(std::wstring(b.data(), size / sizeof(wchar_t))));
        }
        char chunk[4096];
        DWORD got = 0;
        while (r.body.size() < (1u << 20) && InternetReadFile(req, chunk, sizeof chunk, &got) && got) r.body.append(chunk, got);
    }
    if (req) InternetCloseHandle(req);
    if (con) InternetCloseHandle(con);
    InternetCloseHandle(net);
    return r;
}

// ---- encrypted storage ----
const char ACCOUNT_SALT[] = "GodlessClient.account.v1";
std::string seal(const std::string& plain) {
    DATA_BLOB in{(DWORD)plain.size(), (BYTE*)plain.data()}, salt{sizeof ACCOUNT_SALT, (BYTE*)ACCOUNT_SALT}, out{};
    if (!CryptProtectData(&in, L"Godless account", &salt, 0, 0, CRYPTPROTECT_UI_FORBIDDEN, &out)) return "";
    std::string s = b64(std::string((char*)out.pbData, out.cbData));
    LocalFree(out.pbData);
    return s;
}
std::string unseal(const std::string& sealed) {
    std::string raw = unb64(wide(sealed));
    if (raw.empty()) return "";
    DATA_BLOB in{(DWORD)raw.size(), (BYTE*)&raw[0]}, salt{sizeof ACCOUNT_SALT, (BYTE*)ACCOUNT_SALT}, out{};
    if (!CryptUnprotectData(&in, 0, &salt, 0, 0, CRYPTPROTECT_UI_FORBIDDEN, &out)) return "";
    std::string s((char*)out.pbData, out.cbData);
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return s;
}
fs::path accountsDir() { return fs::path(base) / L"Accounts"; }
fs::path accountFile(const std::wstring& id) { return accountsDir() / (id + L".txt"); }
rbxacc::Record loadAccount(const std::wstring& id) {
    std::lock_guard<std::mutex> lock(accountFiles);
    return rbxacc::parseRecord(slurp(accountFile(id).wstring()));
}
// Written beside the file and then swapped in, so a crash can't leave half a cookie.
// onlyExisting stops a slow check from bringing back an account that was removed meanwhile.
bool saveAccount(const rbxacc::Record& r, bool onlyExisting) {
    std::lock_guard<std::mutex> lock(accountFiles);
    std::wstring id = wide(r.id);
    if (!digits(id)) return false;
    std::error_code e;
    fs::create_directories(accountsDir(), e);
    fs::path to = accountFile(id), tmp = to;
    tmp += L".new";
    if (onlyExisting && !fs::exists(to, e)) return false;
    {
        std::ofstream f(tmp.c_str(), std::ios::binary);
        f << rbxacc::serialize(r);
        if (!f) return false;
    }
    return MoveFileExW(tmp.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

void sendAccounts() {
    std::wstring def = get(KEY, L"account");
    std::string j = "[";
    {
        std::lock_guard<std::mutex> lock(accountFiles);
        std::error_code e;
        for (auto& f : fs::directory_iterator(accountsDir(), e)) {
            if (f.path().extension() != L".txt" || !digits(f.path().stem().wstring())) continue;
            rbxacc::Record r = rbxacc::parseRecord(slurp(f.path().wstring()));
            if (r.id.empty()) continue;
            if (j.size() > 1) j += ",";
            // Deliberately no cookie, sealed or not.
            j += "{\"id\":" + quote(r.id) + ",\"name\":" + quote(r.name) + ",\"display\":" + quote(r.display) + ",\"avatar\":" + quote(r.avatar) +
                 ",\"expired\":" + (r.state == "expired" ? "true" : "false") + ",\"def\":" + (wide(r.id) == def ? "true" : "false") + "}";
        }
    }
    sendJson(L"accounts", j + "]");
}

const wchar_t* why(rbxacc::Result r) {
    switch (r) {
        case rbxacc::Expired: return L"Roblox rejected that sign-in. Add the account again";
        case rbxacc::Offline: return L"Couldn't reach Roblox. Try again";
        case rbxacc::RateLimited: return L"Roblox says too many requests. Wait a minute";
        case rbxacc::Challenge: return L"Roblox wants a security check. Add the account again with Sign in";
        default: return L"Roblox refused the request";
    }
}

// Checks a cookie with Roblox and saves the account it belongs to. Runs on a worker thread.
bool addAccount(const std::string& cookie) {
    std::lock_guard<std::mutex> net(accountNet);
    rbxacc::Session s;
    s.send = winSend;
    s.cookie = cookie;
    rbxacc::User u;
    rbxacc::Result res = rbxacc::whoAmI(s, u);
    if (res != rbxacc::Ok) {
        note(res == rbxacc::Expired ? L"Roblox says that cookie isn't signed in. Paste the whole value, from _|WARNING to the end" : why(res));
        return false;
    }
    rbxacc::Record r;
    r.id = u.id;
    r.name = unjson(u.name);
    r.display = unjson(u.display);
    r.avatar = jstr(httpGet(L"https://thumbnails.roblox.com/v1/users/avatar-headshot?userIds=" + wide(u.id) + L"&size=150x150&format=Png"), "imageUrl");
    r.sealed = seal(s.cookie);
    r.state = "ok";
    if (r.sealed.empty() || !saveAccount(r, false)) {
        note(L"Windows couldn't save the account");
        return false;
    }
    note(L"Added " + wide(r.name));
    sendAccounts();
    return true;
}

// Loads an account, runs one conversation with Roblox, then saves whatever changed.
rbxacc::Result withAccount(const std::wstring& id, std::string& name, const std::function<rbxacc::Result(rbxacc::Session&)>& job) {
    std::lock_guard<std::mutex> net(accountNet);
    rbxacc::Record r = loadAccount(id);
    rbxacc::Session s;
    s.send = winSend;
    s.cookie = unseal(r.sealed);
    name = r.name;
    // Copied to another PC or Windows user, the cookie can't be decrypted and has to be added again.
    rbxacc::Result res = s.cookie.empty() ? rbxacc::Expired : job(s);
    bool changed = false;
    if (s.rotated) {
        std::string sealed = seal(s.cookie);
        if (!sealed.empty()) { r.sealed = sealed; changed = true; }
    }
    std::string state = res == rbxacc::Ok ? "ok" : res == rbxacc::Expired ? "expired" : r.state;
    if (state != r.state) { r.state = state; changed = true; }
    if (changed) saveAccount(r, true);
    return res;
}

void checkAccount(const std::wstring& id) {
    std::thread([id] {
        std::string name;
        rbxacc::User u;
        rbxacc::Result res = withAccount(id, name, [&](rbxacc::Session& s) { return rbxacc::whoAmI(s, u); });
        note(res == rbxacc::Ok ? wide(name) + L" is signed in" : std::wstring(why(res)));
        sendAccounts();
    }).detach();
}
void removeAccount(const std::wstring& id) {
    std::error_code e;
    {
        std::lock_guard<std::mutex> lock(accountFiles);
        fs::remove(accountFile(id), e);
    }
    if (get(KEY, L"account") == id) put(KEY, L"account", L"");
    sendAccounts();
}

// ---- launching ----
std::wstring takeLaunchAs() {
    std::lock_guard<std::mutex> lock(launchAsLock);
    std::wstring id;
    id.swap(launchAs);
    return id;
}
// Called by launch() just before Roblox starts, on its thread. Turns `arg` into a signed launch link.
// False means don't launch: starting anyway would use whichever account Roblox remembers.
bool useAccount(std::wstring& arg, std::wstring id) {
    bool chosen = !id.empty();
    if (!chosen) id = get(KEY, L"account");
    if (id.empty() || !digits(id)) return true;
    if (arg.rfind(L"roblox-player:", 0) == 0) return true;  // the website already signed this one
    std::string place, job;
    if (!rbxacc::launchTarget(utf8(arg), place, job)) {
        say(L"That link can't be opened as a saved account", -1);
        return false;
    }
    say(L"Signing in to your account", 97);
    std::string name, ticket;
    rbxacc::Result res = withAccount(id, name, [&](rbxacc::Session& s) { return rbxacc::authTicket(s, ticket); });
    if (res != rbxacc::Ok) {
        say(why(res), -1);
        sendAccounts();
        return false;
    }
    std::random_device rd;
    std::mt19937_64 rng(((unsigned long long)rd() << 32) ^ rd() ^ GetTickCount64());
    std::string tracker = std::to_string(100000000000ULL + rng() % 900000000000ULL), joinId;
    for (int i = 0; i < 32; i++) {
        if (i == 8 || i == 12 || i == 16 || i == 20) joinId += '-';
        joinId += "0123456789abcdef"[rng() % 16];
    }
    long long now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    arg = wide(rbxacc::launchUri(ticket, place, job, tracker, now, joinId));
    return true;
}
void playAs(const std::wstring& id, const std::wstring& place) {
    if (!digits(id) || (!place.empty() && !digits(place))) return;
    if (busy) return note(L"Already launching something");
    {
        std::lock_guard<std::mutex> lock(launchAsLock);
        launchAs = id;
    }
    link = place.empty() ? L"" : L"roblox://experiences/start?placeId=" + place;
    toPage(L"busy(true)");
    start();
}

// ---- normal sign-in: Roblox's own login page in a separate window with its own cookie jar ----
// The password is typed into roblox.com; Godless only reads the session cookie that results.
const IID IID_Web2 = {0x9e8f0cf8, 0xe670, 0x4b5e, {0xb2, 0xbc, 0x73, 0xe0, 0x61, 0xe3, 0x18, 0x4c}};
struct SignIn {
    HWND hwnd = 0;
    ICoreWebView2Controller* ctl = nullptr;
    ICoreWebView2* web = nullptr;
    ICoreWebView2CookieManager* jar = nullptr;
    unsigned run = 0;  // callbacks from a window that has since closed are dropped
    bool asking = false, checking = false;
    ULONGLONG notBefore = 0;
} signIn;

void pollCookies() {
    if (!signIn.jar || signIn.asking || signIn.checking || GetTickCount64() < signIn.notBefore) return;
    signIn.asking = true;
    unsigned run = signIn.run;
    auto got = new H<ICoreWebView2GetCookiesCompletedHandler, HRESULT, ICoreWebView2CookieList*>([run](HRESULT hr, ICoreWebView2CookieList* list) -> HRESULT {
        if (run != signIn.run) return S_OK;
        signIn.asking = false;
        UINT count = 0;
        if (FAILED(hr) || !list || FAILED(list->get_Count(&count))) return S_OK;
        std::string cookie;
        for (UINT i = 0; i < count; i++) {
            ICoreWebView2Cookie* c = nullptr;
            if (FAILED(list->GetValueAtIndex(i, &c)) || !c) continue;
            LPWSTR name = nullptr, value = nullptr;
            if (SUCCEEDED(c->get_Name(&name)) && name && !wcscmp(name, L".ROBLOSECURITY") && SUCCEEDED(c->get_Value(&value)) && value)
                cookie = rbxacc::cleanCookie(utf8(value));
            CoTaskMemFree(name);
            CoTaskMemFree(value);
            c->Release();
        }
        if (cookie.empty()) return S_OK;  // not signed in yet
        signIn.checking = true;
        HWND to = signIn.hwnd;
        std::thread([cookie, to, run] {
            bool ok = addAccount(cookie);
            PostMessageW(to, WM_APP + 9, run, ok);
        }).detach();
        return S_OK;
    });
    signIn.jar->GetCookies(L"https://www.roblox.com", got);
    got->Release();
}

LRESULT CALLBACK signInProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_TIMER) { pollCookies(); return 0; }
    if (m == WM_SIZE && signIn.ctl) { RECT r; GetClientRect(h, &r); signIn.ctl->put_Bounds(r); return 0; }
    if (m == WM_APP + 9) {
        if ((unsigned)w != signIn.run) return 0;
        if (l) DestroyWindow(h);
        else { signIn.checking = false; signIn.notBefore = GetTickCount64() + 5000; }
        return 0;
    }
    if (m == WM_DESTROY) {
        KillTimer(h, 1);
        // Forget the session locally. Never "log out": that would end the session we just saved.
        if (signIn.jar) { signIn.jar->DeleteAllCookies(); signIn.jar->Release(); }
        if (signIn.web) signIn.web->Release();
        if (signIn.ctl) { signIn.ctl->Close(); signIn.ctl->Release(); }
        unsigned next = signIn.run + 1;
        signIn = SignIn();
        signIn.run = next;
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

void signInFailed(const wchar_t* text) {
    note(text);
    if (signIn.hwnd) DestroyWindow(signIn.hwnd);
}

// Posted to the main window (WM_APP+8): WebView2 must not be created from inside one of its own callbacks.
void openSignIn() {
    if (signIn.hwnd) { SetForegroundWindow(signIn.hwnd); return; }
    HINSTANCE app = GetModuleHandleW(0);
    static bool registered = false;
    if (!registered) {
        WNDCLASSW c{};
        c.lpfnWndProc = signInProc;
        c.hInstance = app;
        c.lpszClassName = L"GodlessSignIn";
        c.hIcon = LoadIconW(app, MAKEINTRESOURCEW(1));
        c.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
        registered = RegisterClassW(&c) != 0;
    }
    HDC dc = GetDC(0);
    int d = GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(0, dc);
    RECT area{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0);
    int w = 520 * d / 96, h = 720 * d / 96, tall = area.bottom - area.top;
    if (h > tall) h = tall;
    signIn.hwnd = CreateWindowExW(0, L"GodlessSignIn", L"Sign in to Roblox - roblox.com", WS_OVERLAPPEDWINDOW,
                                  (area.left + area.right - w) / 2, (area.top + area.bottom - h) / 2, w, h, win, 0, app, 0);
    if (!signIn.hwnd) return;
    ShowWindow(signIn.hwnd, SW_SHOW);

    typedef HRESULT(STDAPICALLTYPE * Make)(PCWSTR, PCWSTR, void*, ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler*);
    Make make = (Make)(void*)GetProcAddress(LoadLibraryW((base + L"\\WebView2Loader.dll").c_str()), "CreateCoreWebView2EnvironmentWithOptions");
    if (!make) return signInFailed(L"Couldn't open the sign-in window");
    unsigned run = signIn.run;
    auto ready = new H<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler, HRESULT, ICoreWebView2Environment*>([run](HRESULT, ICoreWebView2Environment* env) -> HRESULT {
        if (run != signIn.run) return S_OK;
        if (!env) { signInFailed(L"Couldn't open the sign-in window"); return S_OK; }
        auto made = new H<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler, HRESULT, ICoreWebView2Controller*>([run](HRESULT, ICoreWebView2Controller* c) -> HRESULT {
            if (run != signIn.run) { if (c) c->Close(); return S_OK; }
            if (!c) { signInFailed(L"Couldn't open the sign-in window"); return S_OK; }
            signIn.ctl = c;
            c->AddRef();
            c->get_CoreWebView2(&signIn.web);
            ICoreWebView2_2* web2 = nullptr;
            if (signIn.web && SUCCEEDED(signIn.web->QueryInterface(IID_Web2, (void**)&web2)) && web2) {
                web2->get_CookieManager(&signIn.jar);
                web2->Release();
            }
            if (!signIn.jar) { signInFailed(L"Update the Microsoft Edge WebView2 Runtime to use Sign in"); return S_OK; }
            signIn.jar->DeleteAllCookies();  // always start signed out
            RECT r;
            GetClientRect(signIn.hwnd, &r);
            c->put_Bounds(r);
            signIn.web->Navigate(L"https://www.roblox.com/login");
            SetTimer(signIn.hwnd, 1, 1000, 0);
            return S_OK;
        });
        env->CreateCoreWebView2Controller(signIn.hwnd, made);
        made->Release();
        return S_OK;
    });
    HRESULT hr = make(0, (base + L"\\login").c_str(), 0, ready);
    ready->Release();
    if (FAILED(hr)) signInFailed(L"Couldn't open the sign-in window");
}

// ---- messages from the page, all prefixed "acc:" ----
void accountMsg(const std::wstring& m) {
    auto colon = m.find(L':');
    std::wstring cmd = m.substr(0, colon), arg = colon == std::wstring::npos ? L"" : m.substr(colon + 1);
    if (cmd == L"list") sendAccounts();
    else if (cmd == L"login") PostMessageW(win, WM_APP + 8, 0, 0);
    else if (cmd == L"cookie") {
        // A cookie contains '|' and ':', so the whole rest of the message is the value.
        std::string cookie = rbxacc::cleanCookie(utf8(arg));
        if (cookie.empty()) return note(L"That isn't a .ROBLOSECURITY cookie");
        note(L"Checking with Roblox");
        std::thread([cookie] { addAccount(cookie); }).detach();
    } else if (cmd == L"default") {
        if (arg.empty() || digits(arg)) put(KEY, L"account", arg);
        sendAccounts();
    } else if (cmd == L"check" && digits(arg)) checkAccount(arg);
    else if (cmd == L"remove" && digits(arg)) removeAccount(arg);
    else if (cmd == L"play") {
        auto bar = arg.find(L'|');
        if (bar != std::wstring::npos) playAs(arg.substr(0, bar), arg.substr(bar + 1));
    }
}

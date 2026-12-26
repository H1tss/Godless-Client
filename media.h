// Windows media controls (SMTC): real cover art, title, progress and buttons for Spotify, YouTube Music, etc.
// MinGW ships no header for this WinRT API, so the few methods used are called by vtable slot.
// Interface IDs and slot order come from Microsoft's metadata (the `windows` Rust crate, 0.58).
// If anything is unavailable, the launcher falls back to reading Spotify's window title.
// spicey miniplayer frrrrrrrrr
#pragma once

std::atomic<bool> smtcLive{false};
std::atomic<bool> smtcSession{false};  // something is there to control
std::atomic<int> mediaCmd{0};          // 1 previous, 2 toggle, 3 next, 4 seek
std::atomic<long long> mediaSeek{0};   // 100 ns units

namespace smtc {
typedef HRESULT(WINAPI* RoInit_t)(int);
typedef HRESULT(WINAPI* Factory_t)(void*, REFIID, void**);
typedef HRESULT(WINAPI* MakeStr_t)(const wchar_t*, UINT32, void**);
typedef const wchar_t*(WINAPI* RawStr_t)(void*, UINT32*);
typedef HRESULT(WINAPI* FreeStr_t)(void*);
typedef HRESULT(WINAPI* ToStream_t)(IUnknown*, REFIID, void**);
RawStr_t rawStr; FreeStr_t freeStr;

const IID IID_Statics = {0x2050c4ee, 0x11a0, 0x57de, {0xae, 0xd7, 0xc9, 0x7c, 0x70, 0x33, 0x82, 0x45}};
const IID IID_Async = {0x00000036, 0, 0, {0xc0, 0, 0, 0, 0, 0, 0, 0x46}};

template <class... A> HRESULT call(void* o, int slot, A... a) {
    return ((HRESULT(STDMETHODCALLTYPE*)(void*, A...))(*(void***)o)[slot])(o, a...);
}
struct Com {  // releases whatever it holds
    void* p = nullptr;
    Com() = default;
    Com(const Com&) = delete;
    ~Com() { reset(); }
    void reset() { if (p) ((IUnknown*)p)->Release(); p = nullptr; }
    void** out() { reset(); return &p; }
    explicit operator bool() const { return p != nullptr; }
};

// Waits for an IAsyncOperation and hands back its result.
template <class T> bool await(void* op, T* result) {
    Com info;
    if (!op || ((IUnknown*)op)->QueryInterface(IID_Async, info.out())) return false;
    for (int i = 0; i < 200; i++) {
        int status = 0;
        if (call(info.p, 7, &status)) return false;
        if (status == 1) return !call(op, 8, result);
        if (status > 1) return false;
        Sleep(10);
    }
    return false;
}
std::wstring text(void* object, int slot) {
    void* s = nullptr;
    if (call(object, slot, &s) || !s) return L"";
    UINT32 n = 0;
    const wchar_t* p = rawStr(s, &n);
    std::wstring out(p, n);
    freeStr(s);
    return out;
}

// Spotify if it is playing, otherwise whatever else is playing, otherwise Windows' current session.
bool pick(void* manager, Com& chosen, bool& playing) {
    Com list;
    unsigned count = 0;
    chosen.reset();
    playing = false;
    int best = 0;
    if (!call(manager, 7, list.out()) && list && !call(list.p, 7, &count)) {
        for (unsigned i = 0; i < count; i++) {
            Com s, info;
            if (call(list.p, 6, i, s.out()) || !s) continue;
            int status = 0;
            if (!call(s.p, 9, info.out()) && info) call(info.p, 7, &status);
            std::wstring app = text(s.p, 6);
            bool spotify = app.find(L"Spotify") != std::wstring::npos;
            int score = 1 + (status == 4 ? 4 : 0) + (spotify ? 2 : 0);
            if (score > best) {
                best = score;
                playing = status == 4;
                chosen.reset();
                chosen.p = s.p;
                s.p = nullptr;
            }
        }
    }
    return (bool)chosen;
}

std::string thumbnail(void* props, ToStream_t toStream) {
    Com ref, op, stream, is;
    std::string bytes;
    if (call(props, 15, ref.out()) || !ref) return bytes;
    if (call(ref.p, 6, op.out()) || !await(op.p, stream.out()) || !stream) return bytes;
    if (toStream((IUnknown*)stream.p, IID_IStream, is.out()) || !is) return bytes;
    char buf[16384];
    ULONG got = 0;
    while (bytes.size() < 4u << 20 && SUCCEEDED(((IStream*)is.p)->Read(buf, sizeof buf, &got)) && got) bytes.append(buf, got);
    return bytes;
}

void run(std::function<void(const std::wstring&)> post) {
    HMODULE base = LoadLibraryW(L"combase.dll"), core = LoadLibraryW(L"shcore.dll");
    if (!base || !core) return;
    auto init = (RoInit_t)(void*)GetProcAddress(base, "RoInitialize");
    auto factory = (Factory_t)(void*)GetProcAddress(base, "RoGetActivationFactory");
    auto make = (MakeStr_t)(void*)GetProcAddress(base, "WindowsCreateString");
    rawStr = (RawStr_t)(void*)GetProcAddress(base, "WindowsGetStringRawBuffer");
    freeStr = (FreeStr_t)(void*)GetProcAddress(base, "WindowsDeleteString");
    auto toStream = (ToStream_t)(void*)GetProcAddress(core, "CreateStreamOverRandomAccessStream");
    if (!init || !factory || !make || !rawStr || !freeStr || !toStream || init(1) < 0) return;

    const wchar_t* name = L"Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager";
    void* cls = nullptr;
    Com statics, op, manager;
    if (make(name, wcslen(name), &cls) || factory(cls, IID_Statics, statics.out()) || !statics) return;
    if (call(statics.p, 6, op.out()) || !await(op.p, manager.out()) || !manager) return;
    smtcLive = true;

    std::wstring shown;
    int artTries = 0, tick = 0;
    std::string lastArt;
    for (;; Sleep(250), tick++) {
        int cmd = mediaCmd.exchange(0);
        if (tick % 4 && !cmd) continue;
        Com session;
        bool playing = false;
        smtcSession = pick(manager.p, session, playing);
        if (!smtcSession) {
            shown.clear();
            post(L"media('','',0,0,0)");
            continue;
        }
        if (cmd) {
            Com action;
            if (cmd == 1) call(session.p, 17, action.out());
            if (cmd == 2) call(session.p, 20, action.out());
            if (cmd == 3) call(session.p, 16, action.out());
            if (cmd == 4) call(session.p, 24, (long long)mediaSeek, action.out());
            continue;
        }
        Com propsOp, props, timeline;
        if (call(session.p, 7, propsOp.out()) || !await(propsOp.p, props.out()) || !props) continue;
        std::wstring title = text(props.p, 6), artist = text(props.p, 9);
        long long end = 0, pos = 0, updated = 0;
        if (!call(session.p, 8, timeline.out()) && timeline) {
            call(timeline.p, 7, &end);
            call(timeline.p, 10, &pos);
            call(timeline.p, 11, &updated);
        }
        if (playing && updated > 0) {
            FILETIME ft;
            GetSystemTimeAsFileTime(&ft);
            long long now = ((long long)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
            if (now > updated && now - updated < 36000000000LL) pos += now - updated;
        }
        if (end > 0 && pos > end) pos = end;
        post(L"media('" + esc(title) + L"','" + esc(artist) + L"'," + (playing ? L"1," : L"0,") +
             std::to_wstring(pos / 10000000) + L"," + std::to_wstring(end / 10000000) + L")");

        // The thumbnail often arrives a moment after the title, so look again a few times.
        std::wstring key = title + L"\n" + artist;
        if (key != shown) { shown = key; artTries = 4; lastArt.clear(); }
        if (artTries > 0) {
            artTries--;
            std::string art = thumbnail(props.p, toStream);
            if (!art.empty() && art != lastArt) {
                lastArt = art;
                std::string b = b64(art);
                post(L"mediaArt('" + esc(title) + L"','" + std::wstring(b.begin(), b.end()) + L"')");
            }
        }
    }
}
}  // namespace smtc

// Roblox account logic with no Windows calls in it, so tools/accounts_test can run it on any machine.
// ik u gnna use this for dahood stand lil dahoodian dahoodish dahoodify type shit lol.
#pragma once
#include <functional>
#include <sstream>
#include <string>
#include <vector>

namespace rbxacc {

struct Request { std::string method, url, headers, body; };  // headers: "Name: value\r\n" lines
struct Response {
    int status = 0;  // 0: no reply at all
    std::string body, csrf, ticket, challenge;
    std::vector<std::string> setCookies;
};
using Transport = std::function<Response(const Request&)>;

enum Result { Ok, Expired, Offline, RateLimited, Challenge, Refused };

// Accepts the bare value, ".ROBLOSECURITY=value;" or a whole Cookie header. "" if it can't be a cookie.
// Nothing that could break out of an HTTP header survives.
inline std::string cleanCookie(std::string s) {
    size_t at = s.find(".ROBLOSECURITY=");
    if (at != std::string::npos) s = s.substr(at + 15);
    s = s.substr(0, s.find(';'));
    const char* junk = " \t\r\n\"'";
    size_t a = s.find_first_not_of(junk);
    if (a == std::string::npos) return "";
    s = s.substr(a, s.find_last_not_of(junk) - a + 1);
    if (s.size() < 100 || s.size() > 8000) return "";
    for (unsigned char c : s)
        if (c <= 0x20 || c >= 0x7f || c == ',' || c == '"' || c == '\\') return "";
    return s;
}

// The cookie only ever goes to these two hosts.
inline bool allowed(const std::string& url) {
    return url.rfind("https://users.roblox.com/", 0) == 0 || url.rfind("https://auth.roblox.com/", 0) == 0;
}

struct Session {
    Transport send;
    std::string cookie, csrf;
    bool rotated = false;  // Roblox replaced the cookie: save it, the old one will stop working

    Response call(const std::string& method, const std::string& url, const std::string& body = "") {
        if (!allowed(url)) return Response();
        std::string h = "Cookie: .ROBLOSECURITY=" + cookie +
                        "\r\nAccept: application/json\r\nReferer: https://www.roblox.com/\r\nOrigin: https://www.roblox.com\r\n";
        if (method == "POST") h += "Content-Type: application/json\r\n";
        if (!csrf.empty()) h += "x-csrf-token: " + csrf + "\r\n";
        Response r = send(Request{method, url, h, body});
        for (auto& line : r.setCookies) {
            if (line.rfind(".ROBLOSECURITY=", 0) != 0) continue;
            std::string v = cleanCookie(line);  // an empty value (sign-out) is ignored
            if (!v.empty() && v != cookie) { cookie = v; rotated = true; }
        }
        return r;
    }
};

inline Result failure(const Response& r) {
    if (r.status == 0 || r.status >= 500) return Offline;
    if (r.status == 401) return Expired;
    if (r.status == 429) return RateLimited;
    if (r.status == 403 && !r.challenge.empty()) return Challenge;
    return Refused;
}

inline size_t jsonValue(const std::string& j, const std::string& key) {
    size_t a = j.find("\"" + key + "\"");
    if (a == std::string::npos) return a;
    a = j.find_first_not_of(" \t\r\n", a + key.size() + 2);
    if (a == std::string::npos || j[a] != ':') return std::string::npos;
    return j.find_first_not_of(" \t\r\n", a + 1);
}
inline std::string jsonDigits(const std::string& j, const std::string& key) {
    std::string o;
    for (size_t a = jsonValue(j, key); a != std::string::npos && a < j.size() && j[a] >= '0' && j[a] <= '9'; a++) o += j[a];
    return o;
}
// The string's contents with its escapes left in place.
inline std::string jsonText(const std::string& j, const std::string& key) {
    size_t a = jsonValue(j, key);
    if (a == std::string::npos || j[a] != '"') return "";
    size_t z = ++a;
    while (z < j.size() && j[z] != '"') z += j[z] == '\\' ? 2 : 1;
    return z < j.size() ? j.substr(a, z - a) : "";
}

struct User { std::string id, name, display; };

inline Result whoAmI(Session& s, User& u) {
    Response r = s.call("GET", "https://users.roblox.com/v1/users/authenticated");
    if (r.status != 200) return failure(r);
    u.id = jsonDigits(r.body, "id");
    u.name = jsonText(r.body, "name");
    u.display = jsonText(r.body, "displayName");
    return u.id.empty() || u.id.size() > 19 ? Refused : Ok;
}

// A one-use ticket that signs the player in as this account. Same order as the website:
// fetch a client assertion, post it back, repeat once with the CSRF token Roblox hands out.
inline Result authTicket(Session& s, std::string& ticket) {
    Response a = s.call("GET", "https://auth.roblox.com/v1/client-assertion/");
    if (a.status == 401) return Expired;
    std::string body = a.status == 200 && !a.body.empty() && a.body[0] == '{' ? a.body : "{}";
    const std::string url = "https://auth.roblox.com/v1/authentication-ticket/";
    Response r = s.call("POST", url, body);
    if (r.status == 403 && !r.csrf.empty() && r.challenge.empty()) {
        s.csrf = r.csrf;
        r = s.call("POST", url, body);
    }
    if (r.status != 200) return failure(r);
    // '+' separates the fields of the launch link, so a ticket containing one would corrupt it.
    for (unsigned char c : r.ticket)
        if (c <= 0x20 || c >= 0x7f || c == '+' || c == '"') return Refused;
    if (r.ticket.empty()) return Refused;
    ticket = r.ticket;
    return Ok;
}

// What a launch should open. Empty link: the Roblox app. roblox://...placeId: that game.
// Anything with extra parameters (private servers, launch data) is refused rather than silently trimmed.
inline bool launchTarget(const std::string& link, std::string& place, std::string& job) {
    place.clear();
    job.clear();
    if (link.empty()) return true;
    if (link.rfind("roblox://", 0) != 0) return false;
    std::string q = link.substr(9);
    if (q.rfind("experiences/start?", 0) == 0) q = q.substr(18);
    std::istringstream parts(q);
    std::string part;
    while (std::getline(parts, part, '&')) {
        size_t eq = part.find('=');
        if (eq == std::string::npos) return false;
        std::string k = part.substr(0, eq), v = part.substr(eq + 1);
        if (k == "placeId" && v.find_first_not_of("0123456789") == std::string::npos) place = v;
        else if (k == "gameInstanceId" && v.find_first_not_of("0123456789abcdefABCDEF-") == std::string::npos) job = v;
        else return false;
    }
    return !place.empty();
}

inline std::string urlEncode(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string o;
    for (unsigned char c : s) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') o += c;
        else { o += '%'; o += hex[c >> 4]; o += hex[c & 15]; }
    }
    return o;
}

inline std::string launchUri(const std::string& ticket, const std::string& place, const std::string& job,
                             const std::string& tracker, long long millis, const std::string& joinId) {
    std::string s = std::string("roblox-player:1+launchmode:") + (place.empty() ? "app" : "play") + "+gameinfo:" + ticket +
                    "+launchtime:" + std::to_string(millis);
    if (!place.empty()) {
        std::string url = std::string("https://www.roblox.com/Game/PlaceLauncher.ashx?request=") + (job.empty() ? "RequestGame" : "RequestGameJob") +
                          "&browserTrackerId=" + tracker + "&placeId=" + place + (job.empty() ? "" : "&gameId=" + job) +
                          "&isPlayTogetherGame=false&joinAttemptId=" + joinId + "&joinAttemptOrigin=PlayButton";
        s += "+placelauncherurl:" + urlEncode(url);
    }
    return s + "+browsertrackerid:" + tracker + "+robloxLocale:en_us+gameLocale:en_us+LaunchExp:InApp";
}

// One saved account. `sealed` is the encrypted cookie as base64; the plain cookie is never written.
struct Record { std::string id, name, display, avatar, sealed, state; };

inline std::string serialize(const Record& r) {
    return r.id + "\n" + r.name + "\n" + r.display + "\n" + r.avatar + "\n" + r.sealed + "\n" + r.state + "\n";
}
inline Record parseRecord(const std::string& text) {
    Record r;
    std::istringstream f(text);
    for (std::string* field : {&r.id, &r.name, &r.display, &r.avatar, &r.sealed, &r.state}) std::getline(f, *field);
    return r;
}

}  // namespace rbxacc

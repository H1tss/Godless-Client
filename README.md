# Godless project notes (26 Dec 2026)

Top ten tung tung tung bootstrappers fr fr.

## Build (MinGW-w64)
Needs WebView2.h, WebView2EnvironmentOptions.h and the x64 WebView2Loader.dll (Microsoft WebView2 SDK).
With MinGW, also add an EventToken.h containing: #include <eventtoken.h>

## Account manager (accounts.h, accounts_core.h; 26 Dec 2026)
- Page messages start with "acc:". Page callbacks: accounts(json). The page never receives a cookie.
- Files: %LOCALAPPDATA%\GodlessClient\Accounts\<userId>.txt, cookie sealed with DPAPI. Keep it out of Mods/Store (shared setups).
- Launch: client-assertion, then authentication-ticket (CSRF retry), then a roblox-player: link for RobloxPlayerBeta.exe.
  Roblox changes this flow; if launching starts failing, compare with what the website sends.
- Rotated cookies (Set-Cookie) are saved after every conversation with Roblox.
- Logic test: sh tools/accounts_test/run.sh (any OS). The Windows layer has NOT been compiled against real headers or run.

## Features

Motion blur (Overlays over roblox or full desktop if you chose to do all of desktop).
meh fuck it im too lazy to list them all bruh but ik it has a tuff ass ui and miniplayer.

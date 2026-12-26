#include <windows.h>
#include <shlobj.h>
#include <urlmon.h>
#include <string>
#include <functional>
#include <thread>
#include <atomic>
#include <fstream>
#include <sstream>
#include <map>
#include <vector>
#include <filesystem>
#include <wincrypt.h>
#include <wininet.h>
#include <ctime>
#include <cmath>
#include <algorithm>
#include <mutex>
#include <set>
#include <commdlg.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <tlhelp32.h>
#include <cstring>
#include <regex>
namespace fs=std::filesystem;
#include "WebView2.h"
using std::wstring;
template<class I,class...A> struct H:I{std::function<HRESULT(A...)>f;LONG r=1;H(std::function<HRESULT(A...)>g):f(g){}
 HRESULT STDMETHODCALLTYPE QueryInterface(REFIID i,void**p)override{if(i==IID_IUnknown||i.Data4[0]!=0xC0){*p=this;AddRef();return S_OK;}*p=0;return E_NOINTERFACE;}
 ULONG STDMETHODCALLTYPE AddRef()override{return InterlockedIncrement(&r);}
 ULONG STDMETHODCALLTYPE Release()override{LONG n=InterlockedDecrement(&r);if(!n)delete this;return n;}
 HRESULT STDMETHODCALLTYPE Invoke(A...a)override{return f(a...);}};
HWND win;ICoreWebView2Controller*ctl;ICoreWebView2*web;wstring base,link;std::atomic<bool>busy;bool mini;std::atomic<DWORD>game;std::atomic<int>rad;
const wchar_t*KEY=L"Software\\GodlessClient",*CMD=L"Software\\Classes\\roblox-player\\shell\\open\\command";
wstring get(const wchar_t*k,const wchar_t*n,wstring d=L""){wchar_t b[1024];DWORD s=sizeof b;return RegGetValueW(HKEY_CURRENT_USER,k,n,RRF_RT_REG_SZ,0,b,&s)?d:wstring(b);}
void put(const wchar_t*k,const wchar_t*n,const wstring&v){RegSetKeyValueW(HKEY_CURRENT_USER,k,n,REG_SZ,v.c_str(),(v.size()+1)*2);}
wstring me(){wchar_t p[MAX_PATH];GetModuleFileNameW(0,p,MAX_PATH);return L"\""+wstring(p)+L"\" \"%1\"";}
wstring studioArg,PAGE;
void say(wstring text,int pct){PostMessageW(win,WM_APP,pct,(LPARAM)new wstring(text));}
bool dl(const wstring&u,const wstring&to){return URLDownloadToFileW(0,u.c_str(),to.c_str(),0,0)==S_OK;}
std::string slurp(const wstring&p){std::ifstream f(p.c_str(),std::ios::binary);std::stringstream s;s<<f.rdbuf();return s.str();}
bool run(wstring c,bool wait,DWORD*pid=0){STARTUPINFOW s{sizeof s};PROCESS_INFORMATION p;if(!CreateProcessW(0,&c[0],0,0,0,wait?CREATE_NO_WINDOW:0,0,0,&s,&p))return false;DWORD e=0;if(wait){WaitForSingleObject(p.hProcess,INFINITE);GetExitCodeProcess(p.hProcess,&e);}if(pid)*pid=p.dwProcessId;CloseHandle(p.hThread);CloseHandle(p.hProcess);return e==0;}
struct W{DWORD pid;wstring t;bool hit;};
BOOL CALLBACK ren(HWND h,LPARAM l){W*w=(W*)l;DWORD p;GetWindowThreadProcessId(h,&p);if(p==w->pid&&IsWindowVisible(h)){SetWindowTextW(h,w->t.c_str());HICON ic=LoadIconW(GetModuleHandleW(0),MAKEINTRESOURCEW(_wtoi(get(KEY,L"icon",L"1").c_str())));PostMessageW(h,WM_SETICON,ICON_BIG,(LPARAM)ic);PostMessageW(h,WM_SETICON,ICON_SMALL,(LPARAM)ic);w->hit=true;}return TRUE;}
const std::map<std::string,wstring>DIRS={{"RobloxApp.zip",L""},{"WebView2.zip",L""},{"Libraries.zip",L""},{"redist.zip",L""},{"shaders.zip",L"shaders"},{"ssl.zip",L"ssl"},{"WebView2RuntimeInstaller.zip",L"WebView2RuntimeInstaller"},{"content-avatar.zip",L"content\\avatar"},{"content-configs.zip",L"content\\configs"},{"content-fonts.zip",L"content\\fonts"},{"content-sky.zip",L"content\\sky"},{"content-sounds.zip",L"content\\sounds"},{"content-textures2.zip",L"content\\textures"},{"content-models.zip",L"content\\models"},{"content-platform-fonts.zip",L"PlatformContent\\pc\\fonts"},{"content-platform-dictionaries.zip",L"PlatformContent\\pc\\shared_compression_dictionaries"},{"content-terrain.zip",L"PlatformContent\\pc\\terrain"},{"content-textures3.zip",L"PlatformContent\\pc\\textures"},{"extracontent-luapackages.zip",L"ExtraContent\\LuaPackages"},{"extracontent-translations.zip",L"ExtraContent\\translations"},{"extracontent-models.zip",L"ExtraContent\\models"},{"extracontent-textures.zip",L"ExtraContent\\textures"},{"extracontent-places.zip",L"ExtraContent\\places"}};
DWORD dget(const wchar_t*k,const wchar_t*n,DWORD d){DWORD v,s=4;return RegGetValueW(HKEY_CURRENT_USER,k,n,RRF_RT_REG_DWORD,0,&v,&s)?d:v;}
const wchar_t*DVR=L"System\\GameConfigStore",*GPU=L"Software\\Microsoft\\DirectX\\UserGpuPreferences";
std::string nar(const wstring&w){return std::string(w.begin(),w.end());}
#include "util.h"
// MinGW's fs::copy_file fails with "File exists" even with overwrite_existing, so use the Win32 copy.
bool cp(const fs::path&a,const fs::path&b){std::error_code e;fs::create_directories(b.parent_path(),e);SetFileAttributesW(b.c_str(),FILE_ATTRIBUTE_NORMAL);return CopyFileW(a.c_str(),b.c_str(),FALSE);}
bool cptree(const fs::path&from,const fs::path&to){std::error_code e;bool ok=true;fs::create_directories(to,e);
 for(auto&f:fs::recursive_directory_iterator(from,e))if(f.is_regular_file(e))ok&=cp(f.path(),to/f.path().lexically_relative(from));return ok;}
// A custom font only takes effect if every font family points at it.
void fontFamilies(const fs::path&d,const fs::path&m){std::error_code e;if(!fs::exists(m/L"content\\fonts\\CustomFont.ttf",e))return;
 static const std::regex asset("\"assetId\"\\s*:\\s*\"[^\"]*\"");
 for(auto&f:fs::directory_iterator(d/L"content\\fonts\\families",e)){if(f.path().extension()!=L".json")continue;
  auto out=std::regex_replace(slurp(f.path().wstring()),asset,"\"assetId\": \"rbxasset://fonts/CustomFont.ttf\"");
  fs::create_directories(m/L"content\\fonts\\families",e);std::ofstream((m/L"content\\fonts\\families"/f.path().filename()).c_str(),std::ios::binary)<<out;}}
int apply(const wstring&dir,const wchar_t*exeName,bool mods,const wstring&src){std::error_code e;fs::path d=dir,o=d/L".orig",m=src+L"\\Mods",list=d/L".mods";int failed=0;
 {std::wifstream in(list.c_str());wstring r;while(std::getline(in,r)){if(fs::exists(o/r,e))failed+=!cp(o/r,d/r);else fs::remove(d/r,e);}}
 std::wofstream out(list.c_str());fs::create_directories(m,e);if(mods)fontFamilies(d,m);
 if(mods)for(auto&f:fs::recursive_directory_iterator(m,e))if(f.is_regular_file(e)){auto r=f.path().lexically_relative(m);auto t=d/r;
  if(fs::exists(t,e)&&!fs::exists(o/r,e)&&!cp(t,o/r)){failed++;continue;}
  if(cp(f.path(),t))out<<r.wstring()<<L"\n";else failed++;}
 // Upscaling: blank Roblox's own pointer (the overlay draws one). Listed in .mods, so the next launch restores it.
 if(mods&&get(KEY,L"fg")==L"1"&&_wtoi(get(KEY,L"fgscale",L"100").c_str())<100){static const unsigned char blank[]={137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,64,0,0,0,64,8,6,0,0,0,170,105,113,222,0,0,0,39,73,68,65,84,120,218,237,193,1,13,0,0,0,194,160,247,79,109,14,55,160,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,128,119,3,64,64,0,1,175,122,14,232,0,0,0,0,73,69,78,68,174,66,96,130};
  for(auto n:{L"ArrowCursor.png",L"ArrowFarCursor.png",L"IBeamCursor.png"}){auto r=fs::path(L"content\\textures\\Cursors\\KeyboardMouse")/n;auto t=d/r;
   if(!fs::exists(t,e)||(!fs::exists(o/r,e)&&!cp(t,o/r)))continue;std::ofstream(t.c_str(),std::ios::binary).write((const char*)blank,sizeof blank);out<<r.wstring()<<L"\n";}}
 fs::create_directories(d/L"ClientSettings",e);auto fl=mods?slurp(src+L"\\flags.json"):std::string();std::ofstream((dir+L"\\ClientSettings\\ClientAppSettings.json").c_str())<<(fl.empty()?"{}":fl);
 wstring exe=dir+L"\\"+exeName;if(get(KEY,L"gpu")==L"1")put(GPU,exe.c_str(),L"GpuPreference=2;");else RegDeleteKeyValueW(HKEY_CURRENT_USER,GPU,exe.c_str());return failed;}
void image(const wstring&m){std::error_code e;fs::path t=base+L"\\Mods\\content\\textures",cu=t/L"Cursors\\KeyboardMouse",em=t/L"ui\\Emotes\\Large\\SegmentedCircle.png";
 if(m[0]=='r'){fs::remove(cu/L"ArrowCursor.png",e);fs::remove(cu/L"ArrowFarCursor.png",e);fs::remove(em,e);return;}
 DWORD n=0;CryptStringToBinaryW(m.c_str()+1,0,CRYPT_STRING_BASE64,0,&n,0,0);std::string b(n,0);CryptStringToBinaryW(m.c_str()+1,0,CRYPT_STRING_BASE64,(BYTE*)&b[0],&n,0,0);
 auto save=[&](fs::path p){fs::create_directories(p.parent_path(),e);std::ofstream(p.c_str(),std::ios::binary).write(b.data(),n);};
 if(m[0]=='c'){save(cu/L"ArrowCursor.png");save(cu/L"ArrowFarCursor.png");}else save(em);}
void feed(){std::thread([]{UrlMkSetSessionOption(0x10000001,(void*)"WEAO-3PService",14,0);const wchar_t*u=L"https://weao.xyz/api/status/exploits";DeleteUrlCacheEntryW(u);
 wstring t=base+L"\\weao.json";std::string s=dl(u,t)?slurp(t):"";int n=MultiByteToWideChar(CP_UTF8,0,s.data(),s.size(),0,0);wstring*w=new wstring(n,0);if(n)MultiByteToWideChar(CP_UTF8,0,s.data(),s.size(),&(*w)[0],n);PostMessageW(win,WM_APP+1,0,(LPARAM)w);}).detach();}
fs::path local(){return fs::path(base).parent_path();}
std::string after(const std::string&s,const char*k,const char*stop){auto a=s.rfind(k);if(a==std::string::npos)return "";a+=strlen(k);return s.substr(a,s.find_first_of(stop,a)-a);}
const char*APPID="";
std::string web_get(const std::string&u){wstring w(u.begin(),u.end()),f=base+L"\\rp.json";DeleteUrlCacheEntryW(w.c_str());return dl(w,f)?slurp(f):"";}
std::string jstr(const std::string&j,const std::string&k){auto a=j.find("\""+k+"\":\"");if(a==std::string::npos)return "";a+=k.size()+4;auto z=a;while(z<j.size()&&j[z]!='"')z+=j[z]=='\\'?2:1;return j.substr(a,z-a);}
std::string newest(fs::file_time_type since){std::error_code e;fs::path best;for(auto&f:fs::directory_iterator(local()/L"Roblox\\logs",e))if(f.path().filename().wstring().find(L"Player")!=wstring::npos&&f.last_write_time(e)>=since){best=f.path();since=f.last_write_time(e);}return best.empty()?"":slurp(best.wstring());}
void track(const std::string&log,time_t&lastTick){time_t now=time(0),passed=now-lastTick;lastTick=now;
 auto npos=std::string::npos;auto j=log.rfind("! Joining game '"),l1=log.rfind("leaveUGCGameInternal"),l2=log.rfind("Time to disconnect replication data");
 if(j==npos||(l1!=npos&&l1>j)||(l2!=npos&&l2>j))return;auto u=log.rfind("universeid:");if(u==npos||u<j)return;
 auto id=wide(after(log,"universeid:",", \r\n"));auto place=after(log.substr(j,200),"' place "," \r\n");if(!digits(id)||!digits(wide(place)))return;
 {std::lock_guard<std::mutex>lock(gamesLock);Game g=loadGame(id);g.place=place;g.last=now;if(passed>0&&passed<60)g.seconds+=passed;saveGame(g);}fillIn(id);}
void presence(DWORD pid){game=pid;auto since=fs::file_time_type::clock::now();HANDLE pr=OpenProcess(SYNCHRONIZE,0,pid),h=INVALID_HANDLE_VALUE;
 if(*APPID&&get(KEY,L"rp0",L"1")==L"1")h=CreateFileW(L"\\\\.\\pipe\\discord-ipc-0",GENERIC_READ|GENERIC_WRITE,0,0,OPEN_EXISTING,0,0);
 auto tx=[&](int op,const std::string&j){int hd[2]={op,(int)j.size()};DWORD n;char b[8192];WriteFile(h,hd,8,&n,0);WriteFile(h,j.data(),j.size(),&n,0);ReadFile(h,b,sizeof b,&n,0);};
 if(h!=INVALID_HANDLE_VALUE)tx(0,std::string("{\"v\":1,\"client_id\":\"")+APPID+"\"}");
 time_t t0=time(0),lastTick=t0;std::string seen="?";
 do{auto s=newest(since);track(s,lastTick);if(h==INVALID_HANDLE_VALUE)continue;auto npos=std::string::npos;auto j=s.rfind("! Joining game '"),l1=s.rfind("leaveUGCGameInternal"),l2=s.rfind("Time to disconnect replication data");
  bool in=j!=npos&&(l1==npos||l1<j)&&(l2==npos||l2<j);std::string job,place,uni,user;
  if(in){job=after(s,"! Joining game '","'");place=after(s.substr(j,200),"' place "," \r\n");auto u=s.rfind("universeid:");if(u!=npos&&u>j){uni=after(s,"universeid:",", \r\n");user=after(s,"userid:",", \r\n");}}
  bool g=get(KEY,L"rp1",L"1")==L"1",acc=get(KEY,L"rp2",L"0")==L"1",join=get(KEY,L"rp3",L"0")==L"1";
  auto key=job+uni+std::to_string(g*4+acc*2+join);if(key==seen)continue;seen=key;
  std::string name,icon,who,head,assets;
  if(g&&!uni.empty()){name=jstr(web_get("https://games.roblox.com/v1/games?universeIds="+uni),"name");icon=jstr(web_get("https://thumbnails.roblox.com/v1/games/icons?universeIds="+uni+"&size=512x512&format=Png"),"imageUrl");}
  if(acc&&!user.empty()){who=jstr(web_get("https://users.roblox.com/v1/users/"+user),"name");head=jstr(web_get("https://thumbnails.roblox.com/v1/users/avatar-headshot?userIds="+user+"&size=150x150&format=Png"),"imageUrl");}
  auto act="{\"details\":\""+(name.empty()?std::string(in?"Playing Roblox":"In the menu"):name)+"\",\"timestamps\":{\"start\":"+std::to_string(t0)+"}";
  if(!who.empty())act+=",\"state\":\"as @"+who+"\"";
  if(!icon.empty())assets="\"large_image\":\""+icon+"\"";
  if(!head.empty())assets+=(assets.empty()?"":",")+std::string("\"small_image\":\"")+head+"\",\"small_text\":\""+who+"\"";
  if(!assets.empty())act+=",\"assets\":{"+assets+"}";
  if(join&&in&&!job.empty())act+=",\"buttons\":[{\"label\":\"Join server\",\"url\":\"https://www.roblox.com/games/start?placeId="+place+"&gameInstanceId="+job+"\"}]";
  tx(1,"{\"cmd\":\"SET_ACTIVITY\",\"nonce\":\"1\",\"args\":{\"pid\":"+std::to_string(pid)+",\"activity\":"+act+"}}}");
 }while(WaitForSingleObject(pr,5000)==WAIT_TIMEOUT);
 game=0;put(KEY,L"played",std::to_wstring(_wtoi(get(KEY,L"played",L"0").c_str())+(int)(time(0)-t0)));if(h!=INVALID_HANDLE_VALUE)CloseHandle(h);CloseHandle(pr);}
// Studio ships everything the player does (minus RobloxApp.zip) plus these.
const std::map<std::string,wstring>STUDIO={{"RobloxStudio.zip",L""},{"LibrariesQt5.zip",L""},{"content-studio_svg_textures.zip",L"content\\studio_svg_textures"},{"content-qt_translations.zip",L"content\\qt_translations"},{"content-api-docs.zip",L"content\\api_docs"},{"extracontent-scripts.zip",L"ExtraContent\\scripts"},{"studiocontent-models.zip",L"StudioContent\\models"},{"studiocontent-textures.zip",L"StudioContent\\textures"},{"BuiltInPlugins.zip",L"BuiltInPlugins"},{"BuiltInStandalonePlugins.zip",L"BuiltInStandalonePlugins"},{"ApplicationConfig.zip",L"ApplicationConfig"},{"Plugins.zip",L"Plugins"},{"Qml.zip",L"Qml"},{"StudioFonts.zip",L"StudioFonts"},{"RibbonConfig.zip",L"RibbonConfig"}};
bool install(const wstring&ver,const wstring&dir,bool studio){
 auto fail=[](wstring m){say(m,-1);return false;};
 if(GetFileAttributesW((dir+L"\\.ok").c_str())!=INVALID_FILE_ATTRIBUTES)return true;
 wstring tmp=base+L"\\tmp",cdn=L"https://setup.rbxcdn.com/"+ver+L"-";
 if(!dl(cdn+L"rbxPkgManifest.txt",tmp))return fail(L"Couldn't get the file list.");
 std::istringstream m(slurp(tmp));std::string name,md5,packed,size;m>>name;
 struct Pkg{std::string name;unsigned long long bytes;wstring sub;};std::vector<Pkg>pkgs;unsigned long long total=0,done=0;
 while(m>>name>>md5>>packed>>size){wstring sub;auto s=STUDIO.find(name);
  if(studio&&s!=STUDIO.end())sub=s->second;else{auto d=DIRS.find(name);if(d==DIRS.end())continue;sub=d->second;}
  pkgs.push_back({name,strtoull(packed.c_str(),0,10),sub});total+=pkgs.back().bytes;}
 if(pkgs.empty())return fail(L"Roblox sent an unexpected file list.");
 SHCreateDirectoryExW(0,dir.c_str(),0);
 ULONGLONG shown=0,mark=GetTickCount64();unsigned long long markBytes=0;double speed=0;
 auto report=[&](const wchar_t*what){ULONGLONG now=GetTickCount64();if(now-mark>=1000){speed=(done-markBytes)/1048.576/(now-mark);mark=now;markBytes=done;}
  wchar_t t[160];swprintf(t,160,L"%ls  %llu / %llu MB  -  %.1f MB/s",what,done>>20,total>>20,speed);say(t,(int)(total?done*95/total:0));shown=now;};
 for(auto&k:pkgs){
  wstring out=dir+L"\\"+k.sub,zip=base+L"\\pkg.zip";SHCreateDirectoryExW(0,out.c_str(),0);
  if(out.back()=='\\')out.pop_back();
  auto before=done;const wchar_t*what=studio?L"Downloading Studio":L"Downloading Roblox";
  if(!download(cdn+wide(k.name),zip,[&](DWORD n){done+=n;if(GetTickCount64()-shown>200)report(what);})||done-before!=k.bytes)return fail(L"A download failed. Press launch to retry.");
  report(L"Unpacking");
  if(!run(L"tar.exe -xf \""+zip+L"\" -C \""+out+L"\"",true))return fail(L"Couldn't unpack a file.");
  DeleteFileW(zip.c_str());}
 std::ofstream((dir+L"\\AppSettings.xml").c_str())<<"<?xml version=\"1.0\" encoding=\"UTF-8\"?><Settings><ContentFolder>content</ContentFolder><BaseUrl>http://www.roblox.com</BaseUrl></Settings>";
 std::ofstream((dir+L"\\.ok").c_str())<<"1";return true;}
wstring latest(const wchar_t*binary){wstring tmp=base+L"\\tmp";
 if(!dl(L"https://clientsettingscdn.roblox.com/v2/client-version/"+wstring(binary)+L"?t="+std::to_wstring(GetTickCount()),tmp)){say(L"Can't reach Roblox. Check your internet.",-1);return L"";}
 auto v=jstr(slurp(tmp),"clientVersionUpload");if(v.empty())say(L"Roblox sent an unexpected reply.",-1);return wstring(v.begin(),v.end());}
bool setCap(int v);
bool useAccount(wstring&arg,wstring id);wstring takeLaunchAs();
void launch(bool studio){
 wstring as=takeLaunchAs();  // consumed even if this launch fails, so it never carries over
 say(L"Checking for updates",0);
 wstring ver=studio?L"":get(KEY,L"pin");if(ver.empty())ver=latest(studio?L"WindowsStudio64":L"WindowsPlayer");
 if(ver.empty()){busy=false;return;}
 wstring dir=base+(studio?L"\\Studio\\":L"\\Versions\\")+ver;
 if(!install(ver,dir,studio)){busy=false;return;}
 const wchar_t*exe=studio?L"RobloxStudioBeta.exe":L"RobloxPlayerBeta.exe";
 wstring src=base,prof;
 if(!studio){auto place=placeInLink(link);if(!place.empty()){auto id=universeOf(place);if(!id.empty()){std::lock_guard<std::mutex>lock(gamesLock);prof=profileName(wide(loadGame(id).profile));}}
  std::error_code e;if(!prof.empty()&&fs::exists(fs::path(base)/L"Profiles"/prof,e)){src=base+L"\\Profiles\\"+prof;say(L"Using your "+prof+L" setup for this game",96);}
  auto cap=get(KEY,L"fps");if(!cap.empty()&&!processRunning(L"RobloxPlayerBeta.exe"))setCap(_wtoi(cap.c_str()));}
 if(apply(dir,exe,!studio||get(KEY,L"smods",L"1")==L"1",src))say(L"Some mods couldn't be applied. Close Roblox and launch again.",-2);
 wstring&arg=studio?studioArg:link;
 // Last thing before starting: the sign-in ticket is short-lived, so it must not wait behind a download.
 if(!studio&&!useAccount(arg,as)){arg.clear();busy=false;return;}
 W w{0,get(KEY,L"title",L"Godless Client"),false};
 if(!run(L"\""+dir+L"\\"+exe+L"\""+(arg.empty()?L"":L" \""+arg+L"\""),false,&w.pid)){say(L"Roblox wouldn't start.",-1);busy=false;return;}
 arg.clear();say(studio?L"Roblox Studio is running":L"Roblox is running",100);
 if(studio){busy=false;return;}
 for(int i=0;i<60&&!w.hit;i++){Sleep(500);EnumWindows(ren,(LPARAM)&w);}
 busy=false;presence(w.pid);}
void start(bool studio=false){if(!busy.exchange(true))std::thread(launch,studio).detach();}
// Studio signs in through the browser, which needs these two link types to point somewhere.
wstring stcmd(){wchar_t p[MAX_PATH];GetModuleFileNameW(0,p,MAX_PATH);return L"\""+wstring(p)+L"\" -studio \"%1\"";}
bool linksOn(){return get(L"Software\\Classes\\roblox-studio-auth\\shell\\open\\command",0)==stcmd();}
void studioLinks(bool on){for(wstring p:{L"roblox-studio",L"roblox-studio-auth"}){wstring k=L"Software\\Classes\\"+p+L"\\shell\\open\\command",bk=L"old_"+p;auto cur=get(k.c_str(),0);
  if(on){if(cur!=stcmd())put(KEY,bk.c_str(),cur);put(k.c_str(),0,stcmd());put((L"Software\\Classes\\"+p).c_str(),L"URL Protocol",L"");}
  else if(cur==stcmd()){auto old=get(KEY,bk.c_str());if(!old.empty())put(k.c_str(),0,old);else RegDeleteKeyValueW(HKEY_CURRENT_USER,k.c_str(),0);}}}
fs::path installedStudio(){std::error_code e;fs::path best;fs::file_time_type t{};
 for(auto&x:fs::directory_iterator(fs::path(base)/L"Studio",e))if(fs::exists(x.path()/L".ok",e)&&(best.empty()||x.last_write_time(e)>t)){best=x.path();t=x.last_write_time(e);}return best;}
void js(const wstring&s){if(web)web->ExecuteScript(s.c_str(),0);}
wstring esc(const wstring&s){wstring o;for(wchar_t c:s){if(c=='\\'||c=='\'')o+=L'\\';if(c>=32)o+=c;}return o;}
void server(bool join){std::error_code e;fs::path best;fs::file_time_type t{};
 for(auto&f:fs::directory_iterator(local()/L"Roblox\\logs",e))if(f.path().filename().wstring().find(L"Player")!=wstring::npos&&(best.empty()||f.last_write_time(e)>t)){best=f.path();t=f.last_write_time(e);}
 auto s=slurp(best.wstring()),job=after(s,"! Joining game '","'"),ip=after(s,"UDMUX Address = ",", \r\n");
 auto a=s.rfind("! Joining game '");auto place=a==std::string::npos?"":after(s.substr(a,200),"' place "," \r\n");
 if(join){if(job.empty()||place.empty()||busy)return say(L"No server to rejoin",-1);auto u="roblox://experiences/start?placeId="+place+"&gameInstanceId="+job;link.assign(u.begin(),u.end());return start();}
 if(ip.empty()||ip.find_first_not_of("0123456789.")!=std::string::npos)return say(L"No recent server found",-1);
 std::thread([ip]{wstring f=base+L"\\ip.json";if(!dl(L"https://ipinfo.io/"+wstring(ip.begin(),ip.end())+L"/json",f))return say(L"Region lookup failed",-1);auto j=slurp(f);auto r="Last server: "+after(j,"\"city\": \"","\"")+", "+after(j,"\"country\": \"","\"");say(wstring(r.begin(),r.end()),-1);}).detach();}
void import(){std::error_code e;bool hit=false;for(auto n:{L"Bloxstrap",L"Fishstrap"}){auto s=local()/n/L"Modifications";if(!fs::exists(s,e))continue;hit=true;
  cptree(s,base+L"\\Mods");cp(s/L"ClientSettings\\ClientAppSettings.json",base+L"\\flags.json");}
 auto fl=slurp(base+L"\\flags.json");js(L"setFlags('"+esc(wstring(fl.begin(),fl.end()))+L"')");say(hit?L"Imported your mods and flags":L"No Bloxstrap or Fishstrap mods found",-1);}
void profile(bool load,const wstring&raw){wstring n;for(wchar_t ch:raw)if(iswalnum(ch))n+=ch;if(n.empty())return say(L"Type a profile name first",-1);
 std::error_code e;fs::path b=base,p=b/L"Profiles"/n;
 if(load&&!fs::exists(p,e))return say(L"No profile with that name",-1);
 fs::path from=load?p:b,to=load?b:p;fs::create_directories(from/L"Mods",e);fs::remove_all(to/L"Mods",e);fs::create_directories(to,e);cptree(from/L"Mods",to/L"Mods");fs::remove(to/L"flags.json",e);cp(from/L"flags.json",to/L"flags.json");
 say(load?L"Profile loaded":L"Profile saved",-1);}
void shortcut(){IShellLinkW*l;if(CoCreateInstance(CLSID_ShellLink,0,CLSCTX_INPROC_SERVER,IID_IShellLinkW,(void**)&l))return;wchar_t exe[MAX_PATH],desk[MAX_PATH];GetModuleFileNameW(0,exe,MAX_PATH);SHGetFolderPathW(0,CSIDL_DESKTOPDIRECTORY,0,0,desk);
 l->SetPath(exe);l->SetIconLocation(exe,_wtoi(get(KEY,L"icon",L"1").c_str())-1);IPersistFile*f;if(!l->QueryInterface(IID_IPersistFile,(void**)&f)){f->Save((wstring(desk)+L"\\Godless Client.lnk").c_str(),TRUE);f->Release();}l->Release();say(L"Shortcut added to your desktop",-1);}
bool wanted(const fs::path&p,wchar_t k){auto n=p.filename().wstring();auto is=[&](const wchar_t*s){return n.rfind(s,0)==0;};if(p.extension()!=L".png")return false;
 if(k=='c')return p.parent_path().filename()==L"KeyboardMouse"&&(is(L"ArrowCursor")||is(L"ArrowFarCursor")||is(L"IBeamCursor"))||(p.filename()==L"MouseLockedCursor.png"&&p.parent_path().filename()==L"textures");
 return p.generic_wstring().find(L"Emotes/")!=wstring::npos&&(is(L"SegmentedCircle")||is(L"SelectedGradient")||is(L"SelectedLine"));}
void textures(){std::error_code e;fs::path v=fs::path(base)/L"Versions",d,pin=get(KEY,L"pin");fs::file_time_type t{};
 if(!pin.empty()&&fs::exists(v/pin/L".ok",e))d=v/pin;else for(auto&x:fs::directory_iterator(v,e))if(fs::exists(x.path()/L".ok",e)&&(d.empty()||x.last_write_time(e)>t)){d=x.path();t=x.last_write_time(e);}
 if(d.empty())return js(L"texdone()");
 for(auto sub:{L"content",L"ExtraContent"})for(auto&f:fs::recursive_directory_iterator(d/sub,e))for(wchar_t k:{L'c',L'e'})if(wanted(f.path(),k)){
  auto r=f.path().lexically_relative(d);auto orig=d/L".orig"/r;auto b=slurp((fs::exists(orig,e)?orig:f.path()).wstring());
  DWORD n=0;CryptBinaryToStringA((BYTE*)b.data(),b.size(),CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,0,&n);std::string o(n,0);CryptBinaryToStringA((BYTE*)b.data(),b.size(),CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,&o[0],&n);o.resize(n);
  js(wstring(L"tex('")+k+L"','"+esc(r.generic_wstring())+L"','"+wstring(o.begin(),o.end())+L"')");}
 js(L"texdone()");}
void savetex(const wstring&m){auto bar=m.find(L'|');if(bar==wstring::npos||bar==0)return;auto r=m.substr(0,bar);
 if(r.find(L"..")!=wstring::npos||r.find(L':')!=wstring::npos||r[0]=='/'||r[0]=='\\'||!(wanted(r,'c')||wanted(r,'e')))return;
 auto s=m.substr(bar+1);DWORD n=0;CryptStringToBinaryW(s.c_str(),0,CRYPT_STRING_BASE64,0,&n,0,0);std::string b(n,0);CryptStringToBinaryW(s.c_str(),0,CRYPT_STRING_BASE64,(BYTE*)&b[0],&n,0,0);
 std::error_code e;fs::path p=fs::path(base)/L"Mods"/r;fs::create_directories(p.parent_path(),e);std::ofstream(p.c_str(),std::ios::binary).write(b.data(),n);}
void untex(wchar_t k){std::error_code e;std::vector<fs::path>v;for(auto&f:fs::recursive_directory_iterator(fs::path(base)/L"Mods",e))if(wanted(f.path(),k))v.push_back(f.path());for(auto&p:v)fs::remove(p,e);}
BOOL CALLBACK findsp(HWND h,LPARAM l){DWORD p,n=MAX_PATH;GetWindowThreadProcessId(h,&p);wchar_t cls[64]{},t[300]{},path[MAX_PATH]{};GetClassNameW(h,cls,64);if(wcsncmp(cls,L"Chrome_WidgetWin",16)||!GetWindowTextW(h,t,300))return TRUE;
 HANDLE pr=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,0,p);if(!pr)return TRUE;QueryFullProcessImageNameW(pr,0,path,&n);CloseHandle(pr);wstring x=path;if(x.size()<11||_wcsicmp(x.c_str()+x.size()-11,L"Spotify.exe"))return TRUE;
 *(HWND*)l=h;return wcsstr(t,L" - ")?FALSE:TRUE;}
void spotify(const wstring&m){HWND h=0;EnumWindows(findsp,(LPARAM)&h);
 if(m==L"sp"){wchar_t t[300]{};if(h)GetWindowTextW(h,t,300);js(L"spot('"+esc(t)+L"',"+(h?L"1":L"0")+L")");return;}
 if(!h){ShellExecuteW(0,L"open",L"spotify:",0,0,SW_SHOW);return;}
 int cmd=m==L"sp:n"?11:m==L"sp:b"?12:14;DWORD_PTR r;SendMessageTimeoutW(h,WM_APPCOMMAND,(WPARAM)h,MAKELPARAM(0,cmd),SMTO_ABORTIFHUNG,300,&r);}
std::string b64(const std::string&b){DWORD n=0;CryptBinaryToStringA((const BYTE*)b.data(),b.size(),CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,0,&n);std::string o(n,0);if(n)CryptBinaryToStringA((const BYTE*)b.data(),b.size(),CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,&o[0],&n);o.resize(n);return o;}
// Spotify titles read "Artist - Song - Remastered (feat. X)"; the extras confuse the search.
std::wstring urlquery(const wstring&title){auto i=title.find(L" - ");wstring artist=title.substr(0,i),song=i==wstring::npos?L"":title.substr(i+3);
 for(auto cut:{L" - ",L" (",L" ["}){auto c=song.find(cut);if(c!=wstring::npos&&c>0)song.resize(c);}
 wstring q=artist+L" "+song;int n=WideCharToMultiByte(CP_UTF8,0,q.data(),q.size(),0,0,0,0);std::string u(n,0);if(n)WideCharToMultiByte(CP_UTF8,0,q.data(),q.size(),&u[0],n,0,0);
 wstring o;for(unsigned char c:u){if(isalnum(c))o+=(wchar_t)c;else{wchar_t h[4];swprintf(h,4,L"%%%02X",c);o+=h;}}return o;}
void art(const wstring&title){static std::atomic<int>seq;int id=++seq;std::thread([title,id]{CoInitializeEx(0,COINIT_APARTMENTTHREADED);
 wstring f=base+L"\\art"+std::to_wstring(id%4),u=L"https://itunes.apple.com/search?limit=1&media=music&entity=song&term="+urlquery(title);
 DeleteUrlCacheEntryW(u.c_str());
 if(dl(u,f)){auto a=jstr(slurp(f),"artworkUrl100");auto p=a.find("100x100bb");if(p!=std::string::npos)a.replace(p,9,"600x600bb");
  if(a.rfind("https://",0)==0&&dl(wstring(a.begin(),a.end()),f)){auto d=b64(slurp(f));
   PostMessageW(win,WM_APP+2,0,(LPARAM)new wstring(L"art('"+esc(title)+L"','"+wstring(d.begin(),d.end())+L"')"));}}
 DeleteFileW(f.c_str());CoUninitialize();}).detach();}
#include "media.h"
#include "overlay.h"
#include "extras.h"
#include "accounts.h"
bool setCap(int v){return writeFps(v);}
void music(int cmd){if(smtcSession){mediaCmd=cmd;return;}spotify(cmd==1?L"sp:b":cmd==3?L"sp:n":L"sp:p");}
void shape(bool m){mini=m;HDC dc=GetDC(0);int d=GetDeviceCaps(dc,LOGPIXELSX);ReleaseDC(0,dc);int w=(m?380:960)*d/96,h=(m?152:600)*d/96;RECT a;SystemParametersInfoW(SPI_GETWORKAREA,0,&a,0);
 SetWindowPos(win,m?HWND_TOPMOST:HWND_NOTOPMOST,m?a.right-w-16:(a.left+a.right-w)/2,m?a.bottom-h-16:(a.top+a.bottom-h)/2,w,h,0);SetWindowRgn(win,CreateRoundRectRgn(0,0,w+1,h+1,28*d/96,28*d/96),TRUE);}
void msg(const wstring&m){
 if(m==L"drag"){ReleaseCapture();SendMessageW(win,WM_NCLBUTTONDOWN,HTCAPTION,0);}
 else if(m==L"min")ShowWindow(win,SW_MINIMIZE);
 else if(m==L"close"){if(trayOn())ShowWindow(win,SW_HIDE);else if(!busy)DestroyWindow(win);else ShowWindow(win,SW_MINIMIZE);}
 else if(m.rfind(L"x:",0)==0)extraMsg(m.substr(2));
 else if(m.rfind(L"acc:",0)==0)accountMsg(m.substr(4));
 else if(m==L"launch")start();
 else if(m==L"studio"){if(get(L"Software\\Classes\\roblox-studio-auth\\shell\\open\\command",0).empty())studioLinks(true);js(L"$('#sl').checked="+std::to_wstring(linksOn()));start(true);}
 else if(m.rfind(L"slinks:",0)==0)studioLinks(m==L"slinks:1");
 else if(m.rfind(L"smods:",0)==0)put(KEY,L"smods",m.substr(6));
 else if(m.rfind(L"accent:#",0)==0&&m.size()==14)put(KEY,L"accent",m.substr(7));
 else if(m.rfind(L"art:",0)==0)art(m.substr(4,200));
 else if(m.rfind(L"title:",0)==0)put(KEY,L"title",m.substr(6,60));
 else if(m.rfind(L"anim:",0)==0)put(KEY,L"anim",m.substr(5));
 else if(m==L"handler:1"){auto old=get(CMD,0);if(old!=me())put(KEY,L"old",old);put(CMD,0,me());put(L"Software\\Classes\\roblox-player",L"URL Protocol",L"");}
 else if(m==L"handler:0"){auto old=get(KEY,L"old");if(!old.empty())put(CMD,0,old);else RegDeleteKeyValueW(HKEY_CURRENT_USER,CMD,0);}
 else if(m.rfind(L"pin:",0)==0){auto v=m.substr(4);if(v.empty()||(v.rfind(L"version-",0)==0&&v.find_first_not_of(L"0123456789abcdef",8)==wstring::npos))put(KEY,L"pin",v);}
 else if(m.rfind(L"url:https://",0)==0)ShellExecuteW(0,L"open",m.c_str()+4,0,0,SW_SHOW);
 else if(m.rfind(L"img:",0)==0&&m.size()>4)image(m.substr(4));
 else if(m.rfind(L"flags:",0)==0)std::ofstream((base+L"\\flags.json").c_str())<<nar(m.substr(6));
 else if(m==L"mods"){auto p=base+L"\\Mods";CreateDirectoryW(p.c_str(),0);ShellExecuteW(0,L"open",p.c_str(),0,0,SW_SHOW);}
 else if(m==L"exps")feed();
 else if(m.rfind(L"discord:",0)==0){wstring id;for(wchar_t ch:m.substr(8))if(ch>='0'&&ch<='9')id+=ch;put(KEY,L"discord",id);}
 else if(m.rfind(L"tw:",0)==0&&m.size()==5){bool on=m[4]=='1';
  if(m[3]=='d'){DWORD v=!on;RegSetKeyValueW(HKEY_CURRENT_USER,DVR,L"GameDVR_Enabled",REG_DWORD,&v,4);}
  else if(m[3]=='m'){int a[3]={on?0:6,on?0:10,on?0:1};SystemParametersInfoW(SPI_SETMOUSE,0,a,SPIF_UPDATEINIFILE|SPIF_SENDCHANGE);}
  else put(KEY,L"gpu",on?L"1":L"0");}
 else if(m==L"rejoin")server(true);
 else if(m==L"region")server(false);
 else if(m==L"import")import();
 else if(m.rfind(L"save:",0)==0)profile(false,m.substr(5));
 else if(m.rfind(L"load:",0)==0){profile(true,m.substr(5));auto fl=slurp(base+L"\\flags.json");js(L"setFlags('"+esc(wstring(fl.begin(),fl.end()))+L"')");}
 else if(m==L"shortcut")shortcut();
 else if(m.rfind(L"icon:",0)==0)put(KEY,L"icon",m.substr(5));
 else if(m.rfind(L"live:",0)==0){put(KEY,L"live",m.substr(5));rad=_wtoi(m.c_str()+5);}
 else if(m.rfind(L"watch:",0)==0)put(KEY,L"watch",m.substr(6));
 else if(m==L"flash")FlashWindow(win,TRUE);
 else if(m.rfind(L"by:",0)==0)put(KEY,L"by",m.substr(3));
 else if(m.rfind(L"rp:",0)==0&&m.size()==5)put(KEY,(L"rp"+m.substr(3,1)).c_str(),m.substr(4));
 else if(m==L"textures")textures();
 else if(m.rfind(L"tex:",0)==0)savetex(m.substr(4));
 else if(m.rfind(L"untex:",0)==0&&m.size()==7)untex(m[6]);
 else if(m.rfind(L"tune:",0)==0&&m.size()>7)put(KEY,(wstring(L"tune")+m[5]).c_str(),m.substr(7));
 else if(m==L"sp"){if(!smtcLive)spotify(m);}
 else if(m.rfind(L"sp:",0)==0){if(smtcSession)mediaCmd=m==L"sp:b"?1:m==L"sp:n"?3:2;else spotify(m);}
 else if(m.rfind(L"mini:",0)==0)shape(m==L"mini:1");
 else if(m==L"kill")run(L"taskkill.exe /IM RobloxPlayerBeta.exe /F",true);
 else if(m==L"ready"){js(L"tune('c','"+esc(get(KEY,L"tunec"))+L"');tune('e','"+esc(get(KEY,L"tunee"))+L"');send('textures')");js(L"disc('"+esc(get(KEY,L"by"))+L"','"+get(KEY,L"rp0",L"1")+get(KEY,L"rp1",L"1")+get(KEY,L"rp2",L"0")+get(KEY,L"rp3",L"0")+L"',"+(*APPID?L"1":L"0")+L")");rad=_wtoi(get(KEY,L"live",L"0").c_str());js(L"extra("+std::to_wstring((int)rad)+L","+std::to_wstring(_wtoi(get(KEY,L"icon",L"1").c_str()))+L",'"+esc(get(KEY,L"watch"))+L"',"+std::to_wstring(_wtoi(get(KEY,L"played",L"0").c_str()))+L")");int a[3]={0,0,1};SystemParametersInfoW(SPI_GETMOUSE,0,a,0);auto fl=slurp(base+L"\\flags.json");
  js(L"more('"+esc(get(KEY,L"pin"))+L"','"+esc(get(KEY,L"discord"))+L"',"+std::to_wstring(!dget(DVR,L"GameDVR_Enabled",1))+L","+std::to_wstring(!a[2])+L","+std::to_wstring(get(KEY,L"gpu")==L"1")+L",'"+esc(wstring(fl.begin(),fl.end()))+L"')");js(L"init('"+esc(get(KEY,L"title",L"Godless Client"))+L"',"+(get(KEY,L"anim",L"1")==L"1"?L"1":L"0")+L","+(get(CMD,0)==me()?L"1":L"0")+L")");js(L"studio("+std::to_wstring(get(KEY,L"smods",L"1")==L"1")+L","+std::to_wstring(linksOn())+L");accent('"+esc(get(KEY,L"accent",L"#ffffff"))+L"')");extraMsg(L"ready");if(!studioArg.empty()){start(true);}else if(!link.empty())start();}}
void* res(const wchar_t*n,DWORD&s){HRSRC r=FindResourceW(0,n,(LPCWSTR)RT_RCDATA);s=SizeofResource(0,r);return LockResource(LoadResource(0,r));}
void initWeb(){
 DWORD s;void*p=res(L"LOADER",s);wstring dll=base+L"\\WebView2Loader.dll";std::ofstream(dll.c_str(),std::ios::binary).write((char*)p,s);
 typedef HRESULT(STDAPICALLTYPE*C)(PCWSTR,PCWSTR,void*,ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler*);
 C make=(C)(void*)GetProcAddress(LoadLibraryW(dll.c_str()),"CreateCoreWebView2EnvironmentWithOptions");
 auto done=new H<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler,HRESULT,ICoreWebView2Environment*>([](HRESULT hr,ICoreWebView2Environment*env){
  if(!env)return hr;
  return env->CreateCoreWebView2Controller(win,new H<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler,HRESULT,ICoreWebView2Controller*>([](HRESULT hr,ICoreWebView2Controller*c){
   if(!c)return hr;ctl=c;c->AddRef();c->get_CoreWebView2(&web);RECT r;GetClientRect(win,&r);c->put_Bounds(r);
   EventRegistrationToken t;web->add_WebMessageReceived(new H<ICoreWebView2WebMessageReceivedEventHandler,ICoreWebView2*,ICoreWebView2WebMessageReceivedEventArgs*>([](ICoreWebView2*,ICoreWebView2WebMessageReceivedEventArgs*a){LPWSTR x;if(a->TryGetWebMessageAsString(&x)==S_OK){msg(x);CoTaskMemFree(x);}return S_OK;}),&t);
   DWORD n;char*h=(char*)res(L"UI",n);int len=MultiByteToWideChar(CP_UTF8,0,h,n,0,0);wstring page(len,0);MultiByteToWideChar(CP_UTF8,0,h,n,&page[0],len);PAGE=page;web->NavigateToString(PAGE.c_str());return S_OK;}));});
 if(!make||make(0,(base+L"\\wv").c_str(),0,done)!=S_OK){MessageBoxW(win,L"Install the Microsoft Edge WebView2 Runtime, then reopen.",L"Godless Client",0);DestroyWindow(win);}}
LRESULT CALLBACK proc(HWND h,UINT m,WPARAM w,LPARAM l){
 if(m==WM_APP){wstring*s=(wstring*)l;js(L"prog('"+esc(*s)+L"',"+std::to_wstring((int)w)+L")");if((int)w==100&&!mini)ShowWindow(h,SW_MINIMIZE);delete s;return 0;}
 if(m==WM_APP+2){wstring*s=(wstring*)l;js(*s);delete s;return 0;}
 if(m==WM_APP+1){wstring*s=(wstring*)l;if(web)web->PostWebMessageAsString(s->c_str());delete s;return 0;}
 if(m==WM_APP+7){importSetup();return 0;}
 if(m==WM_APP+8){openSignIn();return 0;}
 // Another copy of Godless hands its link to this one (only used with the tray icon on).
 if(m==WM_COPYDATA){auto c=(COPYDATASTRUCT*)l;if(busy||!c->lpData||c->cbData<2||c->cbData>65536)return FALSE;wstring v((const wchar_t*)c->lpData,c->cbData/2);v=v.c_str();
  if(c->dwData==1){link=v;if(!link.empty())start();}else{studioArg=v;if(!studioArg.empty())start(true);}showWindow();return TRUE;}
 if(m==WM_APP+6){if(web)web->NavigateToString(PAGE.c_str());return 0;}
 if(m==WM_APP+5){if(LOWORD(l)==WM_LBUTTONDBLCLK||LOWORD(l)==WM_LBUTTONUP)showWindow();else if(LOWORD(l)==WM_RBUTTONUP)trayMenu();return 0;}
 if(m==WM_HOTKEY){music((int)w);return 0;}
 if(m==WM_SIZE&&w==SIZE_MINIMIZED&&trayOn())ShowWindow(h,SW_HIDE);
 if(m==WM_SIZE&&ctl){RECT r;GetClientRect(h,&r);ctl->put_Bounds(r);ctl->put_IsVisible(w!=SIZE_MINIMIZED);}
 if(m==WM_DESTROY){fg::stop();setTray(false);PostQuitMessage(0);return 0;}
 return DefWindowProcW(h,m,w,l);}
LRESULT CALLBACK over(HWND h,UINT m,WPARAM w,LPARAM l){
 if(m!=WM_TIMER)return DefWindowProcW(h,m,w,l);
 DWORD p=0;GetWindowThreadProcessId(GetForegroundWindow(),&p);static float fade=0;int r=rad>48?48:(int)rad;bool on=game&&p==game&&r>0;fade+=((on?1:0)-fade)*.12f;
 if(!r||!game||fade<.02f){ShowWindow(h,SW_HIDE);return 0;}
 BITMAPINFO bi{};bi.bmiHeader={sizeof(BITMAPINFOHEADER),96,-96,1,32};DWORD*px;HDC dc=CreateCompatibleDC(0);HBITMAP bm=CreateDIBSection(dc,&bi,0,(void**)&px,0,0);HGDIOBJ old=SelectObject(dc,bm);
 float k=fade*(.7f+.3f*sinf(GetTickCount()/350.f))*140;
 for(int y=0;y<96;y++)for(int x=0;x<96;x++){float d=1-hypotf(x-48.f,y-48.f)/r;DWORD a=d>0?(DWORD)(d*d*k):0;px[y*96+x]=a*0x01010101u;}
 POINT at,z{0,0};GetCursorPos(&at);at.x-=48;at.y-=48;SIZE s{96,96};BLENDFUNCTION b{AC_SRC_OVER,0,255,AC_SRC_ALPHA};
 UpdateLayeredWindow(h,0,&at,&s,dc,&z,0,&b,ULW_ALPHA);ShowWindow(h,SW_SHOWNOACTIVATE);SelectObject(dc,old);DeleteObject(bm);DeleteDC(dc);return 0;}
int WINAPI wWinMain(HINSTANCE i,HINSTANCE,PWSTR,int){
 int argc;LPWSTR*argv=CommandLineToArgvW(GetCommandLineW(),&argc);
 if(argc>2&&!wcscmp(argv[1],L"-studio")){for(wchar_t*c=argv[2];*c;c++)if(*c!='"')studioArg+=*c;}
 else if(argc>1)for(wchar_t*c=argv[1];*c;c++)if(*c!='"'&&*c!=' ')link+=*c;
 CoInitializeEx(0,COINIT_APARTMENTTHREADED);SetProcessDPIAware();
 wchar_t la[MAX_PATH];SHGetFolderPathW(0,CSIDL_LOCAL_APPDATA,0,0,la);base=wstring(la)+L"\\GodlessClient";CreateDirectoryW(base.c_str(),0);
 // A sign-in reply goes straight to the Studio that is waiting for it, without opening the launcher.
 if(studioArg.rfind(L"roblox-studio-auth:",0)==0){auto d=installedStudio();if(!d.empty()&&run(L"\""+d.wstring()+L"\\RobloxStudioBeta.exe\" \""+studioArg+L"\"",false))return 0;}
 if(trayOn())if(HWND other=FindWindowW(L"Godless",L"Godless Client")){const wstring&v=studioArg.empty()?link:studioArg;
   COPYDATASTRUCT cd{studioArg.empty()?1u:2u,(DWORD)((v.size()+1)*2),(void*)v.c_str()};DWORD_PTR took=0;
   if(SendMessageTimeoutW(other,WM_COPYDATA,0,(LPARAM)&cd,SMTO_ABORTIFHUNG,3000,&took)&&took){AllowSetForegroundWindow(ASFW_ANY);return 0;}}
 WNDCLASSW c{};c.lpfnWndProc=proc;c.hInstance=i;c.lpszClassName=L"Godless";c.hIcon=LoadIconW(i,MAKEINTRESOURCEW(1));c.hbrBackground=(HBRUSH)GetStockObject(BLACK_BRUSH);RegisterClassW(&c);
 HDC dc=GetDC(0);int d=GetDeviceCaps(dc,LOGPIXELSX);ReleaseDC(0,dc);int W_=960*d/96,H_=600*d/96;
 win=CreateWindowExW(WS_EX_APPWINDOW,L"Godless",L"Godless Client",WS_POPUP|WS_MINIMIZEBOX,(GetSystemMetrics(SM_CXSCREEN)-W_)/2,(GetSystemMetrics(SM_CYSCREEN)-H_)/2,W_,H_,0,0,i,0);
 SetWindowRgn(win,CreateRoundRectRgn(0,0,W_+1,H_+1,28*d/96,28*d/96),TRUE);ShowWindow(win,SW_SHOW);initWeb();
 setTray(trayOn());setHotkeys(get(KEY,L"hotkeys")==L"1");
 std::thread([]{smtc::run(toPage);}).detach();
 WNDCLASSW o{};o.lpfnWndProc=over;o.hInstance=i;o.lpszClassName=L"GodlessGlow";RegisterClassW(&o);SetTimer(CreateWindowExW(WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_TOPMOST|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,o.lpszClassName,L"",WS_POPUP,0,0,96,96,0,0,i,0),1,16,0);
 MSG x;while(GetMessageW(&x,0,0,0)){TranslateMessage(&x);DispatchMessageW(&x);}return 0;}

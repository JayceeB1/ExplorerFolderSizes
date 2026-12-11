#include "engine.h"
#include <shellapi.h>

namespace {
const wchar_t* tr(const wchar_t* english, const wchar_t* french){
    return PRIMARYLANGID(GetUserDefaultUILanguage())==LANG_FRENCH ? french : english;
}
const wchar_t* const title=tr(L"Explorer Folder Sizes", L"Taille des dossiers");
constexpr wchar_t startupKey[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t appId[]=L"ExplorerFolderSizes";
constexpr UINT trayEvent=WM_APP+1;
UINT taskbarCreated;
bool adaptive=true;
bool paused=false, refresh=false, updating=false;
HWND host=nullptr;
NOTIFYICONDATAW icon{};

bool startup(){
    DWORD bytes=0;
    return RegGetValueW(HKEY_CURRENT_USER,startupKey,appId,RRF_RT_REG_SZ,nullptr,nullptr,&bytes)==ERROR_SUCCESS;
}
void toggleStartup(){
    wchar_t file[32768];
    const auto n=GetModuleFileNameW(nullptr,file,ARRAYSIZE(file));
    if(!n || n>=ARRAYSIZE(file)) return;
    wstring cmd=L"\""+wstring(file)+L"\"";
    auto r=startup() ? RegDeleteKeyValueW(HKEY_CURRENT_USER,startupKey,appId) :
        RegSetKeyValueW(HKEY_CURRENT_USER,startupKey,appId,REG_SZ,cmd.c_str(),DWORD((cmd.size()+1)*sizeof(wchar_t)));
    if(r!=ERROR_SUCCESS) MessageBoxW(host,tr(L"Could not change the startup setting.", L"Impossible de modifier le démarrage automatique."),title,MB_ICONWARNING);
}
void menu(){
    HMENU m=CreatePopupMenu();
    AppendMenuW(m,MF_STRING|MF_DISABLED,0,tr(L"Explorer Folder Sizes  ·  1.2", L"Taille des dossiers  ·  1.2"));
    AppendMenuW(m,MF_SEPARATOR,0,nullptr);
    AppendMenuW(m,MF_STRING,1,paused ? tr(L"Resume", L"Reprendre") : tr(L"Pause", L"Mettre en pause"));
    AppendMenuW(m,MF_STRING|(paused?MF_GRAYED:0),2,tr(L"Recalculate sizes", L"Recalculer les tailles"));
    AppendMenuW(m,MF_STRING|(adaptive?MF_CHECKED:0),5,tr(L"Adaptive units", L"Unités adaptatives"));
    AppendMenuW(m,MF_STRING|(startup()?MF_CHECKED:0),3,tr(L"Start at sign-in", L"Lancer à l’ouverture de session"));
    AppendMenuW(m,MF_SEPARATOR,0,nullptr);
    AppendMenuW(m,MF_STRING,4,tr(L"Exit", L"Quitter"));
    POINT pt{}; GetCursorPos(&pt);
    SetForegroundWindow(host);
    auto command=TrackPopupMenu(m,TPM_RETURNCMD|TPM_RIGHTBUTTON|TPM_NONOTIFY,pt.x,pt.y,0,host,nullptr);
    DestroyMenu(m);
    PostMessageW(host,WM_NULL,0,0);
    if(command==1){
        paused=!paused;
        wcscpy_s(icon.szTip,paused ? tr(L"Explorer Folder Sizes · Paused", L"Taille des dossiers · En pause") : title);
        Shell_NotifyIconW(NIM_MODIFY,&icon);
        refresh=true;
    }
    if(command==5){adaptive=!adaptive;refresh=true;}
    if(command==2) refresh=true;
    if(command==3) toggleStartup();
    if(command==4) PostMessageW(host,WM_CLOSE,0,0);
}
LRESULT CALLBACK proc(HWND w,UINT msg,WPARAM wp,LPARAM lp){
    if(msg==taskbarCreated && taskbarCreated){Shell_NotifyIconW(NIM_ADD,&icon); refresh=true; return 0;}
    switch(msg){
    case trayEvent:
        if(lp==WM_RBUTTONUP || lp==WM_LBUTTONUP) menu();
        return 0;
    case WM_TIMER: return 0;
    case WM_CLOSE: PostQuitMessage(0); return 0;
    default: return DefWindowProcW(w,msg,wp,lp);
    }
}

HWND list{};
bool moved=false;
void CALLBACK onViewEvent(HWINEVENTHOOK,DWORD event,HWND hwnd,LONG,LONG,DWORD,DWORD){
    if(!updating && (hwnd==list || hwnd==GetParent(list)) &&
       (event==EVENT_OBJECT_REORDER || event==EVENT_OBJECT_LOCATIONCHANGE ||
        event==EVENT_OBJECT_SHOW || event==EVENT_OBJECT_HIDE ||
        event==EVENT_OBJECT_CONTENTSCROLLED)) moved=true;
}

class App {
    UnitColumn units;
    Engine engine;
    explorer::Reader reader;
    HWND current{};
    DWORD pid{};
    HWINEVENTHOOK hook{};
    ULONGLONG nextRead=0, lastRead=0, inactive=0;
    void follow(HWND h){
        DWORD id{};
        if(h) GetWindowThreadProcessId(h,&id);
        if(id==pid) return;
        if(hook) UnhookWinEvent(hook);
        pid=id;
        hook=id ? SetWinEventHook(EVENT_OBJECT_SHOW,EVENT_OBJECT_CONTENTSCROLLED,nullptr,onViewEvent,
            id,0,WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS) : nullptr;
    }
public:
    bool init(){return reader.init();}
    ~App(){follow(nullptr);}
    void tick(HWND w){
        const auto now=GetTickCount64();
        if(refresh){units.restore();engine.reset(); current=nullptr; refresh=false;}
        if(paused || !w || !windowClass(w,L"CabinetWClass") || IsIconic(w)){
            if(current){engine.suspend(); current=nullptr; list=nullptr; follow(nullptr);}
            if(!inactive) inactive=now;
            if(now-inactive<15000) engine.tick();
            else if(inactive!=1){engine.reset(); inactive=1;}
            return;
        }
        inactive=0;
        HWND active=explorer::findList(w);
        if(active!=list && current) units.restore();
        if(units.syncOrder()) nextRead=0;
        if(current!=w || active!=list){
            engine.suspend();
            current=w; list=active;
            follow(w); nextRead=0;
        }
        if(now>=nextRead || (now-lastRead>=320 && (moved || engine.orderChanged()))){
            moved=false; lastRead=now; nextRead=now+2400;
            auto next=reader.read(w,adaptive ? &units : nullptr);
            if(!next.adaptive) units.restore();
            if(active!=explorer::findList(w) || (!next.rows.empty() && !next.current())){
                engine.suspend(); nextRead=0;
                return;
            }
            engine.update(std::move(next));
        }
        engine.tick();
    }
};
}

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int){
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HANDLE singleton=CreateMutexW(nullptr,FALSE,L"Local\\ExplorerFolderSizes.Instance");
    if(!singleton || GetLastError()==ERROR_ALREADY_EXISTS){
        HWND other=FindWindowW(appId,nullptr);
        if(other) PostMessageW(other,trayEvent,0,WM_LBUTTONUP);
        return 0;
    }
    if(FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED))) return 1;
    {
        App app;
        if(!app.init()) return 2;
        WNDCLASSW cls{};
        cls.lpfnWndProc=proc; cls.hInstance=instance; cls.lpszClassName=appId;
        if(!RegisterClassW(&cls)) return 3;
        host=CreateWindowExW(WS_EX_TOOLWINDOW,appId,title,WS_POPUP,0,0,0,0,nullptr,nullptr,instance,nullptr);
        if(!host) return 4;
        taskbarCreated=RegisterWindowMessageW(L"TaskbarCreated");
        SHSTOCKICONINFO si{sizeof(si)};
        SHGetStockIconInfo(SIID_FOLDER,SHGSI_ICON|SHGSI_SMALLICON,&si);
        icon.cbSize=sizeof(icon); icon.hWnd=host; icon.uID=1; icon.uCallbackMessage=trayEvent;
        icon.uFlags=NIF_ICON|NIF_TIP|NIF_MESSAGE;
        icon.hIcon=si.hIcon ? si.hIcon : LoadIconW(nullptr,IDI_APPLICATION);
        wcscpy_s(icon.szTip,title);
        Shell_NotifyIconW(NIM_ADD,&icon);
        SetTimer(host,1,180,nullptr);
        // Also populate an already open Explorer when launched from the tray,
        // a shortcut or the command line. Stop this initial pass after 10 s.
        HWND initial=FindWindowW(L"CabinetWClass",nullptr);
        while(initial && (!IsWindowVisible(initial) || IsIconic(initial)))
            initial=FindWindowExW(nullptr,initial,L"CabinetWClass",nullptr);
        const auto initialUntil=GetTickCount64()+10000;
        MSG msg{};
        while(GetMessageW(&msg,nullptr,0,0)>0){
            if(msg.message==WM_TIMER && msg.hwnd==host){
                updating=true;
                HWND target=GetForegroundWindow();
                if(windowClass(target,L"CabinetWClass") || GetTickCount64()>=initialUntil)
                    initial=nullptr;
                app.tick(initial ? initial : target);
                updating=false;
            }else{
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
        Shell_NotifyIconW(NIM_DELETE,&icon);
        if(si.hIcon) DestroyIcon(si.hIcon);
        DestroyWindow(host);
    }
    CoUninitialize();
    CloseHandle(singleton);
    return 0;
}

#pragma once
#include <windows.h>
#include <shlobj.h>
#include <exdisp.h>
#include <uiautomation.h>
#include <wrl/client.h>
#include <string>
#include <vector>
#include <algorithm>
#include <memory>
#include <utility>
#include <initguid.h>
#include <propkey.h>
#include "size.h"
#include "column.h"
using Microsoft::WRL::ComPtr;
using std::wstring;

struct Row {
    wstring path;
    std::shared_ptr<__unaligned ITEMIDLIST> pidl;
};
struct View {
    HWND owner{}, list{};
    wstring root;
    std::vector<Row> rows;
    ComPtr<IFolderView2> folder;
    bool hasSize=false, adaptive=false;
    bool current() const;
    // The property belongs to the Explorer view only. Never write to the file.
    bool publish(const Row& row,const Size* size,bool* changed=nullptr) const {
        if(!folder || !IsWindowVisible(list)) return false;
        PROPVARIANT value{},old{};
        if(size && !size->excluded && !size->partial){
            value.vt=VT_UI8;
            value.uhVal.QuadPart=size->bytes;
        }
#pragma warning(push)
#pragma warning(disable:4996)
        const auto key=reinterpret_cast<PCUITEMID_CHILD>(row.pidl.get());
        if(adaptive) publishLabel(folder.Get(),key,value.vt ? formatSize(value.uhVal.QuadPart) : wstring{});
        HRESULT hr=folder->GetViewProperty(key,PKEY_Size,&old);
        bool same=SUCCEEDED(hr) && value.vt==old.vt &&
                  (!value.vt || value.uhVal.QuadPart==old.uhVal.QuadPart);
        PropVariantClear(&old);
        if(same || (!value.vt && FAILED(hr))) return true;
        if(FAILED(folder->SetViewProperty(key,PKEY_Size,value))) return false;
        if(changed) *changed=true;
        return true;
#pragma warning(pop)
    }
};
inline bool windowClass(HWND w, const wchar_t* name) {
    wchar_t cls[64]{};
    return GetClassNameW(w,cls,64) && wcscmp(cls,name)==0;
}

namespace explorer {
struct Text {
    BSTR s=nullptr;
    ~Text(){ SysFreeString(s); }
    Text()=default;
    Text(const Text&)=delete;
};
inline wstring itemName(IShellItem* item, SIGDN mode) {
    PWSTR p=nullptr;
    if (!item || FAILED(item->GetDisplayName(mode,&p)) || !p) return {};
    wstring name(p);
    CoTaskMemFree(p);
    return name;
}
inline bool localPath(const wstring& s) {
    if (s.size()<3 || s[1]!=L':' || s[2]!=L'\\') return false;
    wchar_t drive[]={s[0], L':', L'\\', 0};
    return GetDriveTypeW(drive)==DRIVE_FIXED;
}
inline HWND findList(HWND view) {
    HWND list{};
    EnumChildWindows(view, [](HWND w, LPARAM lp)->BOOL {
        if (windowClass(w,L"DirectUIHWND") && windowClass(GetParent(w),L"SHELLDLL_DefView") && IsWindowVisible(w)){
            *reinterpret_cast<HWND*>(lp)=w;
            return FALSE;
        }
        return TRUE;
    },reinterpret_cast<LPARAM>(&list));
    return list;
}
// ShellWindows can expose several tabs with the same top-level HWND.
inline ComPtr<IFolderView2> folderView(HWND owner, HWND list) {
    ComPtr<IShellWindows> wins;
    if (FAILED(CoCreateInstance(CLSID_ShellWindows,nullptr,CLSCTX_ALL,IID_PPV_ARGS(&wins)))) return {};
    long count=0;
    wins->get_Count(&count);
    for(long i=0;i<count;i++){
        VARIANT idx{}; idx.vt=VT_I4; idx.lVal=i;
        ComPtr<IDispatch> disp;
        ComPtr<IWebBrowser2> browser;
        ComPtr<IServiceProvider> provider;
        ComPtr<IShellBrowser> shell;
        ComPtr<IShellView> view;
        ComPtr<IFolderView2> folder;
        SHANDLE_PTR handle=0;
        HWND def{};
        if(SUCCEEDED(wins->Item(idx,&disp)) && disp && SUCCEEDED(disp.As(&browser)) &&
           SUCCEEDED(browser->get_HWND(&handle)) && reinterpret_cast<HWND>(handle)==owner &&
           SUCCEEDED(disp.As(&provider)) &&
           SUCCEEDED(provider->QueryService(SID_STopLevelBrowser,IID_PPV_ARGS(&shell))) &&
           SUCCEEDED(shell->QueryActiveShellView(&view)) && view && SUCCEEDED(view->GetWindow(&def)) &&
           (def==GetParent(list) || IsChild(def,list)) && SUCCEEDED(view.As(&folder))) return folder;
    }
    return {};
}

class Reader {
    ComPtr<IUIAutomation> ui;
    ComPtr<IUIAutomationCondition> any, sizeId;
    ComPtr<IUIAutomationCacheRequest> request;
public:
    bool init(){
        if(FAILED(CoCreateInstance(CLSID_CUIAutomation8,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&ui)))) return false;
        VARIANT id{}; id.vt=VT_BSTR; id.bstrVal=SysAllocString(L"System.Size");
        HRESULT hr=ui->CreatePropertyCondition(UIA_AutomationIdPropertyId,id,&sizeId);
        VariantClear(&id);
        if(FAILED(hr) || FAILED(ui->CreateTrueCondition(&any)) || FAILED(ui->CreateCacheRequest(&request))) return false;
        for(auto prop:{UIA_NamePropertyId,UIA_ControlTypePropertyId,UIA_BoundingRectanglePropertyId,UIA_AutomationIdPropertyId})
            if(FAILED(request->AddProperty(prop))) return false;
        return true;
    }
    View read(HWND owner,UnitColumn* units=nullptr){
        View v;
        v.owner=owner; v.list=findList(owner);
        if(!v.list) return {};
        v.folder=folderView(owner,v.list);
        auto& folder=v.folder;
        UINT mode{};
        ComPtr<IPersistFolder2> pf;
        PIDLIST_ABSOLUTE pidl{};
        if(!folder || FAILED(folder->GetCurrentViewMode(&mode)) || mode!=FVM_DETAILS ||
           FAILED(folder->GetFolder(IID_PPV_ARGS(&pf))) || FAILED(pf->GetCurFolder(&pidl)) || !pidl) return {};
        ComPtr<IShellItem> dir;
        SHCreateItemFromIDList(pidl,IID_PPV_ARGS(&dir));
        CoTaskMemFree(pidl);
        v.root=itemName(dir.Get(),SIGDN_FILESYSPATH);
        if(!localPath(v.root)) return {};
        if(v.root.back()!=L'\\') v.root+=L'\\';
        if(units) v.adaptive=units->attach(folder.Get(),v.list,v.root);
        ComPtr<IUIAutomationElement> list;
        ComPtr<IUIAutomationElementArray> items;
        if(FAILED(ui->ElementFromHandle(v.list,&list)) || !list ||
           FAILED(list->FindAllBuildCache(TreeScope_Children,any.Get(),request.Get(),&items)) || !items) return {};
        int n{};
        RECT rect{};
        if(!GetWindowRect(v.list,&rect) || FAILED(items->get_Length(&n))) return {};
        LONG top=rect.top;
        bool column=false;
        for(int i=0;i<n;i++){
            ComPtr<IUIAutomationElement> el;
            CONTROLTYPEID type{};
            RECT r{};
            if(FAILED(items->GetElement(i,&el)) || !el || FAILED(el->get_CachedControlType(&type)) ||
               FAILED(el->get_CachedBoundingRectangle(&r))) continue;
            if(type==UIA_HeaderControlTypeId){
                ComPtr<IUIAutomationElement> col;
                RECT h=r;
                if(!v.adaptive && (FAILED(el->FindFirst(TreeScope_Children,sizeId.Get(),&col)) || !col ||
                   FAILED(col->get_CurrentBoundingRectangle(&h)))) return {};
                if(h.bottom>=rect.bottom) return {};
                top=h.bottom;
                column=true;
                v.hasSize=true;
            }
            if(type!=UIA_ListItemControlTypeId || !column ||
               r.bottom<=top || r.top>=rect.bottom || r.bottom<=r.top) continue;
            Text id,name;
            if(FAILED(el->get_CachedAutomationId(&id.s)) || !id.s || !*id.s ||
               FAILED(el->get_CachedName(&name.s)) || !name.s) continue;
            wchar_t* end{};
            long index=wcstol(id.s,&end,10);
            if(*end || index<0) continue;
            // Resolve the actual item, even with localized names or hidden file extensions.
            ComPtr<IShellItem2> item;
            SFGAOF flags{};
            if(FAILED(folder->GetItem(index,IID_PPV_ARGS(&item))) || !item ||
               FAILED(item->GetAttributes(SFGAO_FOLDER|SFGAO_FILESYSTEM|SFGAO_STREAM,&flags)) ||
               !(flags&SFGAO_FILESYSTEM) || itemName(item.Get(),SIGDN_NORMALDISPLAY)!=name.s) continue;
            bool directory=(flags&(SFGAO_FOLDER|SFGAO_STREAM))==SFGAO_FOLDER;
            if(!directory && !v.adaptive) continue;
            auto path=itemName(item.Get(),SIGDN_FILESYSPATH);
            if(path.size()<=v.root.size() || _wcsnicmp(path.c_str(),v.root.c_str(),v.root.size()) ||
               path.find(L'\\',v.root.size())!=wstring::npos) continue;
            PIDLIST_ABSOLUTE absolute{};
            if(FAILED(SHGetIDListFromObject(item.Get(),&absolute)) || !absolute) continue;
            auto leaf=ILClone(ILFindLastID(absolute));
            CoTaskMemFree(absolute);
            if(!leaf) continue;
            Row row{std::move(path),{leaf,CoTaskMemFree}};
            if(directory) v.rows.push_back(std::move(row));
            else {
                ULONGLONG bytes{};
                if(SUCCEEDED(item->GetUInt64(PKEY_Size,&bytes)))
                    publishLabel(folder.Get(),leaf,formatSize(bytes));
            }
        }
        return v;
    }
};
}

inline bool View::current() const {
    // Navigation can recycle a list HWND. Match the folder and tab too.
    if(!folder || !list || !IsWindowVisible(list) || explorer::findList(owner)!=list) return false;
    ComPtr<IPersistFolder2> pf;
    PIDLIST_ABSOLUTE pidl{};
    if(FAILED(folder->GetFolder(IID_PPV_ARGS(&pf))) || FAILED(pf->GetCurFolder(&pidl)) || !pidl) return false;
    ComPtr<IShellItem> dir;
    SHCreateItemFromIDList(pidl,IID_PPV_ARGS(&dir));
    CoTaskMemFree(pidl);
    auto path=explorer::itemName(dir.Get(),SIGDN_FILESYSPATH);
    if(!path.empty() && path.back()!=L'\\') path+=L'\\';
    return path==root;
}

#pragma once
#include "units.h"
#include <shlobj.h>
#include <wrl/client.h>
#include <propkey.h>
#include <vector>

// An unregistered key, local to the current view. Keep System.Size numeric.
inline constexpr PROPERTYKEY displayKey={
    {0xa12be992,0x3eaf,0x4ea2,{0xa1,0x4b,0x7d,0x10,0x2d,0x43,0x0b,0x21}},2
};

inline bool publishLabel(IFolderView2* folder,PCUITEMID_CHILD id,const std::wstring& label){
#pragma warning(push)
#pragma warning(disable:4996)
    PROPVARIANT old{},next{};
    HRESULT hr=folder->GetViewProperty(id,displayKey,&old);
    bool same=label.empty() ? (FAILED(hr) || old.vt==VT_EMPTY) :
              SUCCEEDED(hr) && old.vt==VT_LPWSTR && old.pwszVal && label==old.pwszVal;
    PropVariantClear(&old);
    if(same) return true;
    if(!label.empty()){
        next.vt=VT_LPWSTR;
        next.pwszVal=const_cast<wchar_t*>(label.c_str());
    }
    return SUCCEEDED(folder->SetViewProperty(id,displayKey,next));
#pragma warning(pop)
}

class UnitColumn {
    Microsoft::WRL::ComPtr<IFolderView2> folder;
    Microsoft::WRL::ComPtr<IColumnManager> columns;
    HWND list{};
    std::wstring root,caption;
    int direction=0;
    bool clearFlag=false;

    bool visible(std::vector<PROPERTYKEY>& keys) const {
        UINT n=0;
        if(!columns || FAILED(columns->GetColumnCount(CM_ENUM_VISIBLE,&n)) || !n || n>512) return false;
        keys.resize(n);
        return SUCCEEDED(columns->GetColumns(CM_ENUM_VISIBLE,keys.data(),n));
    }
    bool rename(int order,UINT width=0){
        CM_COLUMNINFO info{sizeof(info)};
        info.dwMask=CM_MASK_NAME;
        if(width){info.dwMask|=CM_MASK_WIDTH;info.uWidth=width;}
        auto name=caption;
        if(order) name+=order>0 ? L" ↑" : L" ↓";
        wcsncpy_s(info.wszName,name.c_str(),_TRUNCATE);
        if(FAILED(columns->SetColumnInfo(displayKey,&info))) return false;
        direction=order;
        return true;
    }
public:
    UnitColumn()=default;
    UnitColumn(const UnitColumn&)=delete;
    ~UnitColumn(){restore();}
    bool active() const { return folder!=nullptr; }
    void restore(){
        if(!folder) return;
        // Never allow a temporary header to be written to Explorer's saved layout.
        std::vector<PROPERTYKEY> keys;
        bool restored=visible(keys);
        if(restored){
            auto pos=std::find(keys.begin(),keys.end(),displayKey);
            if(pos!=keys.end()){
                if(std::find(keys.begin(),keys.end(),PKEY_Size)==keys.end()) *pos=PKEY_Size;
                else keys.erase(pos);
                restored=SUCCEEDED(columns->SetColumns(keys.data(),static_cast<UINT>(keys.size())));
            }
        }
        if(restored && clearFlag) folder->SetCurrentFolderFlags(FWF_NOBROWSERVIEWSTATE,0);
        folder.Reset(); columns.Reset();
        list=nullptr; direction=0; clearFlag=false;
    }

    bool attach(IFolderView2* target,HWND hwnd,const std::wstring& path){
        if(folder && (hwnd!=list || root!=path)) restore();
        std::vector<PROPERTYKEY> keys;
        if(folder){
            if(visible(keys) && std::find(keys.begin(),keys.end(),displayKey)!=keys.end()) return true;
            restore();
        }
        if(FAILED(target->QueryInterface(IID_PPV_ARGS(&columns))) || !visible(keys)) return false;
        auto pos=std::find(keys.begin(),keys.end(),PKEY_Size);
        if(pos==keys.end() || std::find(keys.begin(),keys.end(),displayKey)!=keys.end()) return false;
        CM_COLUMNINFO info{sizeof(info)};
        info.dwMask=CM_MASK_NAME|CM_MASK_WIDTH;
        DWORD flags=0;
        if(FAILED(columns->GetColumnInfo(PKEY_Size,&info)) ||
           FAILED(target->GetCurrentFolderFlags(&flags))) return false;
        clearFlag=!(flags&FWF_NOBROWSERVIEWSTATE);
        if(clearFlag && FAILED(target->SetCurrentFolderFlags(FWF_NOBROWSERVIEWSTATE,FWF_NOBROWSERVIEWSTATE))) return false;
        folder=target; list=hwnd; root=path; caption=info.wszName;
        *pos=displayKey;
        if(FAILED(target->GetCurrentFolderFlags(&flags)) || !(flags&FWF_NOBROWSERVIEWSTATE) ||
           FAILED(columns->SetColumns(keys.data(),static_cast<UINT>(keys.size()))) ||
           !rename(0,info.uWidth)){
            restore(); return false;
        }
        syncOrder();
        return true;
    }

    // Redirect a header click to the numeric key before Explorer's text
    // comparison can become the final order. Keep the same arrow convention.
    bool syncOrder(){
        SORTCOLUMN first{};
        if(!folder || !IsWindowVisible(list) || FAILED(folder->GetSortColumns(&first,1))) return false;
        int order=first.propkey==PKEY_Size ? int(first.direction) : 0;
        bool clicked=first.propkey==displayKey;
        if(clicked){
            auto next=direction==SORT_DESCENDING ? SORT_ASCENDING : SORT_DESCENDING;
            SORTCOLUMN keys[]={{PKEY_Size,next},{PKEY_ItemNameDisplay,SORT_ASCENDING}};
            if(FAILED(folder->SetSortColumns(keys,2))) return false;
            order=next;
        }
        if(order!=direction) rename(order);
        return clicked;
    }
};

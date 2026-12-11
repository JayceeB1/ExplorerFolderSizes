#pragma once
#include "view.h"

// In the file-system view, a single Size key uses Explorer's directory
// comparator. A multi-column sort uses the view's cached numeric values.
inline bool sizeFirst(IFolderView2* folder){
    SORTCOLUMN first{};
    return folder && SUCCEEDED(folder->GetSortColumns(&first,1)) && first.propkey==PKEY_Size;
}

inline bool orderBySize(IFolderView2* folder,bool changed){
    int n{};
    SORTCOLUMN keys[5]{};
    if(!folder || FAILED(folder->GetSortColumnCount(&n)) || n<1 || n>4 ||
       FAILED(folder->GetSortColumns(keys,n)) || keys[0].propkey!=PKEY_Size) return false;
    if(n==1){
        keys[1]={PKEY_ItemNameDisplay,SORT_ASCENDING};
        return SUCCEEDED(folder->SetSortColumns(keys,2));
    }
    if(!changed) return true;
    // Repeating identical keys is a no-op, even after SetViewProperty.
    // Ask for a fresh comparison and restore the exact user's key sequence.
    if(n<4){
        keys[n]={PKEY_ItemTypeText,SORT_ASCENDING};
        for(int i=1;i<n;i++) if(keys[i].propkey==PKEY_ItemTypeText) keys[n].propkey=PKEY_FileName;
        if(FAILED(folder->SetSortColumns(keys,n+1))) return false;
    }else if(FAILED(folder->SetSortColumns(keys,n-1))) return false;
    return SUCCEEDED(folder->SetSortColumns(keys,n));
}

// Consume the view's own enumeration in batches so filters and hidden items
// follow Explorer. Never use row indices while the view can reorder itself.
class FolderList {
    ComPtr<IEnumIDList> items;
    ComPtr<IShellFolder> local;
public:
    bool more() const {return items!=nullptr;}
    void clear(){items.Reset(); local.Reset();}
    bool open(const View& v){
        clear();
        ComPtr<IShellItem> dir;
        return SUCCEEDED(SHCreateItemFromParsingName(v.root.c_str(),nullptr,IID_PPV_ARGS(&dir))) &&
               dir && SUCCEEDED(dir->BindToHandler(nullptr,BHID_SFObject,IID_PPV_ARGS(&local))) &&
               local && SUCCEEDED(v.folder->Items(SVGIO_ALLVIEW,IID_PPV_ARGS(&items))) && items;
    }
    template<class Add>
    void read(const wstring& root,Add add){
        if(!more()) return;
        PITEMID_CHILD children[256]{};
        ULONG count{};
        auto hr=items->Next(ARRAYSIZE(children),children,&count);
        for(ULONG i=0;i<count;i++){
            Row row{L"",{children[i],CoTaskMemFree}};
            WIN32_FIND_DATAW f{};
            if(FAILED(SHGetDataFromIDListW(local.Get(),children[i],SHGDFIL_FINDDATA,&f,sizeof(f))) ||
               !(f.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) || !*f.cFileName ||
               wcspbrk(f.cFileName,L"\\/:") || !wcscmp(f.cFileName,L".") || !wcscmp(f.cFileName,L"..")) continue;
            row.path=root+f.cFileName;
            add(std::move(row));
        }
        if(hr!=S_OK || !count) clear();
    }
};

// Pass the HWND of a disposable Explorer window and its exact test directory.
#include "main.cpp"
#include <cstdio>
#include <cassert>
#include <filesystem>
namespace fs=std::filesystem;
static Size measure(const wstring& p){
    Scan scan(p);
    int slices=0;
    while(!scan.step([]{return false;},GetTickCount64()+20)) ++slices;
    wprintf(L"%s -> %llu bytes, %d slices\n",p.c_str(),scan.size.bytes,slices+1);
    return scan.size;
}
static void runFor(App& app, HWND w,int ms){
    auto start=GetTickCount64();
    do{
        MSG msg{};
        while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){
            TranslateMessage(&msg);DispatchMessageW(&msg);
        }
        updating=true;
        app.tick(w);
        updating=false;
        Sleep(180);
    }while(GetTickCount64()-start<static_cast<ULONGLONG>(ms));
}
static uint64_t value(const View& v,const wchar_t* name){
    for(auto& row:v.rows) if(row.path==v.root+name){
        PROPVARIANT old{};
#pragma warning(suppress:4996)
        auto hr=v.folder->GetViewProperty(row.pidl.get(),PKEY_Size,&old);
        auto n=old.uhVal.QuadPart;
        bool ok=SUCCEEDED(hr) && old.vt==VT_UI8;
        PropVariantClear(&old);
        if(ok) return n;
    }
    return UINT64_MAX;
}
int wmain(int argc, wchar_t** argv){
    if(argc!=3) return 1;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    HWND h=reinterpret_cast<HWND>(_wcstoui64(argv[1],nullptr,10));
    explorer::Reader reader;
    assert(reader.init());
    auto v=reader.read(h);
    const auto root=wstring(argv[2])+L"\\";
    if(v.root!=root || !root.ends_with(L"\\Sample\\") || v.rows.empty()) return 3;
    assert(v.current());
    for(auto& row:v.rows){
        assert(!row.path.ends_with(L"File.txt"));
        assert(v.publish(row,nullptr));
    }
    assert(measure(root+L"A empty")==Size{});
    assert(measure(root+L"B documents")==Size{1536});
    assert(measure(root+L"C photos")==Size{3145728});
    assert(measure(root+L"Absent").partial);
    if(fs::exists(root+L"E archives\\Link")) assert(measure(root+L"E archives\\Link").excluded);
    Scan cancelled(root+L"C photos");
    assert(!cancelled.step([]{return true;},GetTickCount64()+100));
    assert(!explorer::localPath(L"\\\\server\\test"));
    App app;
    assert(app.init());
    runFor(app,h,1000);
    assert(value(v,L"A empty")==0);
    assert(value(v,L"B documents")==1536);
    assert(value(v,L"C photos")==3145728);
    assert(value(v,L"E archives")==0);
    const auto temp=root+L"C photos\\Nested\\new.tmp";
    HANDLE f=CreateFileW(temp.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,0,nullptr);
    assert(f!=INVALID_HANDLE_VALUE);
    DWORD written=0;
    BYTE data[4096]{};
    assert(WriteFile(f,data,sizeof(data),&written,nullptr) && written==sizeof(data));
    CloseHandle(f);
    runFor(app,h,2200);
    bool changed=value(v,L"C photos")==3149824;
    assert(DeleteFileW(temp.c_str()));
    assert(changed);
    runFor(app,h,2200);
    assert(value(v,L"C photos")==3145728);
    wprintf(L"OK %zu rows, create/delete OK\n",v.rows.size());
    fflush(stdout);
    if(fs::exists(root+L"Z last")){
        auto sort=[&](PROPERTYKEY key,SORTDIRECTION direction){
            SORTCOLUMN single{key,direction};
            assert(SUCCEEDED(v.folder->SetSortColumns(&single,1)));
        };
        auto position=[&](const wchar_t* name){
            int n=0;
            v.folder->ItemCount(SVGIO_ALLVIEW,&n);
            for(int i=0;i<n;++i){
                ComPtr<IShellItem> item;
                if(SUCCEEDED(v.folder->GetItem(i,IID_PPV_ARGS(&item))) &&
                   explorer::itemName(item.Get(),SIGDN_FILESYSPATH)==root+name) return i;
            }
            return -1;
        };
        auto check=[&](bool asc){
            int d=position(L"D.ext"),b=position(L"B documents"),c=position(L"C photos"),z=position(L"Z last");
            wprintf(L"asc %d -> empty=%d small=%d medium=%d large=%d sizeFirst=%d\n",asc,d,b,c,z,sizeFirst(v.folder.Get()));
            fflush(stdout);
            assert(sizeFirst(v.folder.Get()) && d>=0 && b>=0 && c>=0 && z>=0);
            assert(asc ? (d<b && b<c && c<z) : (d>b && b>c && c>z));
        };
        assert(value(v,L"Z last")==UINT64_MAX);
        sort(PKEY_Size,SORT_DESCENDING);
        runFor(app,h,3300);
        check(false);
        const auto growth=root+L"D.ext\\temp.bin";
        HANDLE growing=CreateFileW(growth.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,0,nullptr);
        assert(growing!=INVALID_HANDLE_VALUE);
        LARGE_INTEGER end{}; end.QuadPart=6*1024*1024;
        assert(SetFilePointerEx(growing,end,nullptr,FILE_BEGIN) && SetEndOfFile(growing));
        CloseHandle(growing);
        runFor(app,h,3400);
        const int afterGrowth=position(L"D.ext");
        assert(DeleteFileW(growth.c_str()));
        wprintf(L"after growth, D.ext index %d\n",afterGrowth);
        assert(afterGrowth==0);
        runFor(app,h,3200);
        check(false);
        sort(PKEY_Size,SORT_ASCENDING);
        runFor(app,h,3000);
        check(true);
        int n=0, measured=0;
        v.folder->ItemCount(SVGIO_ALLVIEW,&n);
        for(int i=0;i<n;++i){
            PITEMID_CHILD id{};
            assert(SUCCEEDED(v.folder->Item(i,&id)) && id);
            PROPVARIANT size{};
#pragma warning(suppress:4996)
            auto hr=v.folder->GetViewProperty(id,PKEY_Size,&size);
            if(SUCCEEDED(hr) && size.vt==VT_UI8) ++measured;
            CoTaskMemFree(id);
            PropVariantClear(&size);
        }
        wprintf(L"%d of %d rows have sizes\n",measured,n);
        assert(measured>=n-1);
        sort(PKEY_ItemNameDisplay,SORT_ASCENDING);
        runFor(app,h,1200);
        assert(!sizeFirst(v.folder.Get()) && position(L"B documents")<position(L"C photos"));
    }
    runFor(app,nullptr,400);
    wprintf(L"OK suspend\n");
    return 0;
}

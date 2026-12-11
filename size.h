#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include <cstdint>
#include <algorithm>
using std::wstring;

struct Size {
    uint64_t bytes{};
    bool partial{}, excluded{};
    bool operator==(const Size&) const = default;
};

// Iterative depth-first enumeration. Keep at most one handle per level,
// never read file contents, and yield regularly even in a very wide directory.
class Scan {
    struct Frame {
        HANDLE h;
        size_t length;
    };
    wstring path;
    std::vector<Frame> stack;
    bool entering=true;
    static constexpr DWORD skip=FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_OFFLINE|
        FILE_ATTRIBUTE_RECALL_ON_OPEN|FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS;
public:
    Size size;
    explicit Scan(const wstring& dir):path(L"\\\\?\\"+dir){}
    Scan(const Scan&)=delete;
    ~Scan(){ for(auto& f:stack) FindClose(f.h); }
    template<class Cancel>
    bool step(Cancel stop, ULONGLONG until){
        WIN32_FIND_DATAW f{};
        unsigned batch=0;
        do {
            if(stop()) return false;
            if(entering){
                entering=false;
                const DWORD attr=GetFileAttributesW(path.c_str());
                if(attr==INVALID_FILE_ATTRIBUTES || !(attr&FILE_ATTRIBUTE_DIRECTORY)) {size.partial=true; continue;}
                if(attr&skip) {
                    if(stack.empty()) size.excluded=true;
                    else if(!(attr&FILE_ATTRIBUTE_REPARSE_POINT)) size.partial=true;
                    continue;
                }
                HANDLE h=FindFirstFileExW((path+L"\\*").c_str(),FindExInfoBasic,&f,FindExSearchNameMatch,nullptr,0);
                if(h==INVALID_HANDLE_VALUE){
                    if(GetLastError()!=ERROR_FILE_NOT_FOUND) size.partial=true;
                    continue;
                }
                stack.push_back({h,path.size()});
            } else {
                if(stack.empty()) return true;
                path.resize(stack.back().length);
                if(!FindNextFileW(stack.back().h,&f)){
                    if(GetLastError()!=ERROR_NO_MORE_FILES) size.partial=true;
                    FindClose(stack.back().h);
                    stack.pop_back();
                    continue;
                }
            }
            if(f.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY){
                if(!wcscmp(f.cFileName,L".") || !wcscmp(f.cFileName,L"..")) continue;
                if(f.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT) continue;
                if((f.dwFileAttributes&skip) || stack.size()>=256){size.partial=true; continue;}
                path+=L'\\'; path+=f.cFileName;
                entering=true;
            }else if(f.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT){
                continue;
            }else size.bytes+=(uint64_t(f.nFileSizeHigh)<<32)|f.nFileSizeLow;
        } while((entering || !stack.empty()) && ++batch<4096 && GetTickCount64()<until);
        return !entering && stack.empty();
    }
};

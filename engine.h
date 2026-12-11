#pragma once
#include "sort.h"
#include <atomic>
#include <deque>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <map>
#include <set>
#include <optional>

// One low-priority worker. Slice long walks so that small neighbours show up first.
class Worker {
public:
    struct Job {
        const wstring path;
        std::atomic_bool cancelled{false};
        std::unique_ptr<Scan> scan;
        explicit Job(const wstring& p):path(p){}
    };
    using Ticket=std::shared_ptr<Job>;
    struct Result { Ticket job; Size size; };
private:
    std::mutex lock;
    std::condition_variable cv;
    std::deque<Ticket> pending;
    std::vector<Result> done;
    std::atomic_bool quit{false};
    std::thread thread;
    void run(){
        SetThreadPriority(GetCurrentThread(),THREAD_MODE_BACKGROUND_BEGIN);
        std::unique_lock guard(lock);
        while(true){
            cv.wait(guard,[this]{return quit || !pending.empty();});
            if(quit) break;
            auto job=std::move(pending.front());
            pending.pop_front();
            guard.unlock();
            auto stop=[&]{return quit || job->cancelled;};
            bool finished=false;
            Size result{};
            if(!stop()){
                if(!job->scan) job->scan=std::make_unique<Scan>(job->path);
                finished=job->scan->step(stop,GetTickCount64()+20);
                result=job->scan->size;
            }
            if(finished || stop()) job->scan.reset();
            guard.lock();
            if(!stop()){
                if(finished) done.push_back({job,result});
                else pending.push_back(job);
            }
        }
        SetThreadPriority(GetCurrentThread(),THREAD_MODE_BACKGROUND_END);
    }
public:
    Worker():thread([this]{run();}){}
    ~Worker(){
        { std::lock_guard guard(lock); quit=true; }
        cv.notify_one();
        thread.join();
    }
    Ticket submit(const wstring& path){
        auto t=std::make_shared<Job>(path);
        { std::lock_guard guard(lock); pending.push_back(t); }
        cv.notify_one();
        return t;
    }
    std::vector<Result> take(){
        std::lock_guard guard(lock);
        return std::exchange(done,{});
    }
};

// One asynchronous notification for the open directory tree. No polling of files.
class Watch {
    HANDLE dir=INVALID_HANDLE_VALUE;
    HANDLE event=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    OVERLAPPED ov{};
    alignas(DWORD) BYTE buffer[32768]{};
    bool arm(){
        if(!event) return false;
        ResetEvent(event);
        ov={}; ov.hEvent=event;
        return ReadDirectoryChangesW(dir,buffer,sizeof(buffer),TRUE,
            FILE_NOTIFY_CHANGE_FILE_NAME|FILE_NOTIFY_CHANGE_DIR_NAME|FILE_NOTIFY_CHANGE_SIZE|
            FILE_NOTIFY_CHANGE_LAST_WRITE,nullptr,&ov,nullptr)!=FALSE;
    }
public:
    Watch()=default;
    Watch(const Watch&)=delete;
    ~Watch(){ close(); if(event) CloseHandle(event); }
    bool active() const { return dir!=INVALID_HANDLE_VALUE; }
    void close(){
        if(!active()) return;
        CancelIoEx(dir,&ov);
        DWORD bytes{};
        GetOverlappedResult(dir,&ov,&bytes,TRUE);
        CloseHandle(dir);
        dir=INVALID_HANDLE_VALUE;
    }
    void open(const wstring& root){
        close();
        wstring path=L"\\\\?\\"+root;
        if(root.size()>3) path.pop_back();
        dir=CreateFileW(path.c_str(),FILE_LIST_DIRECTORY,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
            nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OVERLAPPED,nullptr);
        if(active() && !arm()){CloseHandle(dir); dir=INVALID_HANDLE_VALUE;}
    }
    template<class Changed>
    void poll(Changed changed){
        if(!active() || WaitForSingleObject(event,0)!=WAIT_OBJECT_0) return;
        DWORD bytes{};
        if(!GetOverlappedResult(dir,&ov,&bytes,FALSE) || bytes==0) changed(wstring{},true);
        else {
            for(DWORD off=0;off<bytes;){
                auto* f=reinterpret_cast<FILE_NOTIFY_INFORMATION*>(buffer+off);
                wstring name(f->FileName,f->FileNameLength/sizeof(wchar_t));
                auto slash=name.find(L'\\');
                changed(name.substr(0,slash),slash==wstring::npos && f->Action!=FILE_ACTION_MODIFIED);
                if(!f->NextEntryOffset) break;
                off+=f->NextEntryOffset;
            }
        }
        if(!arm()){CloseHandle(dir); dir=INVALID_HANDLE_VALUE;}
    }
};

class Engine {
    struct Entry {
        Worker::Ticket job;
        std::optional<Size> value;
        ULONGLONG updated=0,dirty=0;
        bool visible=false;
        Row row;
    };
    Worker worker;
    Watch watch;
    std::map<wstring,Entry> cache;
    View view;
    FolderList pending;
    int count=-1;
    bool sorting=false, changed=false, rebuild=false;
    ULONGLONG lastOrder=0;
    static void cancel(Entry& e){
        if(e.job) e.job->cancelled=true;
        e.job.reset();
    }
    void invalidate(const wstring& leaf,ULONGLONG now){
        auto mark=[now](Entry& e){ if(!e.dirty) e.dirty=now; };
        if(!leaf.empty()){
            auto it=cache.find(view.root+leaf);
            if(it!=cache.end()){mark(it->second);return;}
        }
        for(auto& [path,e]:cache){
            if(leaf.empty() || !_wcsicmp(leaf.c_str(),path.c_str()+view.root.size())) mark(e);
        }
    }
    void include(Row row,bool visible){
        auto& e=cache[row.path];
        if(!visible && e.visible) return;
        e.row=std::move(row);
        e.visible=visible;
        bool written=false;
        view.publish(e.row,e.value ? &*e.value : nullptr,&written);
        if(written && sorting){
            changed=true;
            // A refresh discards the entire view cache, not only visible rows.
            if(visible && e.value && !pending.more()) rebuild=true;
        }
    }
    void prune(){
        for(auto it=cache.begin();it!=cache.end();){
            if(!it->second.row.pidl){
                cancel(it->second);
                if(cache.size()>1024 || !it->second.value){ it=cache.erase(it); continue; }
            }
            ++it;
        }
    }
public:
    bool orderChanged() const {
        return view.hasSize && view.folder && sizeFirst(view.folder.Get())!=sorting;
    }
    void reset(){
        suspend();
        cache.clear();
        view={};
        watch.close();
    }
    void suspend(){
        for(auto& pair:cache){
            cancel(pair.second);
            pair.second.row={};
        }
        pending.clear(); sorting=changed=rebuild=false; count=-1; lastOrder=0;
        view.rows.clear();
        view.folder.Reset();
        view.owner=nullptr;
    }
    void update(View next){
        if(next.root!=view.root){
            reset();
            if(!next.root.empty()) watch.open(next.root);
        }
        const bool same=next.list==view.list && next.owner==view.owner;
        view=std::move(next);
        const bool bySize=view.hasSize && sizeFirst(view.folder.Get());
        int total=-1;
        if(bySize) view.folder->ItemCount(SVGIO_ALLVIEW,&total);
        const bool begin=bySize && (!sorting || !same || rebuild || total!=count);
        sorting=bySize;
        count=total;
        if(!sorting || begin){
            pending.clear();
            rebuild=false;
            if(begin && !pending.open(view)) rebuild=true;
            for(auto& pair:cache) pair.second.row={};
        }
        for(auto& pair:cache) pair.second.visible=false;
        for(auto& row:view.rows) include(row,true);
        if(!pending.more()) prune();
        if(sorting && !pending.more() && !changed) orderBySize(view.folder.Get(),false);
    }
    void tick(){
        const auto now=GetTickCount64();
        watch.poll([&](const wstring& leaf,bool listing){
            if(listing && sorting) rebuild=true;
            invalidate(leaf,now);
        });
        auto results=worker.take();
        if(!view.folder) return;
        if((!results.empty() || pending.more() || changed) && !view.current()){reset();return;}
        if(pending.more()){
            pending.read(view.root,[&](Row row){include(std::move(row),false);});
            if(!pending.more()) prune();
        }
        for(auto& result:results){
            auto i=cache.find(result.job->path);
            if(i==cache.end() || i->second.job!=result.job || result.job->cancelled) continue;
            auto& e=i->second;
            e.job.reset();
            e.value=result.size;
            e.updated=now;
            if(e.row.pidl) view.publish(e.row,&*e.value,sorting ? &changed : nullptr);
        }
        size_t active=0;
        for(auto& pair:cache) if(pair.second.job) ++active;
        auto schedule=[&](Entry& e){
            if(!e.row.pidl || e.job || active>=48) return;
            if(!e.value || (e.dirty && now-e.dirty>=500 && now-e.updated>=1500) ||
               (!watch.active() && now-e.updated>=60000)){
                e.dirty=0;
                e.job=worker.submit(e.row.path);
                ++active;
            }
        };
        for(auto& row:view.rows) schedule(cache.at(row.path));
        if(sorting && active<48){
            for(auto& pair:cache){
                schedule(pair.second);
                if(active>=48) break;
            }
        }
        if(!sorting) changed=false;
        if(sorting && (changed || !lastOrder) &&
           (!lastOrder || now-lastOrder>=1800 || (!active && !pending.more()))){
            // Re-read the keys just before applying them. A user click always wins.
            orderBySize(view.folder.Get(),changed);
            changed=false; lastOrder=now;
        }
    }
};

#pragma once
#include <windows.h>
#include <cstdint>
#include <string>

// Round to about three significant digits, keeping exact bytes for sorting.
inline std::wstring formatSize(uint64_t bytes,bool french){
    static constexpr const wchar_t* en[]={L"B",L"KB",L"MB",L"GB",L"TB",L"PB",L"EB"};
    static constexpr const wchar_t* fr[]={L"o",L"Ko",L"Mo",L"Go",L"To",L"Po",L"Eo"};
    unsigned unit=0;
    uint64_t scale=1;
    while(unit<6 && bytes/scale>=1024){ ++unit; scale*=1024; }
    uint64_t whole=bytes/scale;
    unsigned places=(!unit || whole>=100) ? 0 : (whole>=10 ? 1 : 2);
    const uint64_t factor=places==2 ? 100 : (places ? 10 : 1);
    // Long division keeps every intermediate below 10 * 2^60.
    auto remainder=bytes%scale;
    uint64_t fraction=0;
    for(unsigned i=0;i<places;i++){
        remainder*=10;
        fraction=fraction*10+remainder/scale;
        remainder%=scale;
    }
    if(remainder*2>=scale) ++fraction;
    whole+=fraction/factor;
    auto decimal=fraction%factor;
    if(whole==1024 && unit<6){ ++unit; whole=1; decimal=0; }
    auto result=std::to_wstring(whole);
    if(decimal){
        result+=french ? L',' : L'.';
        if(places==2 && decimal<10) result+=L'0';
        if(places==2 && decimal%10==0) decimal/=10;
        result+=std::to_wstring(decimal);
    }
    return result+L'\u00a0'+(french ? fr[unit] : en[unit]);
}

inline std::wstring formatSize(uint64_t bytes){
    return formatSize(bytes,PRIMARYLANGID(GetUserDefaultUILanguage())==LANG_FRENCH);
}

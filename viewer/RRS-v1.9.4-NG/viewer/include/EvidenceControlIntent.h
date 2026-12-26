#pragma once
#include "key-symbols.h"
#include <cstdint>
#include <QStringView>

// Deliberately narrow: these keys correspond to traction, reverser, brake
// controls in the simulator, or its built-in Alt+R start. Camera keys,
// screenshots, menu keys and modifiers alone cannot start evidence.
inline bool evidenceControlIntent(std::uint16_t key,bool alt,bool ctrl,bool shift) noexcept
{
    if(alt)return !ctrl&&!shift&&key==KEY_R;
    if(ctrl||shift)return false;
    return key==KEY_A||key==KEY_D||key==KEY_W||key==KEY_S||
           key==KEY_Quote||key==KEY_Semicolon||key==KEY_Leftbracket||key==KEY_Rightbracket;
}

// -1 unavailable; 0 native normal/warning; 1 emergency-brake contact.
inline int evidenceVl60Epk(QStringView text, int cab) noexcept
{
    if(cab<0||cab>1||text.size()>16384)return -1;
    const auto tag=cab?QStringView(u"CABINE 2|"):QStringView(u"CABINE 1|");
    const auto position=text.indexOf(tag);
    if(position<0)return -1;
    text=text.sliced(position+tag.size());
    const auto end=text.indexOf(u'\n');
    if(end>=0)text=text.first(end);
    if(text.contains(u"EPK:EMERGENCY |"))return 1;
    if(text.contains(u"EPK:on|")||text.contains(u"EPK: WHISTLE  |"))return 0;
    return -1;
}

// Native VL60 diagnostics append the explicit Autopilot::isActive readout
// only for a cab with a reverser handle. Ambiguity is unclassified.
enum class EvidenceDrivingMode { Unknown=0, Manual=1, Autopilot=2 };

inline EvidenceDrivingMode evidenceVl60DrivingMode(QStringView text,int cab) noexcept
{
    if(cab<0||cab>1||text.size()>16384)return EvidenceDrivingMode::Unknown;
    const auto hasReverser=[&](QStringView tag)->int{
        const auto start=text.indexOf(tag);
        if(start<0)return -1;
        auto section=text.sliced(start+tag.size());
        const auto end=section.indexOf(u'\n');
        if(end>=0)section=section.first(end);
        if(section.contains(u"NO REVERS HANDLE|"))return 0;
        if(section.contains(u"rev:")&&section.contains(u"|main:"))return 1;
        return -1;
    };
    const int first=hasReverser(u"CABINE 1|"),second=hasReverser(u"CABINE 2|");
    if((cab==0&&(first!=1||second!=0))||(cab==1&&(first!=0||second!=1)))return EvidenceDrivingMode::Unknown;
    const auto finalBreak=text.lastIndexOf(u'\n');
    if(finalBreak<0)return EvidenceDrivingMode::Unknown;
    const auto mode=text.sliced(finalBreak+1);
    if(mode.startsWith(u"АВТОВЕДЕНИЕ | Vтек.:"))return EvidenceDrivingMode::Autopilot;
    if(mode.startsWith(u"СОВЕТЧИК | Vтек.:"))return EvidenceDrivingMode::Manual;
    return EvidenceDrivingMode::Unknown;
}
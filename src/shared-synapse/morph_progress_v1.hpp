#pragma once
#include <cstdint>
#include <cmath>
#include <obs.h>
#include <util/platform.h>

namespace synapse {
// Native observation only. No target identity, settings or action authority.
enum MorphStateV1 : uint32_t { MorphRunning=1, MorphCompleted=2, MorphAborted=3 };
struct MorphProgressV1 {
    uint32_t version=1,size=sizeof(MorphProgressV1);
    uint64_t timestamp_ns=0,session=0;
    float progress=0,eased=0;
    uint32_t state=0,duration_ms=0;
};
static_assert(sizeof(MorphProgressV1)==40);
using MorphProgressReaderV1=bool (*)(MorphProgressV1 *,uint32_t);
inline constexpr uint64_t morph_fresh_ns=750000000ULL;
inline bool valid_morph_v1(const MorphProgressV1 &v,uint64_t now)
{
    return v.version==1&&v.size==sizeof(v)&&v.session&&v.timestamp_ns&&v.timestamp_ns<=now&&
        now-v.timestamp_ns<=morph_fresh_ns&&v.state>=MorphRunning&&v.state<=MorphAborted&&
        v.duration_ms>=250&&v.duration_ms<=30000&&std::isfinite(v.progress)&&v.progress>=0&&v.progress<=1&&
        std::isfinite(v.eased)&&v.eased>=0&&v.eased<=1&&
        (v.state!=MorphCompleted||(v.progress==1&&v.eased==1));
}
// Worker/control threads only during module lifetime. Do not retain reader.
inline bool read_morph_v1(MorphProgressV1 &out)
{
    out={};
    auto *module=obs_get_module("timeline");
    if(!module)return false;
    auto reader=reinterpret_cast<MorphProgressReaderV1>(
        os_dlsym(obs_get_module_lib(module),"timeline_morph_progress_v1"));
    MorphProgressV1 frame{};
    if(!reader||!reader(&frame,sizeof(frame))||!valid_morph_v1(frame,os_gettime_ns()))return false;
    out=frame;return true;
}
}

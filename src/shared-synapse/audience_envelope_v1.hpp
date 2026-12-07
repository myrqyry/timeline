#pragma once
#include <cstdint>
#include <cmath>
#include <obs.h>
#include <util/platform.h>

namespace synapse {
// Caller-owned, process-local observation. No chat identities, room names,
// action authority, or provider-owned memory cross this boundary.
struct AudienceEnvelopeV1 {
    uint32_t version=1,size=sizeof(AudienceEnvelopeV1);
    uint64_t timestamp_ns=0,session=0;
    float level=0;
    uint32_t participants=0;
};
static_assert(sizeof(AudienceEnvelopeV1)==32);
using AudienceEnvelopeReaderV1=bool (*)(AudienceEnvelopeV1 *,uint32_t);
inline constexpr uint64_t audience_fresh_ns=750000000ULL;
inline bool valid_audience_v1(const AudienceEnvelopeV1 &frame,uint64_t now)
{
    return frame.version==1&&frame.size==sizeof(frame)&&frame.session&&
        frame.timestamp_ns&&frame.timestamp_ns<=now&&now-frame.timestamp_ns<=audience_fresh_ns&&
        std::isfinite(frame.level)&&frame.level>=0.f&&frame.level<=1.f&&frame.participants<=256;
}
// Only use from a control/worker thread while OBS modules are loaded.
// Resolve each time; never retain the provider function across shutdown.
inline bool read_audience_v1(AudienceEnvelopeV1 &out)
{
    out={};
    auto *module=obs_get_module("timeline");
    if(!module)return false;
    auto reader=reinterpret_cast<AudienceEnvelopeReaderV1>(
        os_dlsym(obs_get_module_lib(module),"timeline_audience_envelope_v1"));
    AudienceEnvelopeV1 frame{};
    if(!reader||!reader(&frame,sizeof(frame))||!valid_audience_v1(frame,os_gettime_ns()))return false;
    out=frame;
    return true;
}
}

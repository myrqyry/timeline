#pragma once
#include "audience_envelope_v1.hpp"

namespace synapse {
// Scope is the exact normalized "platform:room" string, explicit length.
// Only trusted native consumers should call this helper; the transport
// owns grant checks before requesting or delivering an observation.
using AudienceScopeReaderV1=bool (*)(const char *,uint32_t,AudienceEnvelopeV1 *,uint32_t);
inline bool read_scoped_audience_v1(const char *scope,uint32_t size,AudienceEnvelopeV1 &out)
{
    out={};
    if(!scope||size<6||size>107)return false;
    auto *module=obs_get_module("timeline");
    if(!module)return false;
    auto reader=reinterpret_cast<AudienceScopeReaderV1>(
        os_dlsym(obs_get_module_lib(module),"timeline_audience_scope_v1"));
    AudienceEnvelopeV1 frame{};
    if(!reader||!reader(scope,size,&frame,sizeof(frame))||!valid_audience_v1(frame,os_gettime_ns()))return false;
    out=frame;
    return true;
}
}

// SPDX-License-Identifier: MIT
#include "brk2_protocol.h"
#ifdef OVERHAULED_RUST_BROKER_DECODER
#include "rust_request_bridge.h"
#endif
#include "worker_scheduler.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace nvlink::broker {
namespace {
constexpr uint16_t MSG_REQUEST = 3;
constexpr uint16_t MSG_RESPONSE = 4;
constexpr uint16_t FLAG_RESPONSE = 1;
constexpr uint16_t FLAG_END_STREAM = 4;
constexpr uint8_t WT_U8 = 1, WT_U32 = 3, WT_U64 = 4, WT_I64 = 5, WT_UTF8 = 8, WT_BYTES = 9, WT_UUID = 12;
constexpr uint8_t FIELD_CRITICAL = 1;
constexpr uint16_t PLACEMENT_REQUEST_FIELD = 14;
constexpr uint16_t PLACEMENT_RESPONSE_FIELD = 13;
// Keep the C++ decoder aligned with YuKKi-OS::brk2::MAX_FIELDS.
constexpr std::size_t kMaxBrk2Fields = 4096;
struct FieldView { uint16_t id; uint8_t type; uint8_t flags; const uint8_t* data; std::size_t size; };

uint16_t read16(const uint8_t* p) { return static_cast<uint16_t>((uint16_t(p[0]) << 8) | p[1]); }
uint32_t read32(const uint8_t* p) { return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3]; }
uint64_t read64(const uint8_t* p) { uint64_t v=0; for(int i=0;i<8;++i) v=(v<<8)|p[i]; return v; }
void put16(std::vector<uint8_t>& b,uint16_t v){b.push_back(uint8_t(v>>8));b.push_back(uint8_t(v));}
void put32(std::vector<uint8_t>& b,uint32_t v){for(int i=3;i>=0;--i)b.push_back(uint8_t(v>>(i*8)));}
void put64(std::vector<uint8_t>& b,uint64_t v){for(int i=7;i>=0;--i)b.push_back(uint8_t(v>>(i*8)));}
void put_field(std::vector<uint8_t>& p,uint16_t id,uint8_t type,const uint8_t* data,std::size_t n,uint8_t flags=0){
    if(n>std::numeric_limits<uint32_t>::max()) throw std::runtime_error("BRK2 field too large");
    put16(p,id);p.push_back(type);p.push_back(flags);put32(p,static_cast<uint32_t>(n));
    if(n) p.insert(p.end(),data,data+n);
}
void field_str(std::vector<uint8_t>& p,uint16_t id,const std::string& s){put_field(p,id,WT_UTF8,reinterpret_cast<const uint8_t*>(s.data()),s.size());}
void field_u8(std::vector<uint8_t>& p,uint16_t id,uint8_t v){put_field(p,id,WT_U8,&v,1);}
void field_u32(std::vector<uint8_t>& p,uint16_t id,uint32_t v){std::vector<uint8_t>b;put32(b,v);put_field(p,id,WT_U32,b.data(),b.size());}
void field_u64(std::vector<uint8_t>& p,uint16_t id,uint64_t v){std::vector<uint8_t>b;put64(b,v);put_field(p,id,WT_U64,b.data(),b.size());}
void field_i64(std::vector<uint8_t>& p,uint16_t id,int64_t v){std::vector<uint8_t>b;put64(b,static_cast<uint64_t>(v));put_field(p,id,WT_I64,b.data(),b.size());}
void field_bytes(std::vector<uint8_t>& p,uint16_t id,const std::vector<uint8_t>& v){put_field(p,id,WT_BYTES,v.data(),v.size());}

bool parse_fields(const std::vector<uint8_t>& body,std::vector<FieldView>* fields,std::string* error){
    std::size_t pos=BRK2_HEADER_BYTES;
    // A fixed bitset bounds duplicate detection to O(1) per field and avoids
    // quadratic scans on attacker-controlled TLV sequences.
    std::array<uint64_t, 1024> seen{};
    while(pos<body.size()){
        if(fields->size() >= kMaxBrk2Fields){if(error)*error="too many BRK2 TLV fields";return false;}
        if(body.size()-pos<8){if(error)*error="truncated BRK2 TLV header";return false;}
        FieldView f{read16(body.data()+pos),body[pos+2],body[pos+3],nullptr,read32(body.data()+pos+4)};
        pos+=8;
        if(f.flags & ~uint8_t(3)){if(error)*error="invalid BRK2 field flags";return false;}
        if(f.type<1||f.type>12){if(error)*error="unknown BRK2 wire type";return false;}
        if(f.size>body.size()-pos){if(error)*error="truncated BRK2 TLV value";return false;}
        f.data=body.data()+pos;pos+=f.size;
        const std::size_t word = static_cast<std::size_t>(f.id) / 64;
        const uint64_t mask = uint64_t{1} << (f.id % 64);
        if(seen[word] & mask){
            if(error)*error="duplicate BRK2 singular field";return false;
        }
        seen[word] |= mask;
        fields->push_back(f);
    }
    return true;
}
bool parse_nested_fields(const uint8_t* data,std::size_t size,std::vector<FieldView>* fields,std::string* error){
    std::array<uint64_t,1024> seen{};std::size_t pos=0;
    while(pos<size){if(fields->size()>=16){if(error)*error="too many nested placement fields";return false;}
        if(size-pos<8){if(error)*error="truncated nested placement TLV header";return false;}
        FieldView f{read16(data+pos),data[pos+2],data[pos+3],nullptr,read32(data+pos+4)};pos+=8;
        if(f.flags&~uint8_t(3)){if(error)*error="invalid nested placement flags";return false;}
        if(f.type<1||f.type>12){if(error)*error="unknown nested placement wire type";return false;}
        if(f.size>size-pos){if(error)*error="truncated nested placement value";return false;}
        f.data=data+pos;pos+=f.size;const std::size_t word=static_cast<std::size_t>(f.id)/64;
        const uint64_t mask=uint64_t{1}<<(f.id%64);if(seen[word]&mask){if(error)*error="duplicate nested placement field";return false;}
        seen[word]|=mask;fields->push_back(f);
    }return true;
}
bool nested_u8(const std::vector<FieldView>& fs,uint16_t id,uint8_t* out,std::string* error){
    const auto it=std::find_if(fs.begin(),fs.end(),[&](const FieldView& x){return x.id==id;});const auto*f=it==fs.end()?nullptr:&*it;if(!f||f->type!=WT_U8||f->size!=1){if(error)*error="missing or invalid nested placement u8";return false;}*out=f->data[0];return true;
}
bool nested_u16(const std::vector<FieldView>& fs,uint16_t id,uint16_t* out,std::string* error){
    const auto it=std::find_if(fs.begin(),fs.end(),[&](const FieldView& x){return x.id==id;});const auto*f=it==fs.end()?nullptr:&*it;if(!f||f->type!=2||f->size!=2){if(error)*error="missing or invalid nested placement u16";return false;}*out=read16(f->data);return true;
}
bool nested_u32(const std::vector<FieldView>& fs,uint16_t id,uint32_t* out,std::string* error){
    const auto it=std::find_if(fs.begin(),fs.end(),[&](const FieldView& x){return x.id==id;});const auto*f=it==fs.end()?nullptr:&*it;if(!f||f->type!=WT_U32||f->size!=4){if(error)*error="missing or invalid nested placement u32";return false;}*out=read32(f->data);return true;
}
bool nested_u64(const std::vector<FieldView>& fs,uint16_t id,uint64_t* out,std::string* error){
    const auto it=std::find_if(fs.begin(),fs.end(),[&](const FieldView& x){return x.id==id;});const auto*f=it==fs.end()?nullptr:&*it;if(!f||f->type!=WT_U64||f->size!=8){if(error)*error="missing or invalid nested placement u64";return false;}*out=read64(f->data);return true;
}
void field_u16(std::vector<uint8_t>& p,uint16_t id,uint16_t v){std::vector<uint8_t>b;put16(b,v);put_field(p,id,2,b.data(),b.size());}
void field_nested(std::vector<uint8_t>& p,uint16_t id,const std::vector<uint8_t>& v){put_field(p,id,11,v.data(),v.size());}
bool valid_utf8(const uint8_t* p,std::size_t n){
    std::size_t i=0;
    while(i<n){
        const uint8_t c=p[i++];
        if(c<=0x7f) continue;
        uint32_t cp=0;std::size_t extra=0;
        if(c>=0xc2&&c<=0xdf){cp=c&0x1f;extra=1;}
        else if(c>=0xe0&&c<=0xef){cp=c&0x0f;extra=2;}
        else if(c>=0xf0&&c<=0xf4){cp=c&0x07;extra=3;}
        else return false;
        if(extra>n-i)return false;
        for(std::size_t j=0;j<extra;++j){const uint8_t d=p[i++];if((d&0xc0)!=0x80)return false;cp=(cp<<6)|(d&0x3f);}
        if((extra==1&&cp<0x80)||(extra==2&&cp<0x800)||(extra==3&&cp<0x10000)||cp>0x10ffff||(cp>=0xd800&&cp<=0xdfff))return false;
    }
    return true;
}
const FieldView* find(const std::vector<FieldView>& fs,uint16_t id){for(const auto& f:fs)if(f.id==id)return &f;return nullptr;}
bool get_string(const std::vector<FieldView>& fs,uint16_t id,std::string* out,std::string* error){
    const auto* f=find(fs,id);if(!f||f->type!=WT_UTF8){if(error)*error="missing or wrong-type BRK2 string field "+std::to_string(id);return false;}
    if(!valid_utf8(f->data,f->size)){if(error)*error="invalid UTF-8 in BRK2 string field";return false;}
    out->assign(reinterpret_cast<const char*>(f->data),f->size);
    if(out->empty()){if(error)*error="empty BRK2 required string field "+std::to_string(id);return false;}
    return true;
}
bool get_fixed(const std::vector<FieldView>& fs,uint16_t id,uint8_t type,std::size_t n,const uint8_t** data,std::string* error){
    const auto* f=find(fs,id);if(!f||f->type!=type||f->size!=n){if(error)*error="missing or invalid BRK2 field "+std::to_string(id);return false;}*data=f->data;return true;
}
std::vector<uint8_t> envelope(uint16_t type,uint16_t flags,uint64_t request_id,uint32_t schema,const std::vector<uint8_t>& payload){
    std::vector<uint8_t> b;b.reserve(BRK2_HEADER_BYTES+payload.size());
    put32(b,BRK2_MAGIC);b.push_back(BRK2_MAJOR);b.push_back(0);put16(b,BRK2_HEADER_BYTES);
    put16(b,type);put16(b,flags);put64(b,request_id);put32(b,schema);put16(b,1);put16(b,0);
    put32(b,static_cast<uint32_t>(payload.size()));b.insert(b.end(),payload.begin(),payload.end());return b;
}
} // namespace

static bool decode_brk2_request_body_cpp(const std::vector<uint8_t>& body,BrokerRequest* out,uint64_t* request_id,std::string* error,const ProtocolLimits& limits){
    auto fail=[&](const char* s){if(error)*error=s;return false;};
    if(!out||!request_id)return fail("null BRK2 output");
    if(body.size()<BRK2_HEADER_BYTES||body.size()>limits.max_frame_bytes)return fail("invalid BRK2 frame size");
    if(read32(body.data())!=BRK2_MAGIC)return fail("invalid BRK2 magic");
    if(body[4]!=2)return fail("unsupported BRK2 major version");
    if(read16(body.data()+6)!=BRK2_HEADER_BYTES)return fail("invalid BRK2 header length");
    if(read16(body.data()+8)!=MSG_REQUEST)return fail("unexpected BRK2 message type");
    if(read16(body.data()+10)!=0)return fail("unsupported BRK2 request flags");
    if(read16(body.data()+26)!=0)return fail("BRK2 reserved field must be zero");
    const std::size_t payload_len=read32(body.data()+28);
    if(payload_len>limits.max_payload_bytes||payload_len!=body.size()-BRK2_HEADER_BYTES)return fail("BRK2 payload length mismatch or limit exceeded");
    if(read32(body.data()+20)!=BRK2_SCHEMA_REQUEST||read16(body.data()+24)!=1)return fail("unsupported BRK2 request schema");
    *request_id=read64(body.data()+12);
    std::vector<FieldView> fs;if(!parse_fields(body,&fs,error))return false;
    for (const auto& f : fs) if (!(f.id >= 1 && f.id <= 14) && (f.flags & FIELD_CRITICAL)) return fail("unknown critical BRK2 field");
    BrokerRequest req;
    if(!get_string(fs,1,&req.task_id,error)||!get_string(fs,2,&req.source,error)||!get_string(fs,3,&req.destination,error)||!get_string(fs,4,&req.kind,error))return false;
    for (const auto* value : {&req.task_id, &req.source, &req.destination, &req.kind}) if (value->size() > limits.max_string_bytes) return fail("BRK2 string exceeds configured limit");
    const uint8_t *p=nullptr;
    if(!get_fixed(fs,5,WT_U8,1,&p,error))return false;req.priority=p[0];
    if(!get_fixed(fs,6,WT_U32,4,&p,error))return false;req.timeout_ms=read32(p);
    if(!get_fixed(fs,7,WT_BYTES,find(fs,7)?find(fs,7)->size:0,&p,error))return false;
    const auto* payload=find(fs,7);if(payload->size>limits.max_payload_bytes)return fail("BRK2 request payload exceeds limit");
    req.payload.assign(payload->data,payload->data+payload->size);
    if(const auto* key=find(fs,8)){if(key->type!=WT_UUID||key->size!=16)return fail("invalid BRK2 idempotency key");}
    if(const auto* deadline=find(fs,9)){
        if(deadline->type!=WT_U64||deadline->size!=8)return fail("invalid BRK2 deadline");
        const uint64_t value=read64(deadline->data);
        if(value==0||value>static_cast<uint64_t>(std::numeric_limits<int64_t>::max()))return fail("BRK2 deadline is outside the supported Unix-nanosecond range");
        req.deadline_unix_ns=value;
    }
    if(const auto* pref=find(fs,10)){
        if(pref->type!=WT_UTF8)return fail("invalid BRK2 device_preference type");
        std::string value(reinterpret_cast<const char*>(pref->data),pref->size);
        if(value!="cpu"&&value!="gpu"&&value!="npu"&&value!="auto")return fail("unknown BRK2 device_preference");
        req.device_preference=value;
    }
    if(const auto* worker=find(fs,11)){
        if(worker->type!=WT_UTF8||worker->size==0||worker->size>limits.max_string_bytes||
           !valid_utf8(worker->data,worker->size))return fail("invalid BRK2 worker_class");
        const std::string value(reinterpret_cast<const char*>(worker->data),worker->size);
        if(!parse_worker_class(value,&req.worker_class))return fail("unknown BRK2 worker_class");
        req.worker_class_explicit=true;
    }
    if(const auto* affinity=find(fs,12)){
        if(affinity->type!=WT_U64||affinity->size!=8)return fail("invalid BRK2 spatial_affinity_key");
        req.spatial_affinity_key=read64(affinity->data);
    }
    if(const auto* numa=find(fs,13)){
        if(numa->type!=WT_U32||numa->size!=4)return fail("invalid BRK2 preferred_numa_node");
        req.preferred_numa_node=read32(numa->data);
    }
    if(const auto* placement=find(fs,PLACEMENT_REQUEST_FIELD)){
        if(placement->type!=11)return fail("invalid BRK2 locality placement wire type");
        std::vector<FieldView> nested;if(!parse_nested_fields(placement->data,placement->size,&nested,error))return false;
        for(const auto& f:nested)if(!(f.id>=1&&f.id<=5)&&(f.flags&FIELD_CRITICAL))return fail("unknown critical nested placement field");
        uint16_t version=0;uint8_t scope=0,mode=0;uint64_t max_bytes=0;
        if(!nested_u16(nested,1,&version,error)||!nested_u8(nested,2,&scope,error)||!nested_u8(nested,3,&mode,error)||!nested_u64(nested,5,&max_bytes,error))return false;
        if(version!=1||scope!=1)return fail("unsupported BRK2 locality placement version or scope");
        if(mode<1||mode>3)return fail("unknown BRK2 locality placement mode");
        if(max_bytes==0||max_bytes>req.payload.size())return fail("BRK2 locality placement max_bytes exceeds request payload");
        PlacementIntent intent;intent.mode=static_cast<PlacementMode>(mode);intent.max_bytes=max_bytes;
        for(const auto& f:nested)if(f.id>=1&&f.id<=5&&(f.flags&2))return fail("known nested placement fields must be singular");
        if(placement->flags&2)return fail("BRK2 locality placement field must be singular");
        if(const auto* node=find(nested,4)){uint32_t n=0;if(!nested_u32(nested,4,&n,error))return false;intent.numa_node=n;}
        if((mode==1||mode==2)&&!intent.numa_node)return fail("prefer/bind placement requires NUMA node");
        if(mode==3&&intent.numa_node)return fail("interleave placement must not name one NUMA node");
        if(((placement->flags&FIELD_CRITICAL)!=0)!=(mode!=1))return fail("BRK2 locality placement critical flag does not match mode");
        req.locality_placement=intent;
    }
    if(req.worker_class_explicit && req.worker_class==WorkerClass::RealtimeSpatial &&
       !req.spatial_affinity_key)return fail("realtime-spatial BRK2 directive requires spatial_affinity_key");
    if(req.timeout_ms==0||req.timeout_ms>BROKER_MAX_TIMEOUT_MS)return fail("BRK2 timeout_ms outside 1..300000");
    *out=std::move(req);return true;
}

bool decode_brk2_request_body(const std::vector<uint8_t>& body, BrokerRequest* out,
                              uint64_t* request_id, std::string* error, const ProtocolLimits& limits) {
#ifdef OVERHAULED_RUST_BROKER_DECODER
    if (out && request_id) {
        if (rust_core::decode(2, body, *out, *request_id, limits)) return true;
        BrokerRequest rejected;
        if (decode_brk2_request_body_cpp(body, &rejected, request_id, error, limits) && error)
            *error = "Rust BRK2 decoder parity mismatch";
        return false;
    }
#endif
    return decode_brk2_request_body_cpp(body, out, request_id, error, limits);
}

std::vector<uint8_t> encode_brk2_response_body(const BrokerResponse& r,uint64_t request_id,const ProtocolLimits& limits){
    if(r.result.size()>limits.max_payload_bytes)throw std::runtime_error("BRK2 response payload exceeds limit");
    if(r.task_id.size()>limits.max_string_bytes)throw std::runtime_error("BRK2 response task_id exceeds configured limit");
    std::string bounded_error=r.error;
    if(bounded_error.size()>limits.max_string_bytes) bounded_error.resize(limits.max_string_bytes);
    std::vector<uint8_t> p;
    field_str(p,1,r.task_id);field_u8(p,2,static_cast<uint8_t>(r.status));
    field_i64(p,3,static_cast<int64_t>(r.selected_gpu));field_u64(p,4,r.latency_ms);
    field_bytes(p,5,r.result);field_str(p,6,bounded_error);
    field_str(p,7,backend_name(r.backend));
    if(r.locality_placement_result) {
        const auto& result=*r.locality_placement_result;
        if((result.outcome==PlacementOutcome::Honored&&result.reason)||
           (result.outcome!=PlacementOutcome::Honored&&!result.reason))
            throw std::runtime_error("invalid BRK2 locality placement result/reason combination");
        if(result.outcome==PlacementOutcome::Rejected && (r.status!=TaskStatus::Rejected || result.applied_numa_node))
            throw std::runtime_error("rejected BRK2 locality placement must reject the task and omit applied node");
        std::vector<uint8_t> nested;field_u16(nested,1,1);field_u8(nested,2,1);
        field_u8(nested,3,static_cast<uint8_t>(result.outcome));
        if(result.applied_numa_node)field_u32(nested,4,*result.applied_numa_node);
        if(result.reason)field_u16(nested,5,static_cast<uint16_t>(*result.reason));
        field_nested(p,PLACEMENT_RESPONSE_FIELD,nested);
    }
    if(r.worker_telemetry_available) {
        field_str(p,8,worker_class_name(r.worker_class));
        field_u64(p,9,r.queue_wait_us);
        field_u64(p,10,r.service_time_us);
        field_u32(p,11,r.worker_id);
        if(r.worker_numa_node) field_u32(p,12,*r.worker_numa_node);
    }
    if(p.size()>limits.max_payload_bytes||BRK2_HEADER_BYTES+p.size()>limits.max_frame_bytes)throw std::runtime_error("BRK2 response exceeds frame limit");
    return envelope(MSG_RESPONSE,FLAG_RESPONSE|FLAG_END_STREAM,request_id,BRK2_SCHEMA_RESPONSE,p);
}
} // namespace nvlink::broker

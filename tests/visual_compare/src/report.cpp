#include "aether_visual_compare/report.hpp"
#include <algorithm>
#include "sha256.hpp"
#include <cmath>
#include <cstddef>
#include <iomanip>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <utility>
namespace avc {
namespace {
constexpr std::array<std::string_view,10> stage_names{"arguments","output_prepare","input_read","manifest_parse","resource_validation","aether_capture","webview2_capture","comparison","coverage","output_commit"};
constexpr std::array<std::string_view,6> statuses{"not_run","passed","failed","blocked","not_implemented","cancelled"};
constexpr std::array<std::string_view,28> reasons{"NOT_REQUESTED","OK","OUTSIDE_SCOPE","NOT_IMPLEMENTED","INVALID_ARGUMENTS","INPUT_UNREADABLE","INPUT_INVALID","INPUT_TOO_LARGE","INVALID_UTF8","INVALID_MANIFEST","RESOURCE_INVALID","RESOURCE_UNREADABLE","RESOURCE_MISMATCH","RESOURCE_LIMIT","INVALID_PATH","POLICY_BLOCKED","CANCELLED","OUTPUT_IO","INTERNAL_FAILURE","NATIVE_INVALID_ARGUMENT","NATIVE_UNSUPPORTED","NATIVE_LIMIT_EXCEEDED","NATIVE_OUT_OF_MEMORY","NATIVE_INTERNAL","NATIVE_ABI_MISMATCH","NATIVE_FRAME_INVALID","NATIVE_RESOURCE_UNSUPPORTED","NATIVE_FONT_SELECTION"};
constexpr std::array<int,14> priority{13,14,10,12,2,3,4,5,6,7,8,9,11,0};
template<class T> bool contains(const T& values, std::string_view s) { return std::find(values.begin(),values.end(),s)!=values.end(); }
std::size_t rank(int c) { const auto p=std::find(priority.begin(),priority.end(),c); return static_cast<std::size_t>(p-priority.begin()); }
bool hex(std::string_view s,std::size_t n) { return s.size()==n && std::all_of(s.begin(),s.end(),[](char c){ return (c>='0'&&c<='9')||(c>='a'&&c<='f'); }); }
bool label(std::string_view s) { return s.size()==5 && s[0]=='r' && std::all_of(s.begin()+1,s.end(),[](char c){return c>='0'&&c<='9';}) && s!="r0000" && s<="r1024"; }
// All strings admitted here are closed ASCII tokens or hexadecimal digests.
// Escaping is still complete for JSON string controls and metacharacters.
std::string quote(std::string_view s) {
 std::string result="\""; constexpr char h[]="0123456789abcdef";
 for(unsigned char c:s) { if(c=='"'||c=='\\') {result+='\\';result+=static_cast<char>(c);} else if(c<32) {result+="\\u00";result+=h[c>>4];result+=h[c&15];} else result+=static_cast<char>(c); }
 return result+'"';
}
std::string nullable(const std::optional<std::string>& s) {return s?quote(*s):"null";}
// v3 accepts only the bounded, canonical RGBA8/stored-DEFLATE encoder format.
// This validates pixels and checksums, not visual semantics.
bool valid_b0_png(std::string_view s,unsigned w,unsigned h) {
 if(!w||!h||w>2048||h>2048||s.size()<57||s.substr(0,8)!=std::string_view("\x89PNG\r\n\x1a\n",8))return false;
 const auto be=[](std::string_view b,std::size_t p){return (std::uint32_t(static_cast<unsigned char>(b[p]))<<24)|(std::uint32_t(static_cast<unsigned char>(b[p+1]))<<16)|(std::uint32_t(static_cast<unsigned char>(b[p+2]))<<8)|static_cast<unsigned char>(b[p+3]);};
 const auto crc=[](std::string_view b){std::uint32_t v=~0u;for(unsigned char c:b){v^=c;for(int i=0;i<8;++i)v=(v>>1)^(0xedb88320u&(0u-(v&1u)));}return ~v;};
 std::size_t p=8;std::string_view data;
 for(auto kind:{"IHDR","IDAT","IEND"}) {
  if(s.size()-p<12)return false;
  const auto len=be(s,p);if(len>s.size()-p-12||s.substr(p+4,4)!=kind)return false;
  if(crc(s.substr(p+4,len+4))!=be(s,p+8+len))return false;
  auto chunk=s.substr(p+8,len);
  if(std::string_view(kind)=="IHDR") {if(len!=13||be(chunk,0)!=w||be(chunk,4)!=h||chunk.substr(8)!=std::string_view("\x08\x06\0\0\0",5))return false;}
  else if(std::string_view(kind)=="IDAT")data=chunk;
  else if(len)return false;
  p+=len+12;
 }
 if(p!=s.size()||data.size()<11||data.substr(0,2)!=std::string_view("\x78\x01",2))return false;
 const std::size_t expected=(std::size_t(w)*4+1)*h,row=std::size_t(w)*4+1;
 std::size_t pos=2,total=0;std::uint32_t a=1,b=0;bool last=false;
 while(!last) {
  if(data.size()-pos<9)return false;
  const auto flag=static_cast<unsigned char>(data[pos++]);if(flag>1)return false;last=flag==1;
  unsigned n=static_cast<unsigned char>(data[pos])|(unsigned(static_cast<unsigned char>(data[pos+1]))<<8);
  unsigned nn=static_cast<unsigned char>(data[pos+2])|(unsigned(static_cast<unsigned char>(data[pos+3]))<<8);pos+=4;
  if((n^nn)!=65535||!n||n>data.size()-pos-4||n>expected-total||(!last&&n!=65535))return false;
  for(unsigned i=0;i<n;++i){auto c=static_cast<unsigned char>(data[pos+i]);if((total+i)%row==0&&c!=0)return false;a=(a+c)%65521;b=(b+a)%65521;}
  total+=n;pos+=n;
 }
 return total==expected&&pos+4==data.size()&&be(data,pos)==((b<<16)|a);
}
struct Result {int code;std::string detail;};
Result result(const Report& r) {
 Result best{0,{}};
 if(r.request.command==Command::capture && r.request.backend.empty()) best={11,"NOT_IMPLEMENTED"};
 else if((r.request.command!=Command::inspect && r.request.backend!="native-html-ltr" && r.request.backend!="native-b0-source") || (!r.request.backend.empty() && r.stages[5].status!="passed") || std::any_of(r.stages.begin(),r.stages.begin()+5,[](const Stage& s){return s.status!="passed";}) || r.stages[9].status!="passed") best={14,"INTERNAL_FAILURE"};
 // Incomplete inspection is expected on a recorded failure, not a second error.
 if(!r.errors.empty()) best={0,{}};
 for(const auto& e:r.errors) if(rank(e.code)<rank(best.code)) best={e.code,e.detail_code};
 if(r.request.command==Command::capture && r.request.backend.empty() && rank(11)<rank(best.code)) best={11,"NOT_IMPLEMENTED"};
 return best;
}
}
std::string requested_scope(const Request& r) {return r.backend=="native-b0-source"?"native_b0_source_capture":r.backend=="native-html-ltr"?"native_profile_capture":r.command==Command::capture?"visual_capture":"contract_inspection";}
void add_error(Report& r,Error error) {if(std::find(r.errors.begin(),r.errors.end(),error)==r.errors.end()) r.errors.push_back(std::move(error));}
int exit_code(const Report& r) {return result(r).code;}
std::string primary_error(const Report& r) {return result(r).detail;}
std::string overall_status(const Report& r) {
 switch(exit_code(r)) {case 0:return "passed";case 10:return "blocked";case 11:return "not_implemented";case 12:return "cancelled";default:return "failed";}
}
bool valid_report(const Report& r) {
 if(!hex(r.run_id,32) || (r.request.command!=Command::inspect && r.request.command!=Command::capture)) return false;
 const bool b0=r.request.backend=="native-b0-source";
 const bool native=r.request.backend=="native-html-ltr"||b0;
 if(!r.request.backend.empty()&&!native) return false;
 if(native && (r.request.command!=Command::capture||(b0?r.request.profile!=0:(r.request.profile!=1&&r.request.profile!=2)))) return false;
 if((b0&&r.native)||(!b0&&r.b0))return false;
 if(!native && (r.native||r.b0||!r.png_bytes.empty())) return false;
 if(r.native) {
  const auto& n=*r.native;
  if(n.profile!=r.request.profile || !hex(n.regular_sha256,64)||!hex(n.bold_sha256,64))return false;
  if(n.runtime_version.size()>64||n.runtime_version.find_first_not_of("0123456789.-")!=std::string::npos)return false;
  if(n.public_status< -14||n.public_status>0)return false;
 }
 if(native && !b0 && r.stages[5].status=="passed") {
  if(!r.errors.empty()||std::any_of(r.stages.begin(),r.stages.begin()+5,[](const Stage& x){return x.status!="passed";}))return false;
  if(!r.native||r.png_bytes.empty())return false;
  const auto& n=*r.native;const auto& v=r.request.viewport;
  if(n.public_status!=0||!n.abi_version||n.runtime_version.empty()||!n.sequence||n.width!=v.pixel_width||n.height!=v.pixel_height||n.stride!=n.width*4||(v.scale_quarters!=4&&v.scale_quarters!=5&&v.scale_quarters!=6&&v.scale_quarters!=8)||n.width>2048||n.height>2048||n.limitations!=(n.profile==1?3u:15u))return false;
 }
 if(r.b0) {
  const auto& n=*r.b0;
  if(!hex(n.regular_sha256,64)||!hex(n.bold_sha256,64)||!n.abi_version||n.source_version!=1||n.runtime_version.empty()||n.runtime_version.size()>64||n.runtime_version.find_first_not_of("0123456789.-")!=std::string::npos)return false;
  if(n.public_status&&(*n.public_status< -14||*n.public_status>0))return false;
  if(n.diagnostic) {const auto& d=*n.diagnostic;
   if(!n.public_status||d.status!=*n.public_status||d.stage>9||d.reason>7)return false;
   for(auto i:{d.node_ordinal,d.command_index,d.source_byte_offset})if(i&&*i==UINT64_MAX)return false;
  }
 }
 if(b0&&r.stages[5].status=="passed") {
  if(!r.b0||r.png_bytes.empty()||!r.errors.empty()||std::any_of(r.stages.begin(),r.stages.begin()+5,[](const Stage& x){return x.status!="passed";}))return false;
  const auto& n=*r.b0;const auto& v=r.request.viewport;
  if(!valid_b0_png(r.png_bytes,n.width,n.height)||n.public_status!=0||n.sequence!=1||n.width!=v.pixel_width||n.height!=v.pixel_height||n.stride!=n.width*4||(v.scale_quarters!=4&&v.scale_quarters!=5&&v.scale_quarters!=6&&v.scale_quarters!=8)||n.width>8192||n.height>8192||(n.capabilities&7)!=7)return false;
 }
 if(!r.png_bytes.empty() && (!native||r.stages[5].status!="passed"))return false;
 const auto& v=r.request.viewport;
 if(v.width<1||v.width>16384||v.height<1||v.height>16384||!(v.scale_quarters==4||v.scale_quarters==5||v.scale_quarters==6||v.scale_quarters==8)) return false;
 if(v.pixel_width!=(v.width*v.scale_quarters+2)/4||v.pixel_height!=(v.height*v.scale_quarters+2)/4||v.pixel_width>32768||v.pixel_height>32768) return false;
 if((r.input_sha256&&!hex(*r.input_sha256,64))||(r.manifest_sha256&&!hex(*r.manifest_sha256,64))||(r.input_size&&*r.input_size>2097152)) return false;
 if(r.input_sha256.has_value()!=r.input_size.has_value()) return false;
 if(exit_code(r)==0 && (!r.input_sha256||!r.input_size||!r.manifest_sha256)) return false;
 if(r.host_inspection_wall_ms&&(!std::isfinite(*r.host_inspection_wall_ms)||*r.host_inspection_wall_ms<0)) return false;
 for(std::size_t i=0;i<r.stages.size();++i) if(r.stages[i].name!=stage_names[i]||!contains(statuses,r.stages[i].status)||!contains(reasons,r.stages[i].reason_code)) return false;
 if(r.stages[0].status!="passed"||r.stages[1].status!="passed") return false;
 if(r.stages[9].status!="passed" && !(r.stages[9].status=="cancelled" && r.stages[9].reason_code=="CANCELLED" && std::any_of(r.errors.begin(),r.errors.end(),[](const Error& e){return e.code==12;}))) return false;
 for(std::size_t i=5;i<9;++i) if(!(native&&i==5) && r.stages[i].status!="not_run" && !(i==5 && r.request.command==Command::capture && r.stages[i].status=="not_implemented" && r.stages[i].reason_code=="NOT_IMPLEMENTED")) return false;
 if(r.request.command==Command::capture && !native) {
  if(r.input_sha256||r.manifest_sha256||r.input_size) return false;
  for(std::size_t i=2;i<5;++i) if(r.stages[i].status!="not_run") return false;
 }
 if(!native)for(const auto& s:r.stages)if(s.reason_code.starts_with("NATIVE_"))return false;
 for(std::size_t i=0;i<r.errors.size();++i) {
  const auto& e=r.errors[i];
  if(!native&&e.detail_code.starts_with("NATIVE_"))return false;
  if(e.code==0||rank(e.code)==priority.size()||!contains(stage_names,e.stage)||!contains(reasons,e.detail_code)||(e.resource_label&&!label(*e.resource_label))) return false;
  if(std::find(r.errors.begin(),r.errors.begin()+static_cast<std::ptrdiff_t>(i),e)!=r.errors.begin()+static_cast<std::ptrdiff_t>(i)) return false;
 }
 return true;
}
std::string serialize_report(const Report& r) {
 if(!valid_report(r)) throw std::invalid_argument("INVALID_REPORT");
 std::ostringstream o; o.imbue(std::locale::classic()); o<<std::setprecision(17);
 o<<"{\n  \"schema_version\":\"aether.visual-compare.report/1\",\n  \"tool\":{\"name\":\"aether_visual_compare\",\"implementation\":\"contract-only\",\"version\":\"0.1.0-contract\"},\n  \"run_id\":"<<quote(r.run_id)<<",\n  \"requested_scope\":"<<quote(requested_scope(r.request))<<",\n  \"mode\":\"strict\",\n  \"input\":{\"label\":\"input.html\",\"sha256\":"<<nullable(r.input_sha256)<<",\"size_bytes\":";
 if(r.input_size)o<<*r.input_size;else o<<"null";
 const auto& v=r.request.viewport;
 o<<",\"manifest_sha256\":"<<nullable(r.manifest_sha256)<<"},\n  \"viewport\":{\"css_width\":"<<v.width<<",\"css_height\":"<<v.height<<",\"scale\":"<<v.scale_quarters/4.0<<",\"requested_pixel_width\":"<<v.pixel_width<<",\"requested_pixel_height\":"<<v.pixel_height<<",\"effective\":null},\n  \"stages\":[";
 for(std::size_t i=0;i<r.stages.size();++i) {const auto& s=r.stages[i];if(i)o<<',';o<<"{\"name\":"<<quote(s.name)<<",\"status\":"<<quote(s.status)<<",\"reason_code\":"<<quote(s.reason_code)<<'}';}
 constexpr auto engine="{\"implementation_status\":\"not_implemented\",\"runtime_version\":null,\"capture_status\":\"not_run\",\"content_status\":\"not_evaluated\",\"metrics\":null}";
 o<<"],\n  \"engines\":{\"aether\":"<<engine<<",\"webview2\":"<<engine<<"},\n  \"analysis_limits\":{\"references_complete\":\"not_evaluated\",\"resource_decode\":\"not_implemented\",\"font_availability\":\"not_evaluated\",\"filesystem_race_hardening\":\"not_implemented\"},\n  \"comparison\":{\"status\":\"not_run\",\"metrics\":null},\n  \"coverage\":{\"status\":\"not_evaluated\",\"expected_cases\":null,\"evaluated_cases\":null},\n  \"timings\":{\"host_inspection_wall_ms\":";
 if(r.host_inspection_wall_ms)o<<*r.host_inspection_wall_ms;else o<<"null";
 o<<",\"clock\":\"steady_clock\"},\n  \"errors\":[";
 for(std::size_t i=0;i<r.errors.size();++i) {const auto& e=r.errors[i];if(i)o<<',';o<<"{\"code\":"<<e.code<<",\"stage\":"<<quote(e.stage)<<",\"resource_label\":"<<nullable(e.resource_label)<<",\"detail_code\":"<<quote(e.detail_code)<<'}';}
 const auto primary=primary_error(r);
 o<<"],\n  \"overall\":{\"status\":"<<quote(overall_status(r))<<",\"primary_error\":"<<(primary.empty()?"null":quote(primary))<<",\"exit_code\":"<<exit_code(r)<<"},\n  \"artifacts\":[],\n  \"commit\":{\"state\":\"requires_marker\",\"marker\":\"manifest.json\"}\n}\n";
 auto text=o.str();
 if(r.request.backend=="native-html-ltr") {
  auto replace=[&](std::string_view a,std::string_view b){auto pos=text.find(a);if(pos!=std::string::npos)text.replace(pos,a.size(),b);};
  replace("aether.visual-compare.report/1","aether.visual-compare.report/2");
  replace("\"implementation\":\"contract-only\"","\"implementation\":\"native-html-ltr\"");
  replace("\"version\":\"0.1.0-contract\"","\"version\":\"0.2.0-native-profile\"");
  std::ostringstream n;n.imbue(std::locale::classic());n<<",\n  \"native_capture\":{\"profile\":"<<r.request.profile<<",\"metadata\":";
  if(r.native){const auto& x=*r.native;n<<"{\"profile\":"<<x.profile<<",\"limitations\":"<<x.limitations<<",\"abi_version\":"<<x.abi_version<<",\"runtime_version\":"<<quote(x.runtime_version)<<",\"public_status\":"<<x.public_status<<",\"width\":"<<x.width<<",\"height\":"<<x.height<<",\"stride\":"<<x.stride<<",\"sequence\":"<<x.sequence<<",\"capabilities\":"<<x.capabilities<<",\"regular_sha256\":"<<quote(x.regular_sha256)<<",\"bold_sha256\":"<<quote(x.bold_sha256)<<"}";}else n<<"null";
  n<<",\"css_complete\":false,\"typography_complete\":false,\"interactive\":false,\"accessibility_evaluated\":false}";
  text.insert(text.size()-3,n.str());
  if(r.native)replace("\"aether\":"+std::string(engine),"\"aether\":{\"implementation_status\":\"available\",\"runtime_version\":"+quote(r.native->runtime_version)+",\"capture_status\":"+quote(r.stages[5].status)+",\"content_status\":"+quote(r.stages[5].status=="passed"?"native_profile_only":"not_evaluated")+",\"metrics\":null}");
  else if(r.stages[5].status!="not_implemented")replace("\"aether\":"+std::string(engine),"\"aether\":{\"implementation_status\":\"not_evaluated\",\"runtime_version\":null,\"capture_status\":"+quote(r.stages[5].status)+",\"content_status\":\"not_evaluated\",\"metrics\":null}");
  if(r.stages[5].status=="passed") {
   replace("\"effective\":null","\"effective\":{\"width\":"+std::to_string(v.width)+",\"height\":"+std::to_string(v.height)+"}");
   replace("\"artifacts\":[]","\"artifacts\":[{\"name\":\"aether.png\",\"size_bytes\":"+std::to_string(r.png_bytes.size())+",\"sha256\":"+quote(sha256(r.png_bytes))+"}]");
  }
 }
 if(r.request.backend=="native-b0-source") {
  auto replace=[&](std::string_view a,const std::string& b){auto pos=text.find(a);if(pos!=std::string::npos)text.replace(pos,a.size(),b);};
  replace("aether.visual-compare.report/1","aether.visual-compare.report/3");
  replace("\"implementation\":\"contract-only\"","\"implementation\":\"native-b0-source\"");
  replace("\"version\":\"0.1.0-contract\"","\"version\":\"0.3.0-b0-source\"");
  std::ostringstream n;n.imbue(std::locale::classic());n<<",\n  \"b0_source_capture\":{\"metadata\":";
  if(r.b0){const auto& x=*r.b0;
   n<<"{\"abi_version\":"<<x.abi_version<<",\"source_version\":"<<x.source_version<<",\"runtime_version\":"<<quote(x.runtime_version)<<",\"public_status\":";
   if(x.public_status)n<<*x.public_status;else n<<"null";
   n<<",\"diagnostic\":";
   if(x.diagnostic){const auto& d=*x.diagnostic;n<<"{\"status\":"<<d.status<<",\"stage\":"<<d.stage<<",\"reason\":"<<d.reason;
    const auto index=[&](const char* key,const std::optional<std::uint64_t>& v){n<<",\""<<key<<"\":";if(v)n<<*v;else n<<"null";};
    index("node_ordinal",d.node_ordinal);index("command_index",d.command_index);index("source_byte_offset",d.source_byte_offset);n<<"}";
   }else n<<"null";
   n<<",\"width\":"<<x.width<<",\"height\":"<<x.height<<",\"stride\":"<<x.stride<<",\"sequence\":"<<x.sequence<<",\"capabilities\":"<<x.capabilities<<",\"regular_sha256\":"<<quote(x.regular_sha256)<<",\"bold_sha256\":"<<quote(x.bold_sha256)<<"}";
  }else n<<"null";
  n<<",\"css_complete\":false,\"typography_complete\":false,\"interactive\":false,\"accessibility_evaluated\":false}";text.insert(text.size()-3,n.str());
  if(r.b0)replace("\"aether\":"+std::string(engine),"\"aether\":{\"implementation_status\":\"available\",\"runtime_version\":"+quote(r.b0->runtime_version)+",\"capture_status\":"+quote(r.stages[5].status)+",\"content_status\":"+quote(r.stages[5].status=="passed"?"b0_source_subset_only":"not_evaluated")+",\"metrics\":null}");
  else if(r.stages[5].status!="not_implemented")replace("\"aether\":"+std::string(engine),"\"aether\":{\"implementation_status\":\"not_evaluated\",\"runtime_version\":null,\"capture_status\":"+quote(r.stages[5].status)+",\"content_status\":\"not_evaluated\",\"metrics\":null}");
  if(r.stages[5].status=="passed") {
   replace("\"effective\":null","\"effective\":{\"width\":"+std::to_string(v.width)+",\"height\":"+std::to_string(v.height)+"}");
   replace("\"artifacts\":[]","\"artifacts\":[{\"name\":\"aether.png\",\"size_bytes\":"+std::to_string(r.png_bytes.size())+",\"sha256\":"+quote(sha256(r.png_bytes))+"}]");
  }
 }
 return text;
}
std::string serialize_log(const Report& r) {
 if(!valid_report(r)) throw std::invalid_argument("INVALID_REPORT");
 std::ostringstream o; o.imbue(std::locale::classic());
 o<<"aether_visual_compare 0.1.0-contract (contract-only)\nrun_id="<<r.run_id<<"\nrequested_scope="<<requested_scope(r.request)<<"\nmode=strict\ninput.label=input.html\ninput.sha256="<<(r.input_sha256?*r.input_sha256:"unavailable")<<"\ninput.size_bytes="<<(r.input_size?std::to_string(*r.input_size):"unavailable")<<"\ninput.manifest_sha256="<<(r.manifest_sha256?*r.manifest_sha256:"unavailable")<<"\nviewport.css="<<r.request.viewport.width<<'x'<<r.request.viewport.height<<"\nviewport.scale="<<r.request.viewport.scale_quarters/4.0<<"\nviewport.requested_pixels="<<r.request.viewport.pixel_width<<'x'<<r.request.viewport.pixel_height<<"\nviewport.effective=unavailable\n";
 for(const auto& s:r.stages)o<<"stage."<<s.name<<'='<<s.status<<" reason="<<s.reason_code<<'\n';
 o<<"aether.implementation=not_implemented; capture=not_run; content=not_evaluated; runtime_version=unavailable; metrics=unavailable\nwebview2.implementation=not_implemented; capture=not_run; content=not_evaluated; runtime_version=unavailable; metrics=unavailable\nreferences_complete=not_evaluated\nresource_decode=not_implemented\nfont_availability=not_evaluated\nfilesystem_race_hardening=not_implemented\ncomparison=not_run; metrics=unavailable\ncoverage=not_evaluated; expected_cases=unavailable; evaluated_cases=unavailable\nhost_inspection_wall_ms=";
 if(r.host_inspection_wall_ms)o<<std::setprecision(17)<<*r.host_inspection_wall_ms;else o<<"unavailable";
 o<<"\nclock=steady_clock\n";
 for(const auto& e:r.errors)o<<"error="<<e.code<<" stage="<<e.stage<<" resource="<<(e.resource_label?*e.resource_label:"unavailable")<<" detail="<<e.detail_code<<'\n';
 o<<"overall="<<overall_status(r)<<" primary_error="<<(primary_error(r).empty()?"none":primary_error(r))<<" exit_code="<<exit_code(r)<<"\nartifacts=none\ncommit=requires_marker; marker=manifest.json\nThis report is a candidate until the complete marker and both report hashes are verified.\n";
 auto text=o.str();
 if(r.request.backend=="native-html-ltr") {
  text.replace(0,text.find('\n'),"aether_visual_compare 0.2.0-native-profile (native-html-ltr)");
  auto replace=[&](std::string_view a,const std::string& b){auto pos=text.find(a);if(pos!=std::string::npos)text.replace(pos,a.size(),b);};
  if(r.native)replace("aether.implementation=not_implemented; capture=not_run; content=not_evaluated; runtime_version=unavailable; metrics=unavailable","aether.implementation=available; capture="+r.stages[5].status+"; content="+(r.stages[5].status=="passed"?"native_profile_only":"not_evaluated")+"; runtime_version="+r.native->runtime_version+"; metrics=unavailable");
  else if(r.stages[5].status!="not_implemented")replace("aether.implementation=not_implemented; capture=not_run; content=not_evaluated; runtime_version=unavailable; metrics=unavailable","aether.implementation=not_evaluated; capture="+r.stages[5].status+"; content=not_evaluated; runtime_version=unavailable; metrics=unavailable");
  if(r.stages[5].status=="passed") {
   replace("viewport.effective=unavailable","viewport.effective="+std::to_string(r.native->width)+"x"+std::to_string(r.native->height));
   replace("artifacts=none","artifacts=aether.png");
  }
  text+="native.profile="+std::to_string(r.request.profile)+"; css_complete=false; typography_complete=false; interactive=false; accessibility_evaluated=false\n";
  if(r.native){const auto& n=*r.native;text+="native.public_status="+std::to_string(n.public_status)+"; abi="+std::to_string(n.abi_version)+"; runtime="+n.runtime_version+"; limitations="+std::to_string(n.limitations)+"\n";}
  if(!r.png_bytes.empty())text+="native.artifact=aether.png; size="+std::to_string(r.png_bytes.size())+"; sha256="+sha256(r.png_bytes)+"\n";
 }
 if(r.request.backend=="native-b0-source") {
  text.replace(0,text.find('\n'),"aether_visual_compare 0.3.0-b0-source (native-b0-source)");
  auto replace=[&](std::string_view a,const std::string& b){auto pos=text.find(a);if(pos!=std::string::npos)text.replace(pos,a.size(),b);};
  replace("aether.implementation=not_implemented; capture=not_run; content=not_evaluated; runtime_version=unavailable; metrics=unavailable","aether.implementation="+std::string(r.b0?"available":r.stages[5].status=="not_implemented"?"not_implemented":"not_evaluated")+"; capture="+r.stages[5].status+"; content="+(r.stages[5].status=="passed"?"b0_source_subset_only":"not_evaluated")+"; runtime_version="+(r.b0?r.b0->runtime_version:"unavailable")+"; metrics=unavailable");
  if(r.stages[5].status=="passed") {replace("viewport.effective=unavailable","viewport.effective="+std::to_string(r.b0->width)+"x"+std::to_string(r.b0->height));replace("artifacts=none","artifacts=aether.png");}
  text+="b0.source_version=1; css_complete=false; typography_complete=false; interactive=false; accessibility_evaluated=false\n";
  if(r.b0){const auto& n=*r.b0;text+="b0.public_status="+(n.public_status?std::to_string(*n.public_status):"unavailable")+"; abi="+std::to_string(n.abi_version)+"; capabilities="+std::to_string(n.capabilities)+"\n";}
  if(!r.png_bytes.empty())text+="b0.artifact=aether.png; size="+std::to_string(r.png_bytes.size())+"; sha256="+sha256(r.png_bytes)+"\n";
 }
 return text;
}
}

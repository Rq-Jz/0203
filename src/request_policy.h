#pragma once
#include "httplib.h"
#include "util.h"
#include <cctype>
namespace qq {
inline bool is_loopback_ipv4(const std::string& ip) {
 int octet=0,digits=0,value=0;
 for(char ch:ip){
  if(ch>='0'&&ch<='9'){value=value*10+ch-'0';if(++digits>3||value>255)return false;}
  else if(ch=='.'){if(!digits||octet==0&&value!=127)return false;++octet;if(octet>3)return false;digits=0;value=0;}
  else return false;
 }
 return digits>0&&octet==3&&value>=0;
}
inline bool valid_port_suffix(const std::string& s) {
 if(s.empty())return true;if(s[0]!=':')return false;
 if(s.size()==1)return false;unsigned port=0;
 for(size_t i=1;i<s.size();++i){if(!std::isdigit((unsigned char)s[i]))return false;port=port*10+(s[i]-'0');if(port>65535)return false;}
 return port>0;
}
inline bool is_loopback_host_value(const std::string& raw) {
 if(raw.empty()||raw.find(',')!=std::string::npos||raw.find('@')!=std::string::npos)return false;
 std::string h=to_lower(raw);
 if(h.empty())return false;
 if(h[0]=='['){size_t e=h.find(']');if(e==std::string::npos||!valid_port_suffix(h.substr(e+1)))return false;return h.substr(0,e+1)=="[::1]";}
 size_t c=h.find(':');std::string name=h.substr(0,c);if(c!=std::string::npos&&!valid_port_suffix(h.substr(c)))return false;
 if(!name.empty()&&name.back()=='.')name.pop_back();
 if(name=="localhost")return true;
 return is_loopback_ipv4(name);
}
inline bool is_local_client(const httplib::Request& r) {
 const auto& a=r.remote_addr;
 if(a.empty())return false;
 return is_loopback_ipv4(a)||a=="::1"||starts_with(a,"::ffff:127.")||
        a==r.local_addr||starts_with(a,"::ffff:")&&a.substr(7)==r.local_addr;
}
inline bool host_headers_valid(const httplib::Request& r){
 auto range=r.headers.equal_range("Host");
 if(std::distance(range.first,range.second)!=1)return false;
 return is_loopback_host_value(range.first->second);
}
inline bool loopback_request(const httplib::Request& r){return is_local_client(r)&&host_headers_valid(r);}
// This server accepts origin-form targets only; query values may contain URLs.
inline bool valid_request_target(const httplib::Request& r){
 return !r.target.empty()&&r.target[0]=='/'&&r.target.rfind("//",0)!=0;
}
inline bool has_upgrade_request(const httplib::Request& r){
 return r.has_header("Upgrade")||httplib::detail::has_header_token(r.headers,"Connection","upgrade");
}
inline bool allow_api_write(const httplib::Request& r){
 if(!loopback_request(r)||r.get_header_value("X-QianQie")!="1")return false;
 if(!valid_request_target(r))return false;
 if(r.has_header("X-HTTP-Method-Override")||r.has_header("X-HTTP-Method"))return false;
 if(has_upgrade_request(r))return false;
 return true;
}
inline bool allow_api_read(const httplib::Request& r){
 if(has_upgrade_request(r))return false;
 if(!valid_request_target(r))return false;
 return !is_local_client(r)||host_headers_valid(r);
}
}

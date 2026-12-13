#include "../src/llm.h"
#include "../src/http_client.h"
#include <cstdio>
using nlohmann::json;
static json response;
static int failures=0;
static void check(bool ok,const char* name){std::printf("%s %s\n",ok?"PASS":"FAIL",name);if(!ok)++failures;}
namespace qq {
HttpResponse http_post_json(const std::string&,const std::string& body,int,const std::map<std::string,std::string>&){
    check(json::parse(body).value("max_tokens",0)==7,"request output cap applied");
    HttpResponse r;r.status=200;r.body=response.dump();return r;
}
bool http_post_json_stream(const std::string&,const std::string& body,int,const std::map<std::string,std::string>&,
 const std::function<bool(const char*,size_t)>& callback,std::string&,std::string&){
    auto request=json::parse(body);
    check(request["stream_options"].value("include_usage",false),"stream requests usage");
    std::string frame="data: "+response.dump()+"\n\n";
    return callback(frame.data(),frame.size());
}
}
int main(){
    qq::Llm model;model.configure("unused","fake","fake",1,0,7);
    std::string err;qq::LlmUsage usage;
    response={{"choices",json::array({{{"message",{{"content",""}}}}})},{"usage",{{"prompt_tokens",5},{"completion_tokens",3}}}};
    check(model.chat(json::array(),false,err,&usage).empty() && usage.reported && usage.completion_tokens==3,"empty content preserves server usage");
    response={{"choices",json::array()},{"usage",{{"prompt_tokens",5}}}};
    model.chat_stream(json::array(),[](const std::string&){return true;},err,&usage);
    check(!usage.reported,"partial streaming usage is not trusted for refund");
    response["usage"]={{"prompt_tokens",5},{"completion_tokens",-3}};
    model.chat_stream(json::array(),[](const std::string&){return true;},err,&usage);
    check(!usage.reported,"negative usage is rejected");
    response["usage"]={{"prompt_tokens",5},{"completion_tokens",2}};
    model.chat_stream(json::array(),[](const std::string&){return true;},err,&usage);
    check(usage.reported && usage.prompt_tokens==5 && usage.completion_tokens==2,"complete streaming usage accepted");
    response={{"choices",json::array({{{"message",{{"content","<think>internal reasoning</think>\n{\"ok\":true}"}}}}})},{"usage",{{"prompt_tokens",5},{"completion_tokens",4}}}};
    check(model.chat(json::array(),true,err,&usage)=="{\"ok\":true}","think tags stripped from chat output");
    return failures?1:0;
}

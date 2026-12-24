#pragma once
#include "core.hpp"
#include <curl/curl.h>

namespace dl::http {
inline size_t append(char* data,size_t n,size_t size,void* ptr){
    auto& bytes=*static_cast<string*>(ptr);
    if(bytes.size()+n*size>5000000)return 0;
    try{bytes.append(data,n*size);}catch(...){return 0;}
    return n*size;
}
// Both the single-request and multiplexed clients share timeouts, response
// size limits and compression. Do not follow redirects with credentials.
inline void configure(CURL* h,const string& endpoint,curl_slist* headers,long timeout,string& out){
    static const string agent=string("DeckLens/")+version;
    curl_easy_setopt(h,CURLOPT_URL,endpoint.c_str());
    curl_easy_setopt(h,CURLOPT_HTTPHEADER,headers);
    curl_easy_setopt(h,CURLOPT_USERAGENT,agent.c_str());
    curl_easy_setopt(h,CURLOPT_NOSIGNAL,1L);
    curl_easy_setopt(h,CURLOPT_CONNECTTIMEOUT_MS,min(3500L,timeout));
    curl_easy_setopt(h,CURLOPT_TIMEOUT_MS,timeout);
    curl_easy_setopt(h,CURLOPT_ACCEPT_ENCODING,"");
    curl_easy_setopt(h,CURLOPT_WRITEFUNCTION,append);
    curl_easy_setopt(h,CURLOPT_WRITEDATA,&out);
}
}

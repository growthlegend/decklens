#include "http.hpp"

namespace dl {
// One connection pool per event loop. Easy handles, paths, response bodies and
// authorization headers live only for this batch. No redirects with credentials.
void gameBatch(const string& key,const vector<string>& paths,double until,
               const OnReply& accept,bool trace,PriorityRequest* urgent){
    if(key.empty()||key.find_first_of("\r\n")!=string::npos)throw Error("Проверь ключ Clash Royale.");
    using Pool=std::unique_ptr<CURLM,decltype(&curl_multi_cleanup)>;
    thread_local Pool pool(curl_multi_init(),curl_multi_cleanup);
    if(!pool)throw Error("Нет HTTP-клиента.");
    auto require=[](CURLMcode code){
        if(code!=CURLM_OK)throw Error(string("Ошибка соединения с API — ")+curl_multi_strerror(code));
    };
    require(curl_multi_setopt(pool.get(),CURLMOPT_MAX_HOST_CONNECTIONS,long(rosterWidth)));
    require(curl_multi_setopt(pool.get(),CURLMOPT_PIPELINING,long(CURLPIPE_MULTIPLEX)));
    std::unique_ptr<curl_slist,decltype(&curl_slist_free_all)> headers(
        curl_slist_append(nullptr,("Authorization: Bearer "+key).c_str()),curl_slist_free_all);
    if(!headers)throw std::bad_alloc();
    struct Transfer{
        CURLM* owner=nullptr;
        CURL* h=nullptr;
        double start=0;
        size_t index=0;
        string body;
        ~Transfer(){
            if(owner)curl_multi_remove_handle(owner,h);
            if(h)curl_easy_cleanup(h);
        }
    };
    map<CURL*,std::unique_ptr<Transfer>> active;
    size_t index=0;
    double next=0;
    bool cancelled=false,historyStarted=false;
    const auto historyIndex=paths.size();
    auto wantLog=[&]{return urgent&&!urgent->path.empty()&&!historyStarted;};
    auto pending=[&]{return !cancelled&&index<paths.size();};
    auto allowLateRosters=[&]{return historyStarted&&urgent->allowPartial;};
    auto start=[&](size_t i,const string& path,double end){
        auto job=std::make_unique<Transfer>();
        auto* h=job->h=curl_easy_init();
        if(!h)throw Error("Нет HTTP-клиента.");
        job->index=i;
        string endpoint="https://api.clashroyale.com/v1"+path;
        long ms=long((end-now())*1000);
        if(ms<1)throw Miss("Время поиска истекло.");
        http::configure(h,endpoint,headers.get(),ms,job->body);
        require(curl_multi_add_handle(pool.get(),h));
        job->owner=pool.get();
        job->start=now();
        active.emplace(h,std::move(job));
    };
    while(pending()||wantLog()||!active.empty()){
        if(stop)throw Error("Остановлено.");
        // The match just released a connection. Schedule its log ahead of any
        // new rosters. Both stages still share the original absolute deadline.
        if(wantLog()){
            start(historyIndex,urgent->path,urgent->deadline);
            historyStarted=true;
        }
        double end=historyStarted?urgent->deadline:until;
        if(now()>=end)throw Miss("Время поиска истекло.");
        if(pending()&&now()>=until){
            if(!allowLateRosters())throw Miss("Время проверки составов истекло.");
            cancelled=true;
        }
        // Launch a first wave immediately. Only subsequent roster probes
        // are paced. A completed response is never held by this limiter.
        while(pending()&&active.size()<rosterWidth&&(index<rosterWidth||now()>=next)){
            start(index,paths[index],until);
            if(++index>=rosterWidth)next=now()+rosterSpacing;
        }
        int running=0,remaining=0;
        require(curl_multi_perform(pool.get(),&running));
        optional<string> historyBody;
        while(auto* msg=curl_multi_info_read(pool.get(),&remaining)){
            if(msg->msg!=CURLMSG_DONE)continue;
            CURL* h=msg->easy_handle;
            auto& job=*active.at(h);
            bool log=job.index==historyIndex;
            auto& path=log?urgent->path:paths[job.index];
            if(msg->data.result==CURLE_OPERATION_TIMEDOUT||now()>=(log?urgent->deadline:until)){
                if(!log&&allowLateRosters()&&msg->data.result==CURLE_OPERATION_TIMEDOUT){
                    active.erase(h);
                    continue;
                }
                if(log||!allowLateRosters())throw Miss("Ответ API не успел прийти за отведённое время.");
            }
            if(msg->data.result!=CURLE_OK)
                throw Error(string("Clash Royale — ")+curl_easy_strerror(msg->data.result));
            long status=0;curl_easy_getinfo(h,CURLINFO_RESPONSE_CODE,&status);
            // Some seasons expose only one leaderboard. Explicitly signal a
            // missing board to its reader without losing the other response.
            if(path.starts_with("/locations/")&&(status==400||status==404||status==410)){
                if(trace)cout<<"Рейтинг недоступен · HTTP "<<status<<std::endl;
                accept(job.index,{});
                active.erase(h);
                continue;
            }
            if(urgent&&urgent->allowPartial&&path.ends_with("/members")&&(status==404||status==410)){
                if(trace)cout<<"Клан недоступен · HTTP "<<status<<" · проверка неполная"<<std::endl;
                accept(job.index,{});
                active.erase(h);
                continue;
            }
            if(status==400)throw BadQuery("API отклонил параметры поиска.");
            if(status==404||status==410)throw NotFound("Clash Royale — HTTP "+to_string(status)+".");
            if(status==429)throw Error("Clash Royale — лимит запросов, подожди.");
            if(status==403||status==401)throw Error("Clash Royale — проверь ключ и внешний IP.");
            if(status<200||status>=300)throw Error("Clash Royale — HTTP "+to_string(status)+".");
            if(trace)cout<<(path.ends_with("/battlelog")?"Журнал":path.ends_with("/members")?"Состав":
                            path.starts_with("/locations/")?"Рейтинг":path.starts_with("/players/")?"Профиль":"Клан")
                        <<" · "<<std::lround((now()-job.start)*1000)<<" мс."<<std::endl;
            if(log)historyBody=std::move(job.body);
            else if(accept(job.index,job.body))cancelled=true;
            active.erase(h);
        }
        // Check already delivered rosters for conflicts before rendering. Never
        // wait on a connection that has not replied to publish a tentative hit.
        if(historyBody)urgent->ready(*historyBody);
        if(wantLog())continue;
        if(!pending()&&active.empty())break;
        double wake=min(end,now()+.05);
        if(pending()&&active.size()<rosterWidth)wake=min(wake,next);
        int wait=int(std::ceil((wake-now())*1000));
        if(wait>0)require(curl_multi_poll(pool.get(),nullptr,0,wait,nullptr));
    }
}
}

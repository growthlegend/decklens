#include "sync.hpp"
#include "catalog.hpp"
#include <ctime>

namespace dl {
SyncReport syncPlayers(PlayerStore& store,const Options& options,const SyncFetch& fetch,
                       const std::function<void()>& pace){
    SyncReport report;
    auto canRequest=[&]{return !stop&&report.requests<options.requests;};
    auto request=[&](const string& path){
        store.checkSpace();
        if(report.requests)pace();
        if(stop)throw Error("Остановлено.");
        ++report.requests;
        if(options.trace)cout<<"Синхронизация "<<report.requests<<"/"<<options.requests<<" · "<<path<<std::endl;
        return Json::parse(fetch(path));
    };
    auto record=[&](std::span<const SeenPlayer> rows){
        while(!rows.empty()){
            if(stop)throw Error("Остановлено.");
            auto n=min(rows.size(),PlayerStore::batchSize);
            store.write(rows.first(n));
            report.observations+=n;
            rows=rows.subspan(n);
        }
    };
    auto progress=[&]{
        if(report.requests%25==0)
            cout<<"Запросов — "<<report.requests<<" · обработано строк — "<<report.observations<<std::endl;
    };
    if(options.countries){
        constexpr int day=24*3600;
        if(canRequest()&&store.countriesStale(std::time(nullptr)-7*day)){
            auto data=request("/locations?limit=500"),rows=data["items"];
            if(!rows.is(json_type_array)||rows.size()>500||!data["paging"]["cursors"]["after"].text().empty())
                throw Error("API вернул неполный список стран.");
            set<int64_t> countries;
            for(size_t i=0;i<rows.size();++i){
                auto row=rows.at(i);
                if(row["isCountry"].is(json_type_boolean)&&row["isCountry"].yes())
                    countries.insert(row["id"].number());
            }
            store.listCountries(countries,std::time(nullptr));
        }
        while(canRequest()){
            auto id=store.dueCountry(std::time(nullptr)-day);
            if(!id)break;
            try{
                auto rows=request("/locations/"+to_string(*id)+"/pathoflegend/players?limit=1000")["items"];
                if(!rows.is(json_type_array)||rows.size()>1000)throw Error("Неверный ответ рейтинга страны.");
                auto players=rankedPlayers(rows);
                if(rows.size()&&players.empty())throw Error("Рейтинг не содержит корректных тегов.");
                record(players);
            }catch(const NotFound&){++report.skipped;}
             catch(const BadQuery&){++report.skipped;}
            // Mark only after the final batch is committed. A rate limit,
            // timeout, disk error or interrupt leaves this board pending.
            store.refreshedCountry(*id,std::time(nullptr));
            progress();
        }
        return report;
    }
    auto refresh=[&](Refresh kind,const string& id){
        try{
            if(kind==Refresh::Clan){
                auto group=request("/clans/"+url(id));
                auto name=clean(group["name"].text());
                auto members=group["memberList"];
                if(tag(group["tag"].text())!=id||name.empty()||!members.is(json_type_array)||
                   !group["members"].is(json_type_int)||group["members"].number()!=int64_t(members.size())||
                   !group["paging"]["cursors"]["after"].text().empty())
                    throw Error("Получен неполный или чужой состав "+id);
                record(rosterPlayers({name,id},members));
            }else{
                auto log=request("/players/"+url(id)+"/battlelog");
                if(!log.is(json_type_array))throw Error("Нет журнала игрока "+id);
                record(battlePlayers(log));
                try{
                    auto history=summarize(log,id,options.mode);
                    store.cacheDeck(id,options.mode,history,std::time(nullptr));
                }catch(const Miss&){ /* No compatible 1v1 matches in this log. */ }
            }
        }catch(const NotFound&){
            // A deleted tag must not monopolize the front of the queue.
            ++report.skipped;
        }
        // Only advance after every chunk is durable. A stopped import can be
        // repeated because tag upserts are idempotent.
        store.refreshed(kind,id,std::time(nullptr));
        progress();
    };
    if(canRequest()&&!options.me.empty())refresh(Refresh::Player,tag(options.me));
    if(canRequest()&&!options.clanTag.empty())refresh(Refresh::Clan,tag(options.clanTag));
    if(options.me.empty()&&options.clanTag.empty()&&store.empty()){
        for(auto board:{"/locations/global/pathoflegend/players?limit=1000",
                        "/locations/global/rankings/players?limit=1000"}){
            if(!canRequest())break;
            try{
                auto rows=request(board)["items"];
                if(!rows.is(json_type_array))throw Error("Неверный ответ рейтинга игроков.");
                record(rankedPlayers(rows));
                if(!store.empty())break;
            }catch(const NotFound&){++report.skipped;}
             catch(const BadQuery&){++report.skipped;}
        }
    }
    // Alternate logs and rosters: logs discover other clans, rosters supply
    // current membership. Only known tags are queried, no tag enumeration.
    bool clanFirst=true;
    while(canRequest()){
        auto now=std::time(nullptr);
        auto kind=clanFirst?Refresh::Clan:Refresh::Player;
        auto next=[&]{return store.due(kind,now-(kind==Refresh::Clan?6:24)*3600);};
        auto id=next();
        if(!id){
            kind=clanFirst?Refresh::Player:Refresh::Clan;
            id=next();
        }
        if(!id)break;
        refresh(kind,*id);
        clanFirst=kind!=Refresh::Clan;
    }
    return report;
}
}

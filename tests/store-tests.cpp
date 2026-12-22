#include "scenarios.hpp"
#include "catalog.hpp"
#include <sys/stat.h>
#include <unistd.h>
using namespace scenarios;

struct TempStore {
    fs::path dir;
    uint64_t space=defaultReserve+gibibyte;
    TempStore(){
        char p[]="/tmp/decklens-db-XXXXXX";
        if(!mkdtemp(p))throw Error("mkdtemp");
        dir=p;
    }
    StoreConfig config(){
        return {dir/"local"/"players.sqlite3",defaultReserve,[this](const fs::path&){return space;}};
    }
    ~TempStore(){
        std::error_code ec;
        fs::remove_all(dir,ec);
    }
};
static void storeTests(){
    TempStore tmp;
    auto config=tmp.config();
    tmp.space=defaultReserve;
    raises<LowSpace>([&]{PlayerStore store(config);},"refuse to allocate at reserve");
    check(!fs::exists(config.file),"no empty file at reserve");
    tmp.space+=gibibyte;
    auto q=nova();
    vector<SeenPlayer> batch{{"N o v a","#xyz","North Star","#ST1",144},
                             {"Nova","#ABC","Other","#ST2",150},
                             {"Pilot","#OWN","","",161}};
    {
        PlayerStore store(config);
        store.write(batch);
        auto s=store.stats();
        check(s.players==3&&s.clans==2&&s.bytes>0&&s.reserve==200*gibibyte,"store metrics");
        check(store.find("Nova").size()==2,"distinct tags share a name");
        check(store.hint(q).value().tag=="#XYZ","ignore spacing and case, require exact clan");
        Query solo;solo.name="Pilot";
        check(store.hint(solo).value().tag=="#OWN","clanless player");
        struct stat st{};
        check(stat(config.file.c_str(),&st)==0&&(st.st_mode&077)==0,"private store");
    }
    PlayerStore store(config);
    check(store.hint(q).value().clanTag=="#ST1","persistence across process lifetimes");
    store.write(vector<SeenPlayer>{{"Nova✨","#NEW","North Star","#ST1",170}});
    check(!store.hint(q),"visual namesake prevents shortcut");
    store.write(vector<SeenPlayer>{{"Nova✨","#NEW","Another","#ST3",175}});
    check(store.hint(q).value().tag=="#XYZ","clan change removes old match");
    store.write(vector<SeenPlayer>{{"Renamed","#XYZ","Other","#ST2",180,Source::Profile}});
    store.write(batch);
    check(!store.hint(q)&&store.stats().players==4,"stale roster cannot undo a rename");
    store.write(vector<SeenPlayer>{{"Nova","#XYZ","North Star","#ST1",180,Source::Battle}});
    check(!store.hint(q),"old journal entries cannot override profiles at equal time");
    auto invalid=vector<SeenPlayer>{{"OK","#TAG","Group","#ABC"},{"Bad","../bad","Group","#ABC"}};
    raises<Error>([&]{store.write(invalid);},"bad tag in batch");
    check(store.find("OK").empty(),"bad row rolls back the full batch");
    tmp.space=defaultReserve+1;
    raises<LowSpace>([&]{store.write(batch);},"reserve covers transaction overhead");
    check(store.find("Renamed").size()==1,"existing data is readable at reserve");
    {PlayerStore second(config);check(second.stats().players==4,"reopen below headroom");}
    tmp.space=defaultReserve+gibibyte;
    store.write(vector<SeenPlayer>{{"Renamed","#XYZ","North Star","#ST1",189}});
    check(store.stats().players==4,"writes resume without duplicates");
    auto link=config;
    link.file=tmp.dir/"link.db";
    fs::create_symlink(config.file,link.file);
    raises<Error>([&]{PlayerStore unsafe(link);},"store refuses symlinks");
}
static void liveDatabase(){
    TempStore tmp;
    PlayerStore db(tmp.config());
    PlayerCatalog catalog(db);
    auto q=nova();
    Options o;o.live=true;o.tentative=true;
    vector<string> calls;
    string newName="Nova";
    bool unavailable=false;
    auto fetch=[&](const string& path,double)->string{
        calls.push_back(path);
        if(path=="/clans?name=North%20Star&limit=400")
            return R"({"items":[{"name":"North Star","tag":"#ST1"}]})";
        if(path=="/clans/%23ST1/members")
            return R"({"items":[{"name":"Nova","tag":"#XYZ"},{"name":"Nick","tag":"#DEF"}]})";
        if(path=="/players/%23XYZ"){
            if(unavailable)throw NotFound("profile unavailable");
            auto profile=battle("PvP","Ladder")["team"].at(0);
            profile.put("name",Json::str(newName));
            return profile.dump();
        }
        if(path=="/players/%23XYZ/battlelog")return journal({battle("PvP","Ladder")}).dump();
        throw Error(path);
    };
    auto lookup=[&]{return lookupLive(o,q,{},now()+2,fetch,{},{},nullptr,&catalog);};
    auto first=lookup();
    check(!first.partial&&calls.size()==3,"first request uses ordinary live search");
    catalog.flush();
    check(db.stats().players==3&&db.hint(q).value().tag=="#XYZ","capture the roster and journal opponents");
    calls.clear();
    auto second=lookup();
    check(second.partial&&calls==vector<string>{"/players/%23XYZ","/players/%23XYZ/battlelog"}&&
          second.player.tag=="#XYZ"&&!second.source.empty(),"short path rechecks profile and marks possible namesake");
    o.tentative=false;calls.clear();
    check(!lookup().partial&&calls.size()==3&&calls.front().starts_with("/clans?"),
          "strict mode never substitutes a local hint for a complete search");
    o.tentative=true;calls.clear();unavailable=true;
    check(!lookup().partial&&calls.size()==4,"a missing profile falls back to the current roster");
    calls.clear();unavailable=false;newName="Different";
    check(!lookup().partial&&calls.size()==4,"a stale local entry cannot resolve a name");
    catalog.flush();
    check(!db.hint(q),"a verified profile supersedes the old local name");
    q.name="Pilot";q.names.clear();q.clan="";
    auto solo=[&](const string& path,double)->string{
        if(path=="/players/%23OWN")return R"({"name":"Pilot","tag":"#OWN"})";
        if(path=="/players/%23OWN/battlelog"){
            auto b=battle("PvP","Ladder");
            b["team"].at(0).put("tag",Json::str("#OWN"));
            return journal({b}).dump();
        }
        throw Error("Unexpected clanless lookup "+path);
    };
    auto hit=lookupLive(o,q,{},now()+2,solo,{},{},nullptr,&catalog);
    check(hit.partial&&hit.player.tag=="#OWN","clanless history shortcut without a leaderboard scan");
    tmp.space=defaultReserve;
    catalog.flush();
    check(db.stats().players==3,"low space never breaks the successful lookup");
}

int main(){
    try{
        storeTests();liveDatabase();
        cout<<"Проверки SQLite — "<<checks<<'\n';
    }catch(const std::exception& e){cerr<<e.what()<<'\n';return 1;}
}

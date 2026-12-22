// Opt-in integration test. Use public leaderboard identities and a disposable
// catalog. Do not send notifications or print API tokens, tags or names.
#include "catalog.hpp"
#include "live.hpp"
#include <cstdlib>

namespace {
using namespace dl;
struct Scratch {
    fs::path path;
    Scratch(){
        char dir[]="build/api-test-XXXXXX";
        if(!mkdtemp(dir))throw Error("Не удалось создать временную базу.");
        path=dir;
    }
    ~Scratch(){
        std::error_code ec;
        fs::remove_all(path,ec);
    }
};
void verify(){
    init_network();
    const auto key=Settings::read().key;
    Scratch scratch;
    PlayerStore db({scratch.path/"players.sqlite3"});
    PlayerCatalog catalog(db);
    int requests=0;
    Json saved;
    auto get=[&](const string& path,double until){
        if(++requests>12)throw Error("Исчерпан лимит теста в 12 запросов.");
        string body;
        gameBatch(key,{path},until,[&](size_t,const string& data){body=data;return false;},false);
        if(path.ends_with("/battlelog"))saved=Json::parse(body);
        return body;
    };
    vector<SeenPlayer> players;
    for(auto board:{"/locations/global/pathoflegend/players?limit=20",
                    "/locations/global/rankings/players?limit=20"}){
        auto data=get(board,now()+6);
        if(!data.empty())players=rankedPlayers(Json::parse(data)["items"]);
        if(!players.empty())break;
    }
    auto it=std::find_if(players.begin(),players.end(),[](auto& row){
        return !row.clanTag.empty()&&chars(row.clan).size()>=6&&chars(letters(row.name)).size()>=4;
    });
    if(it==players.end())throw Error("В рейтингах нет подходящего игрока с кланом.");
    const auto& player=*it;
    catalog.observe({player});
    catalog.flush();
    Options options;options.live=true;options.tentative=true;
    Query q;q.name=player.name;q.clan=player.clan;q.manual=true;
    auto search=[&](const char* title,const string& expected,int calls,bool cache,PlayerCatalog* db=nullptr){
        int start=requests;
        double begin=now();
        auto found=lookupLive(options,q,{},begin+9,get,{},{},nullptr,db);
        if(found.player.tag!=expected||found.h.cards.size()!=8||found.partial!=options.tentative||
           (found.cacheAge>=0)!=cache||requests-start!=calls)
            throw Error(string(title)+" — не совпали тег, карты, источник или число запросов.");
        cout<<title<<" · "<<std::lround((now()-begin)*1000)<<" мс · запросов "<<requests-start
            <<" · карт "<<found.h.cards.size()<<" · "<<found.h.mode<<std::endl;
        if(db)db->flush();
    };
    search("Профиль и журнал",player.tag,2,false,&catalog);
    search("Профиль и свежий кэш",player.tag,1,true,&catalog);
    options.tentative=false;
    options.clanTag=player.clanTag;
    search("Указанный клан",player.tag,2,false);
    // Construct the on-screen labels from one real opponent. Fetch the
    // journal again through the normal replay path and check the returned tag.
    const auto log=saved;
    options.clanTag.clear();options.me=player.tag;
    for(size_t i=0;i<log.size();++i){
        auto row=log.at(i);
        if(row["team"].size()!=1||row["opponent"].size()!=1)continue;
        auto p=row["opponent"].at(0);
        if(p["name"].text().empty()||p["tag"].text().empty())continue;
        auto copy=Json::parse(row.dump());
        copy.put("team",row["opponent"]);copy.put("opponent",row["team"]);
        auto one=Json::array();one.push(copy);
        try{summarize(one,p["tag"].text(),"auto");}catch(const Miss&){continue;}
        q.replay=true;q.manual=false;q.name=p["name"].text();q.clan=p["clan"]["name"].text();
        q.names={q.name,q.name,q.name};
        search("Журнал для повтора",p["tag"].text(),1,false);
        cout<<"API проверен · запросов всего "<<requests<<'\n';
        return;
    }
    throw Error("Нет совместимого завершённого боя для проверки повтора.");
}
}
int main(){
    try{verify();}
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}

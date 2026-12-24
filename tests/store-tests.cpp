#include "scenarios.hpp"
#include "catalog.hpp"
#include "sync.hpp"
#include "index.hpp"
#include "badge.hpp"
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
        q.alternatives={"NorthStar","NORTH STAR"};
        check(store.hint(q).has_value(),"equivalent clan readings still permit a verified hint");
        q.alternatives.push_back("North Scar");
        check(!store.hint(q),"a conflicting clan reading prevents a shortcut");
        q.alternatives.clear();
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
    bool unavailable=false,malformed=false;
    auto fetch=[&](const string& path,double)->string{
        calls.push_back(path);
        if(path=="/clans?name=North%20Star&limit=400")
            return R"({"items":[{"name":"North Star","tag":"#ST1"}]})";
        if(path=="/clans/%23ST1/members")
            return R"({"items":[{"name":"Nova","tag":"#XYZ"},{"name":"Nick","tag":"#DEF"}]})";
        if(path=="/players/%23XYZ"){
            if(unavailable)throw NotFound("profile unavailable");
            if(malformed)return R"({"tag":"#XYZ","name":"Nova","clan":{"tag":"#ST1"}})";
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
    check(second.partial&&second.cacheAge>=0&&calls==vector<string>{"/players/%23XYZ"}&&
          second.player.tag=="#XYZ"&&!second.source.empty()&&second.h.cards==first.h.cards,
          "reuse a fresh summary only after verifying the current profile");
    o.mode="pvp";calls.clear();
    auto otherFilter=lookup();
    check(otherFilter.partial&&otherFilter.cacheAge<0&&calls==vector<string>{"/players/%23XYZ","/players/%23XYZ/battlelog"},
          "different filters require independent summaries");
    o.mode="auto";q.replay=true;calls.clear();
    check(lookup().partial&&calls.size()==2,"replay never relies on the live deck cache");
    q.replay=false;
    o.tentative=false;calls.clear();
    check(!lookup().partial&&calls.size()==3&&calls.front().starts_with("/clans?"),
          "strict mode never substitutes a local hint for a complete search");
    o.tentative=true;calls.clear();unavailable=true;
    check(!lookup().partial&&calls.size()==4,"a missing profile falls back to the current roster");
    calls.clear();unavailable=false;malformed=true;
    check(!lookup().partial&&calls.size()==4,"incomplete optional profile falls back to the current roster");
    calls.clear();malformed=false;newName="Different";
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
    o.me="#XYZ";
    check(lookupLive(o,q,{},now()+2,solo,{},{},nullptr,&catalog).player.tag=="#OWN",
          "ordinary clanless battle checks local tag before requesting own journal");
    tmp.space=defaultReserve;
    catalog.flush();
    check(db.stats().players==3,"low space never breaks the successful lookup");
}

static void shortClans(){
    TempStore tmp;
    PlayerStore db(tmp.config());
    PlayerCatalog catalog(db);
    db.write(vector<SeenPlayer>{{"Member","#AAA","雪山","#ST1",144},
                                {"Another","#BBB","雪山","#ST2",150}});
    auto q=nova();q.clan="雪山";
    Options o;o.live=true;o.tentative=true;
    vector<string> calls;
    string other="改名";
    auto request=[&](const string& path,double)->string{
        calls.push_back(path);
        if(path=="/clans/%23ST2")return "{\"tag\":\"#ST2\",\"name\":\""+other+
            R"(","members":1,"memberList":[{"name":"Nova","tag":"#OTHER"}]})";
        if(path=="/clans/%23ST1")return R"({"tag":"#ST1","name":"雪山","members":1,
            "memberList":[{"name":"Nova","tag":"#XYZ"}]})";
        if(path=="/players/%23XYZ/battlelog")return journal({battle("PvP","Ladder")}).dump();
        throw Error("Unexpected request "+path);
    };
    auto lookup=[&]{return lookupLive(o,q,{},now()+2,request,{},{},nullptr,&catalog);};
    auto found=lookup();
    check(found.partial&&found.player.tag=="#XYZ"&&found.h.cards.size()==8&&calls.size()==3,
          "resolve an unindexed player from a short clan by rechecking its known tags");
    other="雪山";calls.clear();
    raises<Ambiguous>(lookup,"namesake across short clans");
    check(calls.size()==2,"no deck lookup when known clans have namesakes");
    o.tentative=false;calls.clear();
    raises<NeedLabels>(lookup,"short clan hints require tentative mode");
    check(calls.empty(),"no direct unsupported short search or partial match in strict mode");
    o.tentative=true;q.name="Nava";q.names={"Nava","Nava","Nava"};
    raises<NeedLabels>(lookup,"short clan hints require an exact name");
    other="改名";calls.clear();
    LiveAttempts state;
    auto search=[&]{return lookupLive(o,q,{},now()+2,request,{},{},&state.retry,&catalog);};
    check(state.admit(q),"start a short clan search on the first reading");
    raises<NeedName>(search,"preserve the verified short clan until a clearer frame arrives");
    q.name="Nova";q.names={"Nova","Nova","Nova"};
    check(state.admit(q),"retry the name without querying the short clan again");
    auto retry=search();
    check(retry.partial&&retry.player.tag=="#XYZ"&&!retry.source.empty()&&calls.size()==3,
          "the short clan still requires a warning and only one additional log request");
}
// Replay the order of the OCR observations, without any real tags, images,
// API credentials or battle logs. The correct name never wins a majority.
static void alternatingShortName(){
    Tracker disputed;
    Reading first{"B!MD","Ne•ds",106,true,90,91};
    Reading second{"BiAD","Ne•ds",106,true,88,99};
    Reading third{"BiMD","Ne•ds",106,true,89,99};
    first.nickAlternative="Вмо";
    third.nickAlternative="Bmo";
    disputed.add(first,.1);disputed.add(second,.2);disputed.add(third,.3);
    auto alternative=disputed.repeated(16000170);
    check(alternative&&alternative->names==vector<string>{"bmo"},
          "keep the network reading when two different fallback readings outscore it");
    disputed.clear();
    first.name="Bmo";third.nickAlternative.clear();
    disputed.add(first,.1);disputed.add(second,.2);disputed.add(third,.3);
    check(!disputed.repeated(16000170),"multiple readers on the same frame contribute only one vote");
    TempStore tmp;
    PlayerStore store(tmp.config());
    PlayerCatalog catalog(store);
    store.write(vector<SeenPlayer>{{"Bmo","#XYZ","Nerds","#ST1",144}});
    vector<string> names={"B!MD","BiAD","BiMD","B!MD","BiAD","BiMD","B!MD","BiAD","BiMD",
        "B!MD","Вмо","B!MD","B!MD","BiMD","B!MD","B!MD","BiMD","B!MD","B!MD","BiMD",
        "B!MD","B!MD","BiMD","B!MD","B!MD","Вмо","BiMD","B!MD","Вмо","BiMD","B!MD","Вмо","BiMD"};
    auto b=battle("pathOfLegend","Ranked1v1");
    auto player=b["team"].at(0);
    player.put("name",Json::str("Bmo"));
    player["clan"].put("name",Json::str("Nerds"));
    player["clan"].put("badgeId",Json::num(16000170));
    auto original=journal({b}).dump();
    auto enemy=b["team"];
    b.put("team",b["opponent"]);b.put("opponent",enemy);
    auto mine=journal({b}).dump();
    string ownerLog=mine;
    Options o;o.live=true;o.db=true;o.tentative=true;
    int profiles=0,logs=0,own=0,searches=0;
    auto fetch=[&](const string& path,double)->string{
        if(path=="/players/%23OWN/battlelog"){++own;return ownerLog;}
        if(path=="/players/%23XYZ"){++profiles;return player.dump();}
        if(path=="/players/%23XYZ/battlelog"){++logs;return original;}
        if(path.starts_with("/clans?")){++searches;return R"({"items":[]})";}
        throw Error("Unexpected request "+path);
    };
    auto replay=[&](bool isReplay,vector<int> badges)->optional<LiveResult>{
        profiles=logs=own=searches=0;
        Tracker tracker;
        PairGate gate;
        BadgeVotes votes;
        LiveAttempts live;
        double end=now()+4;
        int frame=0;
        for(auto& text:names){
            double stamp=.1*frame;
            Reading r{text,"Ne•ds",106-frame++/8,isReplay,89,99};
            votes.add(r.clan,badges,stamp);
            auto q=gate.select(r,stamp,tracker.add(r,stamp),live.retry.players.empty());
            q=live.select(std::move(q),tracker,votes,r,o);
            if(!q)continue;
            try{
                return lookupLive(o,*q,votes.best(r.clan),end,fetch,{},{},&live.retry,o.db?&catalog:nullptr);
            }catch(const NeedLabels&){}catch(const NeedName&){}
        }
        return {};
    };
    auto result=replay(true,{16000170});
    check(result&&result->partial&&result->player.approximate&&result->player.name=="Bmo"&&
          result->player.clan=="Nerds"&&result->h.cards.size()==8&&profiles==1&&logs==1&&searches<=1,
          "recover a short cross-script nick and a missing clan letter from the actual reading sequence");
    check(replay(false,{16000170}).has_value(),"same recovery in an ordinary battle");
    check(!replay(true,{16000171})&&!logs,"wrong profile badge must not authorize lookup");
    check(!replay(true,{})&&!profiles,"no badge means no guess");
    check(!replay(true,{16000170,16000171})&&!profiles,"ambiguous badge is not corroboration");
    o.tentative=false;
    check(!replay(true,{16000170})&&!profiles,"strict mode never guesses a missing glyph");
    o.tentative=true;o.me="#OWN";o.db=false;
    result=replay(true,{16000170});
    check(result&&result->partial&&result->player.tag=="#XYZ"&&result->h.mode=="Рейтинг"&&
          own==1&&!profiles&&!logs,"replay can corroborate once against its own journal without SQLite");
    check(!replay(true,{16000171})&&own==1,"reject an inconsistent historical badge without refetching");
    o.db=true;
    ownerLog="[]";
    check(replay(true,{16000170})&&own==1&&profiles==1&&logs==1,
          "an older replay outside the journal may still use the verified catalog");
    ownerLog=mine;
    check(!replay(true,{16000171})&&!profiles&&!logs,
          "a contradictory historical badge must block the catalog shortcut");
    o.me.clear();o.db=true;
    player["clan"].put("tag",Json::str("#NEW"));
    check(!replay(true,{16000170})&&!logs,"a same-named clan after a transfer must not pass");
    player["clan"].put("tag",Json::str("#ST1"));
    const auto saved=names;
    names={"Вмо","BiAD","BiMD","BiAD","BiMD","BiAD","BiMD"};
    check(!replay(true,{16000170})&&!profiles,"a single short-name reading is insufficient");
    names=saved;
    store.write(vector<SeenPlayer>{{"Bmo","#NEW","Ne•ds","#ST2",150}});
    check(!replay(true,{16000170})&&!profiles,"a literal bullet and a missing letter are ambiguous");
}

static void numericSuffix(){
    TempStore tmp;
    PlayerStore store(tmp.config());
    PlayerCatalog catalog(store);
    store.write(vector<SeenPlayer>{{"Rocket_10","#XYZ","Sierra León","#ST1",144}});
    auto b=battle("PvP","Ladder");
    auto player=b["team"].at(0);
    player.put("name",Json::str("Rocket_10"));
    player["clan"].put("name",Json::str("Sierra León"));
    player["clan"].put("badgeId",Json::num(28));
    Options o;o.db=o.live=o.tentative=true;
    int calls=0;
    auto fetch=[&](const string& path,double)->string{
        ++calls;
        if(path=="/players/%23XYZ")return player.dump();
        if(path=="/players/%23XYZ/battlelog")return journal({b}).dump();
        if(path.starts_with("/clans?"))return R"({"items":[]})";
        throw Error("Unexpected request "+path);
    };
    Query q;
    q.name="Rocket_I0";q.clan="Sierra Leon";q.replay=true;
    q.names={q.name,"Rockéf_10",q.name};
    auto attempt=[&](vector<int> badges)->optional<LiveResult>{
        calls=0;
        LiveRetry retry;
        try{return lookupLive(o,q,badges,now()+3,fetch,{},{},&retry,&catalog);}
        catch(const Miss&){return {};}
    };
    auto hit=attempt({28,27,25});
    check(hit&&hit->partial&&hit->player.approximate&&hit->player.name=="Rocket_10"&&
          hit->player.clan=="Sierra León"&&hit->h.cards.size()==8&&calls==2,
          "verify a repeated digit confusion and missing accent via profile then history");
    q.replay=false;
    check(attempt({28})&&calls==2,"digit verification in ordinary battle");
    check(!attempt({27,28})&&!attempt({}),"only the leading badge can corroborate a numeric suffix");
    q.manual=true;
    check(!attempt({28}),"manual searches never substitute digits");
    q.manual=false;o.tentative=false;
    check(!attempt({28}),"strict searches never substitute digits");
    o.tentative=true;
    q.names.pop_back();
    check(!attempt({28}),"one ambiguous reading is insufficient");
    q.names.push_back(q.name);
    q.clan="Sierra Leon!";
    check(!attempt({28}),"do not delete a punctuation mark from the clan");
    q.clan="Sierra Leon";
    q.name="Rocket-I0";q.names.assign(3,q.name);
    check(!attempt({28}),"do not delete a nickname separator");
    q.name="Rocket_I0";q.names.assign(3,q.name);
    store.write(vector<SeenPlayer>{{"Rocket_10","#ZZZ","Sierra León","#ST2",150}});
    check(!attempt({28}),"do not select among duplicate tagged candidates");

    // Two strong, identical frames start the search before Tracker has a third.
    // Losing the accent on every frame must not exhaust the entire search window.
    auto strong=[](string name,string clan){
        PairGate gate;
        Reading r{name,clan,179,true,98,93};
        gate.select(r,.1,{});
        return gate.select(r,.2,{}).value();
    };
    player["clan"].put("name",Json::str("Córdoba Unión"));
    store.write(vector<SeenPlayer>{{"Rocket_10","#XYZ","Córdoba Unión","#ST1",250}});
    q=strong("Rocket_10","Cordoba Union");
    check(attempt({})&&calls==2,"two lost accents with an exact long nick and confirmed pair");
    check(!attempt({27}),"do not ignore a conflicting leading badge on a lost accent");
    q=strong("Rocket_I0","Córdoba Union");
    check(attempt({28})&&calls==2,"two stable suffix mistakes retain the early pair evidence");
    check(!attempt({}),"substituting a digit still requires an emblem");
    q=strong("Rocket_I0","Cordoba Union");
    check(!attempt({28}),"do not combine two missing accents and an uncertain digit");
    q=strong("Rocket_10","Cordoba Uníon");
    check(!attempt({28}),"a different accent is not a missing accent");
    q=strong("Rocket_10","Cordoba Union");
    store.write(vector<SeenPlayer>{{"Rocket_10","#YYY","Cordobá Unión","#ST3",250}});
    check(!attempt({28}),"two different accent restorations veto the hint");
}

static void cachedStats(){
    TempStore tmp;
    PlayerStore store(tmp.config());
    auto h=summarize(journal({battle("PvP","Ladder")}),"#XYZ","auto");
    check(!store.deck("XYZ","auto",1000),"fresh database has no deck");
    store.cacheDeck("XYZ","auto",h,1000);
    auto found=store.deck("#XYZ","auto",1001);
    check(found&&found->age==1&&found->h.cards==h.cards&&found->h.last==h.last,"stored deck round trip");
    check(!store.deck("#XYZ","classic",1001)&&!store.deck("#OTHER","auto",1001),"mode and tag isolation");
    check(!store.deck("#XYZ","auto",1000+PlayerStore::deckTTL)&&!store.deck("#XYZ","auto",999),
          "expired and future entries never get reused");
    tmp.space=defaultReserve;
    raises<LowSpace>([&]{store.cacheDeck("XYZ","auto",h,1020);},"reserve also applies to deck statistics");
    check(store.deck("#XYZ","auto",1021).value().age==21,"previous deck survives failed update");
}

static void syncTests(){
    TempStore tmp;
    Options o;o.me="#OWN";o.requests=2;
    vector<string> calls;
    int waits=0;
    auto pace=[&]{++waits;};
    auto fetch=[&](const string& path)->string{
        calls.push_back(path);
        if(path=="/players/%23OWN/battlelog")return journal({battle("PvP","Ladder")}).dump();
        if(path=="/clans/%23ST1")return R"({"tag":"#ST1","name":"North Star","members":2,
            "memberList":[{"name":"Nova","tag":"#XYZ"},{"name":"Nick","tag":"#DEF"}]})";
        if(path=="/players/%23XYZ/battlelog"||path=="/players/%23DEF/battlelog")return "[]";
        throw Error("Unexpected sync path "+path);
    };
    {
        PlayerStore store(tmp.config());
        auto r=syncPlayers(store,o,fetch,pace);
        check(r.requests==2&&waits==1&&r.observations==4&&r.skipped==0,"paced log then discovered clan");
        check(store.stats().players==3&&store.stats().clans==1,"upsert observed players");
    }
    o.me.clear();o.requests=1;
    PlayerStore store(tmp.config());
    auto second=syncPlayers(store,o,fetch,pace);
    check(second.requests==1&&calls.back()=="/players/%23XYZ/battlelog","resume persisted work after reopening");
    auto offline=[&](const string&)->string{throw Error("HTTP 429");};
    o.requests=30;
    raises<Error>([&]{syncPlayers(store,o,offline,pace);},"stop on rate limit");
    auto third=syncPlayers(store,o,fetch,pace);
    check(third.requests==1&&calls.back()=="/players/%23DEF/battlelog","failed work is still pending");
    check(syncPlayers(store,o,fetch,pace).requests==0,"do not repeat recent requests");
    tmp.space=defaultReserve;
    o.me="#OWN";
    auto count=calls.size();
    raises<LowSpace>([&]{syncPlayers(store,o,fetch,pace);},"stop before API calls at reserve");
    check(calls.size()==count,"no network under pressure");
    tmp.space+=gibibyte;
    o.me.clear();o.clanTag="#BAD";
    auto incomplete=[](const string&)->string{
        return R"({"tag":"#BAD","name":"North Star","members":3,"memberList":[{"tag":"#GHI","name":"New"}]})";
    };
    raises<Error>([&]{syncPlayers(store,o,incomplete,pace);},"skip incomplete clan");
    check(store.stats().players==3,"partial membership not inserted");
    TempStore other;
    PlayerStore empty(other.config());
    o.clanTag.clear();o.requests=2;
    auto board=[](const string& path)->string{
        if(path.starts_with("/locations/global/pathoflegend/players"))throw NotFound("missing board");
        if(path.starts_with("/locations/global/rankings/players"))return R"({"items":[
            {"name":"King","tag":"#123","clan":{"name":"Stars","tag":"#NNN"}},{"name":"Queen","tag":"#456"}]})";
        throw Error(path);
    };
    auto seeded=syncPlayers(empty,o,board,pace);
    check(seeded.requests==2&&seeded.skipped==1&&empty.stats().players==2,"bootstrap from one board");
    o.requests=1;
    auto disappeared=[](const string&)->string{throw NotFound("gone");};
    check(syncPlayers(empty,o,disappeared,pace).skipped==1,"deleted clan or player does not starve the queue");
}

static void countryTests(){
    TempStore tmp;
    Options o;o.countries=true;o.requests=1;
    vector<string> calls;
    int waits=0;
    auto pace=[&]{++waits;};
    auto fetch=[&](const string& path)->string{
        calls.push_back(path);
        if(path=="/locations?limit=500")return R"({"items":[{"id":7,"isCountry":false},
            {"id":22,"isCountry":true},{"id":11,"isCountry":true},{"id":33,"isCountry":true},
            {"id":22,"isCountry":true}]})";
        if(path=="/locations/11/pathoflegend/players?limit=1000")return R"({"items":[
            {"name":"夜星","tag":"#XYZ","clan":{"name":"白虎","tag":"#ST1"}},
            {"name":"Alpha","tag":"#123"}]})";
        if(path=="/locations/22/pathoflegend/players?limit=1000")throw NotFound("missing");
        if(path=="/locations/33/pathoflegend/players?limit=1000")return R"({"items":[
            {"name":"Updated","tag":"#123"},{"name":"Nick","tag":"#000"}]})";
        throw Error("Unexpected country sync request "+path);
    };
    {
        PlayerStore store(tmp.config());
        auto r=syncPlayers(store,o,fetch,pace);
        check(r.requests==1&&!r.observations&&store.empty(),"first request records a country directory");
    }
    PlayerStore store(tmp.config());
    auto first=syncPlayers(store,o,fetch,pace);
    check(first.requests==1&&first.observations==2&&store.find("夜星").size()==1,
          "resume with country boards after reopening with a one-request limit");
    auto limited=[](const string&)->string{throw Error("HTTP 429");};
    raises<Error>([&]{syncPlayers(store,o,limited,pace);},"country rate limit leaves next board pending");
    o.requests=10;
    auto rest=syncPlayers(store,o,fetch,pace);
    check(rest.requests==2&&rest.skipped==1&&rest.observations==2&&waits==1,
          "ignore regions, skip retired board, respect pacing and deduplicate countries");
    check(store.stats().players==3&&store.find("Updated").size()==1,"deduplicate players from multiple boards");
    check(!syncPlayers(store,o,fetch,pace).requests,"fresh countries do not spend new requests");
    TempStore another;
    PlayerStore empty(another.config());
    auto bad=[](const string&)->string{return R"({"items":[{"isCountry":true,"id":"../x"}]})";};
    raises<Error>([&]{syncPlayers(empty,o,bad,pace);},"reject invalid country directory");
    another.space=defaultReserve;
    raises<LowSpace>([&]{syncPlayers(empty,o,fetch,pace);},"no country sync under disk pressure");
    check(calls.size()==4,"no network for cached or out-of-space reads");
}
int main(){
    try{
        storeTests();liveDatabase();syncTests();cachedStats();countryTests();shortClans();alternatingShortName();numericSuffix();
        cout<<"Проверки SQLite — "<<checks<<'\n';
    }catch(const std::exception& e){cerr<<e.what()<<'\n';return 1;}
}

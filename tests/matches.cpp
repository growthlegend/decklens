#include "scenarios.hpp"
using namespace scenarios;

static void modes(){
    auto classic=battle("trail","Showdown_Friendly","20261221T010001.000Z");
    auto seasonal=battle("trail","Ladder","20261220T010001.000Z");
    auto league=battle("pathOfLegend","Ranked1v1_NewArena2","20261219T010001.000Z");
    auto ladder=battle("PvP","Ladder","20261218T010001.000Z");
    auto log=journal({ladder,classic,league,seasonal});
    auto h=summarize(log,"#XYZ","auto");
    check(h.mode=="Классика"&&h.total==1&&h.last==classic["battleTime"].text(),
          "auto must keep Classic 1v1 separate from Trophy Road and Ranked");
    check(summarize(log,"#XYZ","classic").total==1,"explicit Classic 1v1 filter");
    h=summarize(log,"#XYZ","pvp");
    check(h.mode=="Кубки"&&h.total==2&&h.last==seasonal["battleTime"].text(),"seasonal Trophy Road");
    h=summarize(log,"#XYZ","pathoflegend");
    check(h.mode=="Рейтинг"&&h.total==1&&h.last==league["battleTime"].text(),"Ranked only");
    auto byId=battle("trail","");
    byId["gameMode"].put("id",Json::num(72000065));
    check(summarize(journal({byId}),"#XYZ","classic").count==1,"Classic by mode id");
    auto draft=battle("trail","Showdown_Friendly");
    draft.put("deckSelection",Json::str("draft"));
    auto doubles=battle("trail","Showdown_Friendly");
    doubles["opponent"].push(Json::object());
    auto event=battle("trail","Crazy_Arena");
    auto malformed=battle("trail","Showdown_Friendly");
    malformed["team"].at(0)["cards"].at(0).put("name",Json::str("  "));
    auto missingDeckType=battle("trail","Showdown_Friendly");
    missingDeckType.put("deckSelection",Json::str(""));
    raises<Miss>([&]{summarize(journal({draft,doubles,event,malformed,missingDeckType}),"#XYZ","auto");},
                 "skip draft, 2v2, special events and malformed decks");
}

static void replayAndLive(){
    for(auto [mode,type,game]:{std::tuple{"classic","trail","Showdown_Friendly"},
                              std::tuple{"pvp","PvP","Ladder"},
                              std::tuple{"pathoflegend","pathOfLegend","Ranked1v1_NewArena"}}){
        Options o;o.mode=mode;o.live=true;o.me="#OWN";
        auto q=nova();
        auto row=battle(type,game);
        auto original=journal({row}).dump();
        auto team=row["team"],enemy=row["opponent"];
        row.put("opponent",team);row.put("team",enemy);
        auto mine=journal({row}).dump();
        int calls=0;
        auto fetch=[&](const string& path,double)->string{
            ++calls;
            if(path=="/players/%23OWN/battlelog")return mine;
            if(path=="/players/%23XYZ/battlelog")return original;
            if(path=="/clans?name=North%20Star&limit=400")
                return R"({"items":[{"name":"North Star","tag":"#ST1"}]})";
            if(path=="/clans/%23ST1/members")return R"({"items":[{"name":"Nova","tag":"#XYZ"}]})";
            throw Error("Unexpected request "+path);
        };
        auto found=lookupLive(o,q,{},now()+2,fetch);
        check(calls==3&&!found.partial&&found.h.cards.size()==8,"ordinary battle in "+o.mode);
        calls=0;q.replay=true;
        auto replay=lookupLive(o,q,{},now()+2,fetch);
        check(calls==1&&replay.player.tag==found.player.tag&&replay.h.cards==found.h.cards&&
              replay.h.mode==found.h.mode,"use own replay in one request in "+o.mode);
    }
}
static void clanAlternatives(){
    auto q=nova();
    Options o;o.live=true;
    q.clan="North Scar";
    q.alternatives={"North Star","North Star","Totally different"};
    int requests=0;
    auto fetch=[&](const string& path,double)->string{
        ++requests;
        if(path=="/clans?name=North%20Scar&limit=400")return R"({"items":[]})";
        if(path=="/clans?name=North%20Star&limit=400")
            return R"({"items":[{"name":"North Star","tag":"#ST1"}]})";
        if(path=="/clans/%23ST1/members")return R"({"items":[{"name":"Nova","tag":"#XYZ"}]})";
        if(path=="/players/%23XYZ/battlelog")return journal({battle("PvP","Ladder")}).dump();
        throw Error("Unexpected request "+path);
    };
    auto r=lookupLive(o,q,{},now()+2,fetch);
    check(r.player.tag=="#XYZ"&&r.player.approximate&&requests==4,
          "use a nearby OCR clan alternative once with an exact name");
    q.alternatives.clear();
    q.pairs={{"Nova","North Scar"},{"Nova","North Star"}};
    requests=0;
    r=lookupLive(o,q,{},now()+2,fetch);
    check(r.player.tag=="#XYZ"&&requests==4,"resolve repeated OCR pairs in live mode");
    auto twin=[&](const string& path,double until)->string{
        if(path=="/clans?name=North%20Scar&limit=400")
            return R"({"items":[{"name":"North Scar","tag":"#SC1"}]})";
        if(path=="/clans/%23SC1/members")return R"({"items":[{"name":"Nova","tag":"#ABC"}]})";
        return fetch(path,until);
    };
    raises<Ambiguous>([&]{lookupLive(o,q,{},now()+2,twin);},"namesakes across repeated OCR pairs");
    q.pairs.back().first="Other";
    raises<Miss>([&]{lookupLive(o,q,{},now()+2,fetch);},"unrelated names cannot be combined");
    q.pairs.clear();q.alternatives={"North Star"};q.name="Nava";q.names={"Nava","Nava","Nava"};
    raises<Miss>([&]{lookupLive(o,q,{},now()+2,fetch);},"no double fuzzy match");
    q=nova();q.clan="NorthStar";
    auto compact=[&](const string& path,double until)->string{
        if(path=="/clans?name=NorthStar&limit=400")return R"({"items":[{"name":"North Star✨","tag":"#ST1"}]})";
        return fetch(path,until);
    };
    check(lookupLive(o,q,{},now()+2,compact).player.approximate,
          "ornaments dropped during OCR can be recovered with an exact name");
}

static void correctedFrames(){
    LiveAttempts state;
    auto q=nova();q.clan="North Scar";
    Options o;o.live=true;
    int calls=0;
    double end=now()+2;
    auto api=[&](const string& path,double until)->string{
        ++calls;
        check(until==end,"all retries share the original deadline");
        if(path.starts_with("/clans?name=North%20Scar&"))return R"({"items":[]})";
        if(path.starts_with("/clans?name=North%20Star&"))
            return R"({"items":[{"name":"North Star","tag":"#ST1"}]})";
        if(path=="/clans/%23ST1/members")return R"({"items":[{"name":"Nova","tag":"#XYZ"}]})";
        if(path=="/players/%23XYZ/battlelog")return journal({battle("PvP","Ladder")}).dump();
        throw Error(path);
    };
    auto lookup=[&]{return lookupLive(o,q,{},end,api,{},{},&state.retry);};
    check(state.admit(q),"first attempt");
    raises<NeedLabels>(lookup,"empty clan results are recoverable");
    check(!state.admit(q)&&calls==1,"do not repeat an empty query every frame");
    q.clan="North Star";q.name="Bad";q.names.clear();
    check(state.admit(q),"fresh clan reading");
    raises<NeedName>(lookup,"reuse the roster while OCR stabilizes");
    q.name="Nova";
    check(state.admit(q)&&lookup().player.tag=="#XYZ"&&calls==4,"corrected clan then corrected name");
    q.clan="Another";check(state.admit(q)&&state.retry.players.empty(),"forget the previous clan");
    q.clan="Fourth";check(!state.admit(q),"bound distinct network attempts");
    state={};check(state.admit(q),"new battle resets the limit");
}
int main(){
    try{
        modes();replayAndLive();clanAlternatives();correctedFrames();
        cout<<"Проверки боёв — "<<checks<<'\n';
    }catch(const std::exception& e){cerr<<e.what()<<'\n';return 1;}
}

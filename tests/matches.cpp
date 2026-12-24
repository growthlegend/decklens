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

static void alternatingDigits(){
    Tracker t;
    optional<Query> q;
    for(int i=0;i<10;i++){
        string name=vector<string>{"GoRdito_I0","GoRdífo_10","GoRdito_I0","GoRdito_I0","GoRdífo_10",
                    "GoRdito_I0","GoRdito_10","GoRdífo_10","GoRdito_I0","GoRdito_10"}[i];
        q=t.add({name,i==4?"Alcalá Guadaíra":"Alcalá Guadaira",137-i/3,true,90,94},i*.35);
    }
    check(q&&q->name.empty()&&!q->alternatives.empty(),"conflicting suffixes without a majority");
    vector<Player> roster={{"Gordito_10","#XYZ","Alcalá Guadaíra"}};
    auto p=choose(roster,*q);
    check(p&&p->tag=="#XYZ"&&p->approximate,"two exact readings in the dominant visual family");
    roster.push_back({"Gordito_I0","#NEW","Alcalá Guadaíra"});
    raises<Ambiguous>([&]{choose(roster,*q);},"never guess between I0 and 10");
    roster.pop_back();q->alternatives.clear();
    check(!choose(roster,*q),"never invent a missing accent");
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
static void correctedRosterSearch(){
    auto q=nova();q.clan="North Scar";
    Options opts;opts.live=true;
    LiveAttempts state;check(state.admit(q),"admit initial reading");
    int probes=0;
    auto fetch=[](const string& path,double)->string{
        if(path.starts_with("/clans?name=North%20Scar"))return R"({"items":[
            {"name":"North Scar","tag":"#ST1"},{"name":"North Scar","tag":"#ST2"},
            {"name":"North Scar","tag":"#ST3"},{"name":"North Scar","tag":"#ST4"}]})";
        if(path.starts_with("/clans?name=North%20Star"))
            return R"({"items":[{"name":"North Star","tag":"#NEW"}]})";
        if(path=="/players/%23XYZ/battlelog")return journal({battle("PvP","Ladder")}).dump();
        throw Error(path);
    };
    auto batch=[&](const vector<string>& paths,double,const OnReply& accept,PriorityRequest&){
        for(size_t i=0;i<paths.size();++i){
            ++probes;
            accept(i,paths[i]=="/clans/%23NEW/members"?
                R"({"items":[{"name":"Nova","tag":"#XYZ"}]})":R"({"items":[]})");
        }
    };
    state.retry.refresh=[](){return nova();};
    auto deadline=now()+2;
    auto search=[&]{return lookupLive(opts,q,{},deadline,fetch,batch,{},&state.retry);};
    raises<NeedLabels>(search,"confirmed corrected clan cancels unfinished roster scan");
    q=nova();
    check(probes==3&&state.admit(q)&&search().player.tag=="#XYZ"&&probes==4,
          "switch to the corrected clan within the original time limit");
}
static void correctedReplay(){
    // At playback time the opponent has already left the clan. The first
    // blurry reading misses the name, so current membership cannot help.
    auto b=battle("trail","Showdown_Friendly");
    auto player=b["team"];
    b.put("team",b["opponent"]);b.put("opponent",player);
    Options opts;opts.live=true;opts.me="#OWN";
    auto q=nova();q.replay=true;
    int logs=0,searches=0,rosters=0;
    bool dissolved=false;
    double until=now()+3;
    auto fetch=[&](const string& path,double deadline)->string{
        check(deadline==until,"replay keeps the initial deadline");
        if(path=="/players/%23OWN/battlelog"){++logs;return journal({b}).dump();}
        if(path.starts_with("/clans?")){
            ++searches;
            if(dissolved||path.find("Scar")!=string::npos)return R"({"items":[]})";
            return R"({"items":[{"name":"North Star","tag":"#ST1"}]})";
        }
        if(path=="/clans/%23ST1/members"){
            ++rosters;
            return R"({"items":[{"name":"New Member","tag":"#NEW"}]})";
        }
        throw Error("Unexpected request for a departed player "+path);
    };
    LiveAttempts state;
    auto lookup=[&]{return lookupLive(opts,q,{},until,fetch,{},{},&state.retry);};
    q.name="Naxa";q.names.clear();
    check(state.admit(q),"admit blurry replay");
    raises<NeedName>(lookup,"current roster differs from the original match");
    q.name="Nova";
    check(state.admit(q),"recheck a clearer name");
    auto found=lookup();
    check(!found.partial&&found.player.tag=="#XYZ"&&found.h.mode=="Классика"&&
          found.h.cards.size()==8&&logs==1&&searches==1&&rosters==1,
          "recheck the same replay log before reusing a current roster");

    state={};dissolved=true;
    q.name="Naxa";
    check(state.admit(q),"a new battle has its own journal");
    raises<NeedLabels>(lookup,"a dissolved clan has no current roster");
    q.name="Naxa2";
    check(state.admit(q),"a changed name can still match the old journal");
    raises<NeedName>(lookup,"a second misreading does not select the only opponent");
    check(!state.admit(q),"do not repeat identical local rechecks");
    q.name="Nova";
    check(state.admit(q)&&lookup().player.tag=="#XYZ"&&logs==2&&searches==2&&rosters==1,
          "a dissolved clan is recoverable without more API calls");

    state={};q.clan="North Scar";
    check(state.admit(q),"attempt a misread replay clan");
    raises<NeedLabels>(lookup,"wrong clan cannot be proven from the name alone");
    q.clan="North Star";
    check(state.admit(q)&&lookup().player.tag=="#XYZ"&&logs==3&&searches==3,
          "a corrected clan reuses one journal per match");
}
static void discoveryRecovery(){
    auto q=nova();q.clan="NorthStar";
    Options o;o.live=true;
    vector<string> calls;
    auto fetch=[&](const string& path,double)->string{
        calls.push_back(path);
        if(path=="/clans?name=NorthStar&limit=400")return R"({"items":[]})";
        if(path=="/clans?name=Nort&limit=400")return R"({"items":[
            {"name":"North East","tag":"#ST2"},{"name":"North Star","tag":"#ST1"}]})";
        if(path=="/clans/%23ST1")return R"({"tag":"#ST1","name":"North Star","members":1,
            "memberList":[{"name":"Nova","tag":"#XYZ"}]})";
        if(path=="/clans/%23ST1/members")return R"({"items":[{"name":"Nova","tag":"#XYZ"}]})";
        if(path=="/players/%23XYZ/battlelog")return journal({battle("PvP","Ladder")}).dump();
        throw Error("Unexpected recovery request "+path);
    };
    auto r=lookupLive(o,q,{},now()+2,fetch);
    check(r.player.tag=="#XYZ"&&calls.size()==4,"missing clan space recovered by a selective prefix");
    calls.clear();o.clanTag="#ST1";q.clan="Unreadable";
    r=lookupLive(o,q,{},now()+2,fetch);
    check(r.player.approximate&&r.player.tag=="#XYZ"&&calls.size()==2,
          "an explicit clan tag overrides a bad OCR label with an exact name");
    q.name="Wrong";
    raises<Miss>([&]{lookupLive(o,q,{},now()+2,fetch);},"a clan tag alone never proves a player");
    q=nova();o.clanTag.clear();o.tentative=true;
    auto deleted=[&](const string& path,double until)->string{
        if(path.starts_with("/clans?"))return R"({"items":[
            {"name":"North Star","tag":"#ST2"},{"name":"North Star","tag":"#ST1"}]})";
        if(path=="/clans/%23ST2/members")throw NotFound("deleted clan");
        return fetch(path,until);
    };
    r=lookupLive(o,q,{},now()+2,deleted);
    check(r.partial&&r.checked==1&&r.total==2,"deleted clans cannot invalidate a tentative hit");
    LiveAttempts state;
    auto blurred=q;blurred.name="Naxa";blurred.names.clear();
    auto retry=[&](const Query& label){
        return lookupLive(o,label,{},now()+2,deleted,{},{},&state.retry);
    };
    calls.clear();
    check(state.admit(blurred),"begin scan with a blurry name");
    raises<NeedName>([&]{retry(blurred);},"an unavailable clan must not prevent a later exact reading");
    check(calls.size()==1&&state.retry.players.size()==1,"retain the single available roster");
    check(state.admit(q),"admit a corrected name in the partial search");
    auto resolved=retry(q);
    check(resolved.partial&&resolved.checked==1&&resolved.total==2&&resolved.player.tag=="#XYZ"&&
          calls.size()==2&&calls.back().ends_with("/battlelog"),"a late match stays tentative and reuses the roster");
    o.tentative=false;
    raises<Miss>([&]{retry(q);},"strict mode cannot reuse an incomplete result");
    o.tentative=true;
    auto parallel=[&](const vector<string>& paths,double until,const OnReply& accept,PriorityRequest& job){
        check(job.allowPartial,"signal best-effort roster fetches from the first request");
        accept(0,{});
        accept(1,fetch(paths.at(1),until));
        job.ready(fetch(job.path,job.deadline));
    };
    check(lookupLive(o,q,{},now()+2,deleted,parallel).partial,"unavailable clan in a parallel batch");
    o.tentative=false;
    raises<NotFound>([&]{lookupLive(o,q,{},now()+2,deleted);},"strict mode cannot skip a roster");
    o.tentative=true;
    auto forbidden=[&](const string& path,double until)->string{
        if(path.ends_with("/members"))throw Error("HTTP 403");
        return deleted(path,until);
    };
    try{lookupLive(o,q,{},now()+2,forbidden);throw Error("missing auth error");}
    catch(const Error& e){check(string(e.what())=="HTTP 403","propagate credentials and rate-limit errors");}
}

int main(){
    try{
        modes();replayAndLive();clanAlternatives();alternatingDigits();correctedFrames();correctedRosterSearch();correctedReplay();discoveryRecovery();
        cout<<"Проверки боёв — "<<checks<<'\n';
    }catch(const std::exception& e){cerr<<e.what()<<'\n';return 1;}
}
